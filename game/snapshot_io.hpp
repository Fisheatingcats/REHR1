#pragma once

// 确定性快照的字节编解码原语(联机架构文档 §4.2 SceneSnapshot)。
//
// 快照必须跨平台逐字节一致:所有整数用 zigzag + LEB128 变长编码,枚举按 int
// 处理,布尔按 0/1。不写入指针、填充字节或浮点,因此 Switch(ARM64)与 PC
// (x86-64)生成与解析的快照完全相同。
//
// 约定:snap(sink, value) 在写入侧按值接收(接受 const 成员),在读取侧按引用
// 接收并写回。因此同一个模板函数(如 snapActor)既能用于 const 捕获,也能用于
// 非 const 恢复,字段顺序天然对称。

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

namespace heroroad {

// 快照写入器:追加到内部字节缓冲。读取方按同样的顺序调用 snap 即可。
class SnapshotWriter {
public:
    void putBool(bool value) { putU32(value ? 1u : 0u); }
    void putU32(std::uint32_t value) {
        while (value >= 0x80u) {
            bytes_.push_back(std::uint8_t(value | 0x80u));
            value >>= 7;
        }
        bytes_.push_back(std::uint8_t(value));
    }
    void putU64(std::uint64_t value) {
        while (value >= 0x80u) {
            bytes_.push_back(std::uint8_t(value | 0x80u));
            value >>= 7;
        }
        bytes_.push_back(std::uint8_t(value));
    }
    // 有符号整数用 zigzag 映射后再按无符号编码,小负数同样只占 1 字节。
    void putI32(int value) {
        const std::uint32_t zigzag = (std::uint32_t(value) << 1) ^ std::uint32_t(value >> 31);
        putU32(zigzag);
    }

    const std::vector<std::uint8_t>& bytes() const { return bytes_; }
    std::vector<std::uint8_t> take() { return std::move(bytes_); }

private:
    std::vector<std::uint8_t> bytes_;
};

// 快照读取器:越界/截断后 ok() 变为 false,所有后续读取返回 0,因此解析
// 失败不会读到半截垃圾数据。
class SnapshotReader {
public:
    SnapshotReader(const std::uint8_t* data, std::size_t size) : data_(data), size_(size) {}
    explicit SnapshotReader(const std::vector<std::uint8_t>& bytes) : data_(bytes.data()), size_(bytes.size()) {}

    bool ok() const { return ok_; }
    bool atEnd() const { return pos_ == size_; }

    bool getBool() { return getU32() != 0; }
    std::uint32_t getU32() {
        std::uint32_t value = 0;
        int shift = 0;
        while (true) {
            if (pos_ >= size_) { ok_ = false; return 0; }
            const std::uint8_t byte = data_[pos_++];
            value |= std::uint32_t(byte & 0x7Fu) << shift;
            if ((byte & 0x80u) == 0) { return value; }
            shift += 7;
            if (shift > 28) { ok_ = false; return 0; }
        }
    }
    std::uint64_t getU64() {
        std::uint64_t value = 0;
        int shift = 0;
        while (true) {
            if (pos_ >= size_) { ok_ = false; return 0; }
            const std::uint8_t byte = data_[pos_++];
            value |= std::uint64_t(byte & 0x7Fu) << shift;
            if ((byte & 0x80u) == 0) { return value; }
            shift += 7;
            if (shift > 63) { ok_ = false; return 0; }
        }
    }
    int getI32() {
        const std::uint32_t zigzag = getU32();
        return int((zigzag >> 1) ^ (0u - (zigzag & 1u)));
    }

private:
    const std::uint8_t* data_ = nullptr;
    std::size_t size_ = 0;
    std::size_t pos_ = 0;
    bool ok_ = true;
};

// ---- 写入侧:按值接收,const 与非 const 值都可传入。 ----
inline void snap(SnapshotWriter& w, bool value) { w.putBool(value); }
inline void snap(SnapshotWriter& w, int value) { w.putI32(value); }
inline void snap(SnapshotWriter& w, std::uint32_t value) { w.putU32(value); }
inline void snap(SnapshotWriter& w, std::uint64_t value) { w.putU64(value); }

// ---- 读取侧:按引用接收并写回。 ----
inline void snap(SnapshotReader& r, bool& value) { value = r.getBool(); }
inline void snap(SnapshotReader& r, int& value) { value = r.getI32(); }
inline void snap(SnapshotReader& r, std::uint32_t& value) { value = r.getU32(); }
inline void snap(SnapshotReader& r, std::uint64_t& value) { value = r.getU64(); }

// 枚举:写入按值,读取按引用;底层统一当 int 处理,枚举类只用 0..N。
template <typename Enum>
std::enable_if_t<std::is_enum_v<Enum>> snap(SnapshotWriter& w, Enum value) {
    w.putI32(int(value));
}
template <typename Enum>
std::enable_if_t<std::is_enum_v<Enum>> snap(SnapshotReader& r, Enum& value) {
    value = Enum(r.getI32());
}

} // namespace heroroad
