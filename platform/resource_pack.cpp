/**
 * @file resource_pack.cpp
 * @brief 资源包读取实现：头部/目录 CRC 校验、路径后缀解析与逐条目读取。
 */
#include "platform/resource_pack.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#if defined(_WIN32)
#include <io.h>
#endif

namespace heroroad {
namespace {

constexpr char kMagic[4] = {'H', 'R', 'R', 'S'};
constexpr std::uint32_t kVersion = 1;
constexpr std::size_t kFixedHeader = 48;
constexpr std::size_t kEntryBytes = 32;

/**
 * 64 位文件定位。
 * Windows 的 long 是 32 位，标准 std::fseek 会把大文件偏移截断；
 * Switch(libnx) 与 Linux 的 off_t 是 64 位，可直接用 fseeko。
 * @param stream 已打开的文件。
 * @param offset 绝对字节偏移。
 * @param origin SEEK_SET 等定位基准。
 * @return 成功返回 0。
 */
int fseek64(std::FILE* stream, std::int64_t offset, int origin) {
#if defined(_WIN32)
    return _fseeki64(stream, offset, origin);
#else
    return fseeko(stream, static_cast<off_t>(offset), origin);
#endif
}

/**
 * 64 位文件位置查询，配套 fseek64 使用。
 * @param stream 已打开的文件。
 * @return 当前绝对偏移；失败返回 -1。
 */
std::int64_t ftell64(std::FILE* stream) {
#if defined(_WIN32)
    return _ftelli64(stream);
#else
    return static_cast<std::int64_t>(ftello(stream));
#endif
}

/**
 * 读取小端 u16。
 * @param p 指向 2 字节的缓冲区。
 * @return 主机序数值。
 */
std::uint16_t readU16(const std::uint8_t* p) {
    return std::uint16_t(p[0] | (std::uint16_t(p[1]) << 8));
}
/**
 * 读取小端 u32。
 * @param p 指向 4 字节的缓冲区。
 * @return 主机序数值。
 */
std::uint32_t readU32(const std::uint8_t* p) {
    return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) | (std::uint32_t(p[2]) << 16) |
           (std::uint32_t(p[3]) << 24);
}
/**
 * 读取小端 u64。
 * @param p 指向 8 字节的缓冲区。
 * @return 主机序数值。
 */
std::uint64_t readU64(const std::uint8_t* p) {
    return std::uint64_t(readU32(p)) | (std::uint64_t(readU32(p + 4)) << 32);
}

/**
 * 统一路径写法：正斜杠、去掉盘符与挂载前缀、去掉前导斜杠和 "."/".."。
 * 与打包脚本的键名规范化保持一致。
 * @param path 任意来源的路径。
 * @return 规范化后的相对路径。
 */
std::string normalizePath(const std::string& path) {
    std::string text = path;
    std::replace(text.begin(), text.end(), '\\', '/');
    const auto scheme = text.find(":/");
    if (scheme != std::string::npos && scheme <= 8) {
        text = text.substr(scheme + 2);
    } else if (text.size() > 2 && text[1] == ':') {
        text = text.substr(2);
    }
    while (!text.empty() && text.front() == '/') { text.erase(text.begin()); }
    std::string out;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t slash = text.find('/', start);
        const std::size_t end = slash == std::string::npos ? text.size() : slash;
        const std::string part = text.substr(start, end - start);
        if (!part.empty() && part != "." && part != "..") {
            if (!out.empty()) { out.push_back('/'); }
            out += part;
        }
        if (slash == std::string::npos) { break; }
        start = slash + 1;
    }
    return out;
}

} // namespace

/**
 * 计算 CRC-32（IEEE 802.3，反射算法）。
 * @param data 输入字节。
 * @param bytes 字节数。
 * @param crc 上一块的返回值；首块传 0。
 * @return 更新后的 CRC。
 */
std::uint32_t crc32Ieee(const void* data, std::size_t bytes, std::uint32_t crc) {
    static std::uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t value = i;
            for (int bit = 0; bit < 8; ++bit) {
                value = (value & 1u) ? (0xEDB88320u ^ (value >> 1)) : (value >> 1);
            }
            table[i] = value;
        }
        ready = true;
    }
    crc = ~crc;
    const auto* bytesPtr = static_cast<const std::uint8_t*>(data);
    for (std::size_t i = 0; i < bytes; ++i) {
        crc = table[(crc ^ bytesPtr[i]) & 0xFFu] ^ (crc >> 8);
    }
    return ~crc;
}

ResourcePack::ResourcePack() = default;
ResourcePack::~ResourcePack() { close(); }

/**
 * 读取归档中固定字节。
 * @param offset 绝对文件偏移。
 * @param destination 目标缓冲区。
 * @param bytes 需要读取的字节数。
 * @return 成功读取返回 true。
 */
bool ResourcePack::readAt(std::uint64_t offset, void* destination, std::size_t bytes) {
    // Windows 的 long 只有 32 位，std::fseek 会把 646 MB 资源包里的高偏移
    // 截断成负数而读错位置。MSVC/MinGW 提供 64 位版本的 _fseeki64。
    if (!file_ || fseek64(file_, static_cast<std::int64_t>(offset), SEEK_SET) != 0) { return false; }
    return std::fread(destination, 1, bytes, file_) == bytes;
}

/**
 * 关闭文件并清空全部索引。
 */
void ResourcePack::close() {
    if (file_) { std::fclose(file_); file_ = nullptr; }
    entries_.clear();
    index_.clear();
    resolved_.clear();
    path_.clear();
    payloadOffset_ = payloadBytes_ = 0;
    directoryCrc_ = payloadCrc_ = 0;
}

/**
 * 打开归档并校验头部与目录 CRC。
 * @param path 归档路径。
 * @param error 失败原因。
 * @return 成功打开返回 true。
 */
bool ResourcePack::open(const char* path, std::string& error) {
    close();
    if (!path || !*path) { error = "resource pack path is empty"; return false; }
    file_ = std::fopen(path, "rb");
    if (!file_) { error = std::string("cannot open resource pack: ") + path; return false; }
    path_ = path;
    std::uint8_t header[kFixedHeader]{};
    if (!readAt(0, header, sizeof(header))) { error = "resource pack header is truncated"; close(); return false; }
    if (std::memcmp(header, kMagic, 4) != 0) { error = "resource pack magic mismatch"; close(); return false; }
    const std::uint32_t version = readU32(header + 4);
    const std::uint32_t count = readU32(header + 8);
    const std::uint32_t headerBytes = readU32(header + 12);
    if (version != kVersion) { error = "unsupported resource pack version"; close(); return false; }
    if (headerBytes != kFixedHeader) { error = "unexpected resource pack header size"; close(); return false; }
    if (count == 0 || count > 100000) { error = "resource pack entry count is out of range"; close(); return false; }
    payloadOffset_ = readU64(header + 16);
    payloadBytes_ = readU64(header + 24);
    directoryCrc_ = readU32(header + 32);
    payloadCrc_ = readU32(header + 36);

    const std::size_t tableBytes = std::size_t(count) * kEntryBytes;
    if (payloadOffset_ < kFixedHeader + tableBytes) { error = "resource pack payload overlaps its directory"; close(); return false; }
    const std::size_t nameBytes = std::size_t(payloadOffset_ - kFixedHeader - tableBytes);
    std::vector<std::uint8_t> all(kFixedHeader + tableBytes + nameBytes);
    if (!readAt(0, all.data(), all.size())) { error = "resource pack header is truncated"; close(); return false; }

    // Directory CRC covers the entry table and the name table.
    const std::uint32_t directoryCrc = crc32Ieee(all.data() + kFixedHeader, tableBytes + nameBytes);
    if (directoryCrc != directoryCrc_) { error = "resource pack directory CRC mismatch"; close(); return false; }

    const std::uint8_t* names = all.data() + kFixedHeader + tableBytes;
    entries_.reserve(count);
    std::size_t nameCursor = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint8_t* row = all.data() + kFixedHeader + std::size_t(i) * kEntryBytes;
        ResourceEntry entry;
        const std::uint16_t nameLen = readU16(row + 0);
        entry.flags = readU16(row + 2);
        entry.offset = readU64(row + 8);
        entry.size = readU64(row + 16);
        entry.crc32 = readU32(row + 24);
        if (nameCursor + nameLen > nameBytes) { error = "resource pack name table is corrupt"; close(); return false; }
        entry.key.assign(reinterpret_cast<const char*>(names + nameCursor), nameLen);
        nameCursor += nameLen;
        if (entry.size != 0 && entry.offset + entry.size > payloadBytes_) { error = "resource pack entry exceeds payload"; close(); return false; }
        index_.emplace(entry.key, entries_.size());
        entries_.push_back(std::move(entry));
    }
    return true;
}

/**
 * 全量重算载荷 CRC。
 * @param error 失败原因。
 * @return 校验通过或未记录 CRC 时返回 true。
 */
bool ResourcePack::verifyPayload(std::string& error) {
    if (!file_) { error = "resource pack is not open"; return false; }
    if (payloadCrc_ == 0) { return true; }
    if (fseek64(file_, static_cast<std::int64_t>(payloadOffset_), SEEK_SET) != 0) { error = "cannot seek resource payload"; return false; }
    std::vector<std::uint8_t> chunk(1u << 20);
    std::uint32_t crc = 0;
    std::uint64_t remaining = payloadBytes_;
    while (remaining > 0) {
        const std::size_t want = std::size_t(std::min<std::uint64_t>(remaining, chunk.size()));
        const std::size_t got = std::fread(chunk.data(), 1, want, file_);
        if (got != want) { error = "resource payload is truncated"; return false; }
        crc = crc32Ieee(chunk.data(), got, crc);
        remaining -= got;
    }
    if (crc != payloadCrc_) { error = "resource payload CRC mismatch"; return false; }
    return true;
}

/**
 * 按完整键名精确查找条目。
 * @param key 包内键名。
 * @return 命中条目或 nullptr。
 */
const ResourceEntry* ResourcePack::find(const std::string& key) const {
    const auto found = index_.find(key);
    return found == index_.end() ? nullptr : &entries_[found->second];
}

/**
 * 按最长路径后缀解析条目。
 * @param path 磁盘路径或包内键名。
 * @return 命中条目或 nullptr。
 */
const ResourceEntry* ResourcePack::resolve(const std::string& path) const {
    if (entries_.empty()) { return nullptr; }
    const std::string normalized = normalizePath(path);
    const auto cached = resolved_.find(normalized);
    if (cached != resolved_.end()) { return cached->second; }
    const ResourceEntry* match = nullptr;
    std::size_t bestLength = 0;
    // Longest suffix at a '/' boundary wins, so "roles/m1/character-sheet.bmp"
    // does not shadow "character-sheet.bmp".
    for (const auto& entry : entries_) {
        const std::string& key = entry.key;
        if (key.size() <= bestLength || key.size() > normalized.size()) { continue; }
        if (normalized.compare(normalized.size() - key.size(), key.size(), key) != 0) { continue; }
        const bool boundary = key.size() == normalized.size() ||
                              normalized[normalized.size() - key.size() - 1] == '/';
        if (boundary) { match = &entry; bestLength = key.size(); }
    }
    resolved_.emplace(normalized, match);
    return match;
}

/**
 * 读取条目并校验 CRC。
 * @param entry 目标条目。
 * @param bytes 输出缓冲。
 * @param error 失败原因。
 * @return 成功且 CRC 一致时返回 true。
 */
bool ResourcePack::read(const ResourceEntry& entry, std::vector<std::uint8_t>& bytes, std::string& error) {
    if (!file_) { error = "resource pack is not open"; return false; }
    bytes.resize(std::size_t(entry.size));
    if (entry.size == 0) { return true; }
    if (!readAt(payloadOffset_ + entry.offset, bytes.data(), bytes.size())) {
        error = "cannot read resource entry " + entry.key;
        return false;
    }
    if (crc32Ieee(bytes.data(), bytes.size()) != entry.crc32) {
        bytes.clear();
        error = "resource entry CRC mismatch: " + entry.key;
        return false;
    }
    return true;
}

/**
 * 获取全局资源仓库单例。
 * @return 进程内唯一实例。
 */
ResourceStore& ResourceStore::instance() {
    static ResourceStore store;
    return store;
}

/**
 * 打开资源包。
 * @param path 归档路径。
 * @param error 失败原因。
 * @return 成功返回 true。
 */
bool ResourceStore::openPack(const char* path, std::string& error) {
    return pack_.open(path, error);
}

/**
 * 关闭资源包，之后的读取回退到文件系统。
 */
void ResourceStore::closePack() { pack_.close(); }

/**
 * 判断路径能否被资源包或文件系统解析。
 * @param path 资源路径。
 * @return 存在返回 true。
 */
bool ResourceStore::exists(const std::string& path) const {
    if (pack_.isOpen() && pack_.resolve(path)) { return true; }
    if (std::FILE* file = std::fopen(path.c_str(), "rb")) { std::fclose(file); return true; }
    return false;
}

/**
 * 读取整个资源。
 * @param path 资源路径。
 * @param bytes 输出缓冲。
 * @return 成功返回 true。
 */
bool ResourceStore::readAll(const std::string& path, std::vector<std::uint8_t>& bytes) const {
    if (pack_.isOpen()) {
        if (const ResourceEntry* entry = pack_.resolve(path)) {
            std::string error;
            auto* self = const_cast<ResourcePack*>(&pack_);
            return self->read(*entry, bytes, error);
        }
    }
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) { return false; }
    fseek64(file, 0, SEEK_END);
    const std::int64_t length = ftell64(file);
    fseek64(file, 0, SEEK_SET);
    if (length < 0) { std::fclose(file); return false; }
    bytes.resize(std::size_t(length));
    const bool ok = length == 0 || std::fread(bytes.data(), 1, std::size_t(length), file) == std::size_t(length);
    std::fclose(file);
    return ok;
}

/**
 * 加载 BMP 贴图。
 * @param path 资源路径。
 * @return 成功返回 SDL 表面，调用方负责 SDL_FreeSurface。
 */
SDL_Surface* ResourceStore::loadBmp(const std::string& path) const {
    std::vector<std::uint8_t> bytes;
    if (!readAll(path, bytes) || bytes.empty()) { return nullptr; }
    std::uint8_t* copy = static_cast<std::uint8_t*>(SDL_malloc(bytes.size()));
    if (!copy) { return nullptr; }
    std::memcpy(copy, bytes.data(), bytes.size());
    SDL_RWops* ops = SDL_RWFromConstMem(copy, int(bytes.size()));
    if (!ops) { SDL_free(copy); return nullptr; }
    SDL_Surface* surface = SDL_LoadBMP_RW(ops, 0);
    SDL_RWclose(ops);
    SDL_free(copy);
    return surface;
}

/**
 * 加载 WAV 音频。
 * @param path 资源路径。
 * @param spec 输出音频格式。
 * @param bytes 输出样本缓冲，调用方用 SDL_FreeWAV 释放。
 * @param length 输出字节数。
 * @return 成功返回 true。
 */
bool ResourceStore::loadWav(const std::string& path, SDL_AudioSpec* spec, std::uint8_t** bytes,
                            std::uint32_t* length) const {
    std::vector<std::uint8_t> data;
    if (!readAll(path, data) || data.size() < 12) { return false; }
    std::uint8_t* copy = static_cast<std::uint8_t*>(SDL_malloc(data.size()));
    if (!copy) { return false; }
    std::memcpy(copy, data.data(), data.size());
    SDL_RWops* ops = SDL_RWFromConstMem(copy, int(data.size()));
    if (!ops) { SDL_free(copy); return false; }
    const bool ok = SDL_LoadWAV_RW(ops, 1, spec, bytes, length) != nullptr;
    SDL_free(copy);
    return ok;
}

/**
 * 加载 BMP 贴图的便捷封装。
 * @param path 资源路径。
 * @return SDL 表面或 nullptr。
 */
SDL_Surface* loadBmpResource(const std::string& path) {
    return ResourceStore::instance().loadBmp(path);
}

/**
 * 读取文本资源的便捷封装。
 * @param path 资源路径。
 * @param text 输出文本。
 * @return 成功返回 true。
 */
bool readTextResource(const std::string& path, std::string& text) {
    std::vector<std::uint8_t> bytes;
    if (!ResourceStore::instance().readAll(path, bytes)) { return false; }
    text.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    // 资源包里的文本保留打包时的换行符；统一成 LF 后，原来按文本模式
    // 打开文件得到的解析行为在 Windows 与 Switch 上完全一致。
    std::string normalized;
    normalized.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') { continue; }
        normalized.push_back(text[i]);
    }
    text.swap(normalized);
    return true;
}

/**
 * 判断资源是否存在的便捷封装。
 * @param path 资源路径。
 * @return 存在返回 true。
 */
bool resourceExists(const std::string& path) {
    return ResourceStore::instance().exists(path);
}

} // namespace heroroad
