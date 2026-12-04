#pragma once

#include <SDL.h>

#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace heroroad {

// 资源包是放在启动器旁边的单文件素材归档，不进入 NSP。
//
// 布局（小端）：
//   magic          "HRRS" (4)
//   version        u32  1
//   header_bytes   u32  定长头大小（48）
//   entry_count    u32
//   payload_offset u64  载荷在文件中的绝对偏移
//   payload_bytes  u64
//   directory_crc  u32  条目表 + 名称表的 CRC-32
//   payload_crc    u32  载荷整体的 CRC-32（0 表示未记录）
//   reserved       u32
//   entries        entry_count * { name_len u16, flags u16, reserved u32,
//                                  offset u64, size u64, crc32 u32, reserved u32 }
//   names          拼接后的 UTF-8 键名，不带 NUL 结尾
//   payload        按条目顺序拼接的素材字节
//
// 条目偏移相对 payload_offset。每次读取都会校验条目 CRC，
// 截断或被改写的资源会直接报错，而不是把损坏的像素交给渲染器。
//
// 示例：打包器 tools/asset_pipeline/pack_resources.py 生成
//   sdmc:/switch/hero-road/resources.bin
struct ResourceEntry {
    // 包内键名，使用 '/' 分隔，例如 "audio/att1.wav"。
    std::string key;
    // 相对载荷起点的字节偏移。
    std::uint64_t offset = 0;
    // 条目字节数。
    std::uint64_t size = 0;
    // 条目内容的 CRC-32，读取时校验。
    std::uint32_t crc32 = 0;
    // 预留标志位，当前恒为 0。
    std::uint32_t flags = 0;
};

// 只读资源包句柄：负责打开、校验索引、按路径解析并读取条目。
class ResourcePack {
public:
    ResourcePack();
    ~ResourcePack();
    ResourcePack(const ResourcePack&) = delete;
    ResourcePack& operator=(const ResourcePack&) = delete;

    // 打开归档，校验头部与目录 CRC，并建立键索引。
    // 失败时关闭文件并通过 error 返回原因。
    bool open(const char* path, std::string& error);
    // 关闭文件并清空索引；可重复调用。
    void close();
    // 资源包是否已成功打开。
    bool isOpen() const { return file_ != nullptr; }

    // 全量重算载荷 CRC；条目读取本身已逐条校验，此函数供安装后自检使用。
    bool verifyPayload(std::string& error);

    // 按完整键名精确查找条目，未命中返回 nullptr。
    const ResourceEntry* find(const std::string& key) const;
    // 用路径后缀解析条目：磁盘路径、挂载前缀或导出目录都可以命中，
    // 以最长的 '/' 边界后缀优先，避免同名素材互相遮挡。
    const ResourceEntry* resolve(const std::string& path) const;

    // 读取条目内容并校验 CRC，结果写入 bytes。
    bool read(const ResourceEntry& entry, std::vector<std::uint8_t>& bytes, std::string& error);

    // 目录 CRC，启动日志与自检使用。
    std::uint32_t headerCrc() const { return directoryCrc_; }
    // 载荷 CRC，0 表示打包时未记录。
    std::uint32_t payloadCrc() const { return payloadCrc_; }
    // 已打开的归档路径。
    const char* path() const { return path_.c_str(); }
    // 条目数量。
    std::size_t entryCount() const { return entries_.size(); }
    // 载荷总字节数。
    std::uint64_t payloadBytes() const { return payloadBytes_; }

private:
    // 从指定偏移读取固定字节，用于头部、条目表与条目内容。
    bool readAt(std::uint64_t offset, void* destination, std::size_t bytes);

    // 底层文件句柄；为空表示未打开。
    std::FILE* file_ = nullptr;
    // 归档路径，仅用于日志与报错。
    std::string path_;
    // 载荷起点（绝对偏移）。
    std::uint64_t payloadOffset_ = 0;
    // 载荷长度。
    std::uint64_t payloadBytes_ = 0;
    // 目录 CRC。
    std::uint32_t directoryCrc_ = 0;
    // 载荷 CRC。
    std::uint32_t payloadCrc_ = 0;
    // 条目表，保持文件中的顺序。
    std::vector<ResourceEntry> entries_;
    // 键名到条目下标的索引。
    std::unordered_map<std::string, std::size_t> index_;
    // 路径解析缓存，避免每帧重复做后缀匹配。
    mutable std::unordered_map<std::string, const ResourceEntry*> resolved_;
};

// 进程级资源仓库：既支持资源包，也支持原先的按目录读取。
// 未配置资源包时所有接口回退到文件系统，桌面端行为保持不变。
class ResourceStore {
public:
    // 全局单例，资源包在整个进程内共享。
    static ResourceStore& instance();

    // 打开资源包；失败时通过 error 返回原因。
    bool openPack(const char* path, std::string& error);
    // 关闭资源包并回退到文件系统。
    void closePack();
    // 是否已配置资源包。
    bool packActive() const { return pack_.isOpen(); }
    // 访问底层资源包，主要用于打印条目数等诊断信息。
    ResourcePack& pack() { return pack_; }

    // 判断路径能否被资源包或文件系统解析。
    bool exists(const std::string& path) const;
    // 读取整个文件或条目，成功时写入 bytes。
    bool readAll(const std::string& path, std::vector<std::uint8_t>& bytes) const;

    // 加载 BMP 贴图（资源包或磁盘）。
    SDL_Surface* loadBmp(const std::string& path) const;
    // 加载 WAV 音频；返回的字节由 SDL 分配，调用方用 SDL_FreeWAV 释放。
    bool loadWav(const std::string& path, SDL_AudioSpec* spec, std::uint8_t** bytes,
                 std::uint32_t* length) const;

private:
    // 实际持有资源包；未打开时为空。
    ResourcePack pack_;
};

// 便捷封装：加载 BMP，内部走 ResourceStore。
SDL_Surface* loadBmpResource(const std::string& path);
// 便捷封装：读取文本资源（关卡、清单等）。
bool readTextResource(const std::string& path, std::string& text);
// 便捷封装：资源是否存在。
bool resourceExists(const std::string& path);

// CRC-32（IEEE 802.3，反射算法，初值 0xFFFFFFFF），与打包工具一致。
// crc 参数用于分块累加，首块传 0。
std::uint32_t crc32Ieee(const void* data, std::size_t bytes, std::uint32_t crc = 0);

} // namespace heroroad
