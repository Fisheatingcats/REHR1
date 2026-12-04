#pragma once

#include "game/save_compress.hpp"
#include "game/save_game.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

namespace heroroad {

/// 单个存档槽位在映射表（accounts.map）中的记录。
struct AccountSlotEntry {
    std::string slotId;            ///< 槽位标识，如 "slot_01"。
    std::string relPath;           ///< 相对 saves 根目录的 SD 卡路径，如 "acc_0001/slot_01.hrz"。
    std::string label;             ///< 展示名称（支持 UTF-8 中文）。
    std::uint32_t generation = 0;  ///< 递增代次号。
    int level = 1;                 ///< 角色等级摘要。
    bool mage = false;             ///< 职业摘要：true 为法师，false 为战士。
    bool cleared = false;          ///< 通关状态摘要。
    bool hasData = false;          ///< 该槽位是否已实际写入存档文件。
    SaveCodec codec = SaveCodec::Lzss;
    std::uint32_t rawBytes = 0;    ///< 压缩前原始字节数。
    std::uint32_t packedBytes = 0; ///< 压缩后磁盘字节数。

    int ratioPercent() const {
        if (rawBytes == 0) { return 100; }
        return int((static_cast<std::uint64_t>(packedBytes) * 100u + rawBytes / 2u) / rawBytes);
    }
};

/// 单个玩家账号在映射表（accounts.map）中的记录。
struct AccountEntry {
    std::string accountId;    ///< 账号标识，如 "acc_0001"。
    std::string dirName;      ///< 对应 SD 卡子目录名，如 "acc_0001"。
    std::string displayName;  ///< 账号显示名，如 "勇者一号"。
    std::string activeSlotId; ///< 该账号上次激活的槽位 ID。
    std::vector<AccountSlotEntry> slots;
};

namespace detail {

inline std::string encodeTokenField(const std::string& input) {
    if (input.empty()) { return "%EMPTY%"; }
    std::string out;
    out.reserve(input.size() + 8);
    for (unsigned char ch : input) {
        if (ch <= 0x20 || ch == '%' || ch == 0x7F) {
            static constexpr char kHex[] = "0123456789ABCDEF";
            out.push_back('%');
            out.push_back(kHex[(ch >> 4) & 0x0F]);
            out.push_back(kHex[ch & 0x0F]);
        } else {
            out.push_back(static_cast<char>(ch));
        }
    }
    return out;
}

inline int hexDigitValue(char c) {
    if (c >= '0' && c <= '9') { return c - '0'; }
    if (c >= 'A' && c <= 'F') { return c - 'A' + 10; }
    if (c >= 'a' && c <= 'f') { return c - 'a' + 10; }
    return -1;
}

inline std::string decodeTokenField(const std::string& input) {
    if (input == "%EMPTY%") { return {}; }
    std::string out;
    out.reserve(input.size());
    for (std::size_t i = 0; i < input.size(); ++i) {
        if (input[i] == '%' && i + 2 < input.size()) {
            const int hi = hexDigitValue(input[i + 1]);
            const int lo = hexDigitValue(input[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(input[i]);
    }
    return out;
}

inline std::string formatSeqId(const char* prefix, int seq, int digits) {
    std::string num = std::to_string(seq);
    while (int(num.size()) < digits) { num.insert(num.begin(), '0'); }
    return std::string(prefix) + num;
}

inline bool parseTrailingSeq(const std::string& id, const char* prefix, int& outSeq) {
    const std::string p(prefix);
    if (id.rfind(p, 0) != 0 || id.size() <= p.size()) { return false; }
    int val = 0;
    for (std::size_t i = p.size(); i < id.size(); ++i) {
        if (id[i] < '0' || id[i] > '9') { return false; }
        val = val * 10 + (id[i] - '0');
    }
    outSeq = val;
    return val > 0;
}

inline bool writeFileAll(const std::string& path, const std::string& data) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) { return false; }
    if (!data.empty()) { file.write(data.data(), static_cast<std::streamsize>(data.size())); }
    file.flush();
    return file.good();
}

inline bool readFileAll(const std::string& path, std::string& out, bool& missingOut) {
    missingOut = false;
    errno = 0;
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        missingOut = (errno == ENOENT);
        return false;
    }
    out.assign((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return true;
}

/// 原子发布写入（参考 Switch persistence 规范：先写 .tmp，再借助 .bak 完成替换，
/// 避免 Horizon rename 在目标已存在时失败并保留崩溃恢复备份）。
inline bool atomicWritePublishedFile(const std::string& targetPath, const std::string& bytes) {
    const std::string tmpPath = targetPath + ".tmp";
    const std::string bakPath = targetPath + ".bak";
    std::error_code ec;
    std::filesystem::remove(tmpPath, ec);
    if (!writeFileAll(tmpPath, bytes)) {
        std::filesystem::remove(tmpPath, ec);
        return false;
    }
    const bool targetExists = std::filesystem::exists(targetPath, ec);
    if (targetExists) {
        std::filesystem::remove(bakPath, ec);
        std::filesystem::rename(targetPath, bakPath, ec);
        if (ec) {
            std::filesystem::remove(tmpPath, ec);
            return false;
        }
    }
    std::filesystem::rename(tmpPath, targetPath, ec);
    if (ec) {
        if (targetExists) {
            std::error_code restoreEc;
            std::filesystem::rename(bakPath, targetPath, restoreEc);
        }
        std::filesystem::remove(tmpPath, ec);
        return false;
    }
    if (targetExists) {
        std::filesystem::remove(bakPath, ec);
    }
    return true;
}

} // namespace detail

/// 多账号存档映射表（accounts.map）：负责账号/槽位与 SD 卡路径及元数据的双向映射与校验。
struct AccountMappingTable {
    std::string activeAccountId = "acc_0001";
    std::string activeSlotId = "slot_01";
    std::vector<AccountEntry> accounts;

    void ensureDefaultAccount() {
        if (accounts.empty()) {
            AccountEntry def;
            def.accountId = "acc_0001";
            def.dirName = "acc_0001";
            def.displayName = "勇者1号";
            def.activeSlotId = "slot_01";
            AccountSlotEntry slot;
            slot.slotId = "slot_01";
            slot.relPath = "acc_0001/slot_01.hrz";
            slot.label = "主线存档";
            def.slots.push_back(std::move(slot));
            accounts.push_back(std::move(def));
            activeAccountId = "acc_0001";
            activeSlotId = "slot_01";
            return;
        }
        AccountEntry* acc = findAccountMutable(activeAccountId);
        if (!acc) {
            acc = &accounts.front();
            activeAccountId = acc->accountId;
        }
        if (acc->slots.empty()) {
            AccountSlotEntry slot;
            slot.slotId = "slot_01";
            slot.relPath = acc->dirName + "/slot_01.hrz";
            slot.label = "主线存档";
            acc->slots.push_back(std::move(slot));
        }
        if (!findSlot(acc->accountId, activeSlotId)) {
            if (!acc->activeSlotId.empty() && findSlot(acc->accountId, acc->activeSlotId)) {
                activeSlotId = acc->activeSlotId;
            } else {
                activeSlotId = acc->slots.front().slotId;
                acc->activeSlotId = activeSlotId;
            }
        }
    }

    const AccountEntry* findAccount(const std::string& accountId) const {
        for (const auto& acc : accounts) {
            if (acc.accountId == accountId) { return &acc; }
        }
        return nullptr;
    }

    AccountEntry* findAccountMutable(const std::string& accountId) {
        for (auto& acc : accounts) {
            if (acc.accountId == accountId) { return &acc; }
        }
        return nullptr;
    }

    const AccountSlotEntry* findSlot(const std::string& accountId, const std::string& slotId) const {
        const AccountEntry* acc = findAccount(accountId);
        if (!acc) { return nullptr; }
        for (const auto& slot : acc->slots) {
            if (slot.slotId == slotId) { return &slot; }
        }
        return nullptr;
    }

    AccountSlotEntry* findSlotMutable(const std::string& accountId, const std::string& slotId) {
        AccountEntry* acc = findAccountMutable(accountId);
        if (!acc) { return nullptr; }
        for (auto& slot : acc->slots) {
            if (slot.slotId == slotId) { return &slot; }
        }
        return nullptr;
    }

    std::string resolveSlotRelPath(const std::string& accountId, const std::string& slotId) const {
        const AccountSlotEntry* slot = findSlot(accountId, slotId);
        return slot ? slot->relPath : std::string{};
    }

    std::string serializeBody() const {
        std::ostringstream out;
        out << "active_account " << detail::encodeTokenField(activeAccountId) << '\n';
        out << "active_slot " << detail::encodeTokenField(activeSlotId) << '\n';
        out << "accounts " << accounts.size() << '\n';
        for (const auto& acc : accounts) {
            out << "account "
                << detail::encodeTokenField(acc.accountId) << ' '
                << detail::encodeTokenField(acc.dirName) << ' '
                << detail::encodeTokenField(acc.displayName) << ' '
                << detail::encodeTokenField(acc.activeSlotId) << ' '
                << acc.slots.size() << '\n';
            for (const auto& s : acc.slots) {
                out << "slot "
                    << detail::encodeTokenField(s.slotId) << ' '
                    << detail::encodeTokenField(s.relPath) << ' '
                    << detail::encodeTokenField(s.label) << ' '
                    << s.generation << ' '
                    << s.level << ' '
                    << int(s.mage) << ' '
                    << int(s.cleared) << ' '
                    << int(s.hasData) << ' '
                    << int(s.codec) << ' '
                    << s.rawBytes << ' '
                    << s.packedBytes << '\n';
            }
        }
        return out.str();
    }

    std::string serialize() const {
        const std::string body = serializeBody();
        std::ostringstream out;
        out << "YONGZHE_MAP_V1 " << std::hex << saveChecksum(body) << std::dec << '\n' << body;
        return out.str();
    }

    bool parse(const std::string& text) {
        const std::size_t nl = text.find('\n');
        if (nl == std::string::npos) { return false; }
        std::istringstream head(text.substr(0, nl));
        std::string magic;
        unsigned checksum = 0;
        char extra = 0;
        if (!(head >> magic >> std::hex >> checksum >> std::dec) || (head >> extra) ||
            magic != "YONGZHE_MAP_V1") {
            return false;
        }
        const std::string body = text.substr(nl + 1);
        if (saveChecksum(body) != checksum) { return false; }

        std::istringstream in(body);
        std::string tag, tokAcc, tokSlot;
        std::size_t accCount = 0;
        if (!(in >> tag >> tokAcc) || tag != "active_account") { return false; }
        if (!(in >> tag >> tokSlot) || tag != "active_slot") { return false; }
        if (!(in >> tag >> accCount) || tag != "accounts" || accCount > 64) { return false; }

        AccountMappingTable parsed;
        parsed.activeAccountId = detail::decodeTokenField(tokAcc);
        parsed.activeSlotId = detail::decodeTokenField(tokSlot);
        parsed.accounts.resize(accCount);
        for (std::size_t i = 0; i < accCount; ++i) {
            AccountEntry& acc = parsed.accounts[i];
            std::string aId, aDir, aName, aActive;
            std::size_t slotCount = 0;
            if (!(in >> tag >> aId >> aDir >> aName >> aActive >> slotCount) ||
                tag != "account" || slotCount > 32) {
                return false;
            }
            acc.accountId = detail::decodeTokenField(aId);
            acc.dirName = detail::decodeTokenField(aDir);
            acc.displayName = detail::decodeTokenField(aName);
            acc.activeSlotId = detail::decodeTokenField(aActive);
            if (acc.accountId.empty() || acc.dirName.empty()) { return false; }
            acc.slots.resize(slotCount);
            for (std::size_t j = 0; j < slotCount; ++j) {
                AccountSlotEntry& s = acc.slots[j];
                std::string sId, sRel, sLabel;
                int mage = 0, cleared = 0, hasData = 0, codec = 0;
                if (!(in >> tag >> sId >> sRel >> sLabel >> s.generation >> s.level >>
                      mage >> cleared >> hasData >> codec >> s.rawBytes >> s.packedBytes) ||
                    tag != "slot" || s.level < 1 || s.level > 40 ||
                    (mage != 0 && mage != 1) || (cleared != 0 && cleared != 1) ||
                    (hasData != 0 && hasData != 1) || (codec != 0 && codec != 1)) {
                    return false;
                }
                s.slotId = detail::decodeTokenField(sId);
                s.relPath = detail::decodeTokenField(sRel);
                s.label = detail::decodeTokenField(sLabel);
                s.mage = (mage != 0);
                s.cleared = (cleared != 0);
                s.hasData = (hasData != 0);
                s.codec = static_cast<SaveCodec>(codec);
                if (s.slotId.empty() || s.relPath.empty()) { return false; }
            }
        }
        std::string trailing;
        if (in >> trailing) { return false; }
        parsed.ensureDefaultAccount();
        *this = std::move(parsed);
        return true;
    }
};

/**
 * 多账号 SD 卡存档仓库：
 * - 目录规划：Switch 下位于 sdmc:/switch/hero-road/saves/，PC 位于存档同级 saves/；
 * - 映射表：accounts.map 维护账号、显示名、槽位与 SD 卡相对路径的映射及压缩元信息；
 * - 压缩存储：所有槽位通过 HRLZ (LZSS/Raw + FNV-1a) 压缩为 *.hrz 文件并使用 .tmp/.bak 原子替换。
 */
class SaveRepository {
public:
    using EnsureDirFn = bool (*)(const char*);
    using CommitFn = bool (*)(const char*);

    SaveRepository() = default;

    explicit SaveRepository(std::string rootDir, EnsureDirFn ensureFn = nullptr,
                            CommitFn commitFn = nullptr)
        : rootDir_(normalizeDir(std::move(rootDir))),
          ensureDirFn_(ensureFn),
          commitFn_(commitFn) {}

    /// 根据 saveBase 推导多账号存档根目录。Switch 端固定使用 sdmc:/switch/hero-road/saves。
    static std::string rootDirForSaveBase(const char* saveBase) {
        if (!saveBase || !*saveBase) { return {}; }
        std::string s(saveBase);
        std::replace(s.begin(), s.end(), '\\', '/');
        if (s.rfind("sdmc:/", 0) == 0) {
            return "sdmc:/switch/hero-road/saves";
        }
        const std::size_t slash = s.find_last_of('/');
        if (slash == std::string::npos) { return "saves"; }
        return s.substr(0, slash) + "/saves";
    }

    const std::string& rootDir() const { return rootDir_; }
    std::string indexPath() const { return rootDir_.empty() ? std::string{} : rootDir_ + "/accounts.map"; }
    const AccountMappingTable& table() const { return table_; }

    /// 根据映射表解析指定账号和槽位对应的完整 SD 卡/磁盘路径。
    std::string resolveSlotFullPath(const std::string& accountId, const std::string& slotId) const {
        if (rootDir_.empty()) { return {}; }
        const std::string rel = table_.resolveSlotRelPath(accountId, slotId);
        return rel.empty() ? std::string{} : rootDir_ + "/" + rel;
    }

    /// 供界面展示使用的简短映射描述路径。
    std::string activeRelativePath() const {
        return table_.resolveSlotRelPath(table_.activeAccountId, table_.activeSlotId);
    }

    bool ensureDirectory(const std::string& dir) const {
        if (dir.empty()) { return false; }
        if (ensureDirFn_) { return ensureDirFn_(dir.c_str()); }
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        return !ec;
    }

    void commitPath(const std::string& path) const {
        if (commitFn_ && !path.empty()) { commitFn_(path.c_str()); }
    }

    /// 加载 accounts.map 映射表；若不存在则初始化默认账号，并尝试迁移旧版 .player.a/.b 存档。
    bool initialize(const char* legacySaveBase = nullptr) {
        if (rootDir_.empty()) { return false; }
        if (!ensureDirectory(rootDir_)) { return false; }

        std::string rawMap;
        bool missing = false;
        const std::string mapFile = indexPath();
        if (detail::readFileAll(mapFile, rawMap, missing) && table_.parse(rawMap)) {
            if (const auto* acc = table_.findAccount(table_.activeAccountId)) {
                ensureDirectory(rootDir_ + "/" + acc->dirName);
            }
            return true;
        }

        // 若映射表缺失或损坏，构建默认映射并尝试从旧单账号存档迁移。
        table_ = {};
        table_.ensureDefaultAccount();
        ensureDirectory(rootDir_ + "/acc_0001");
        if (legacySaveBase && *legacySaveBase) {
            SaveGame legacy;
            if (loadSaveGame(legacySaveBase, legacy) && legacy.generation > 0) {
                CompressStats st;
                saveSlot(table_.activeAccountId, table_.activeSlotId, legacy, "主线存档", &st);
                return true;
            }
        }
        return persistIndex();
    }

    bool persistIndex() const {
        if (rootDir_.empty()) { return false; }
        if (!ensureDirectory(rootDir_)) { return false; }
        const std::string mapFile = indexPath();
        const bool ok = detail::atomicWritePublishedFile(mapFile, table_.serialize());
        if (ok) { commitPath(mapFile); }
        return ok;
    }

    bool selectAccountSlot(const std::string& accountId, const std::string& slotId) {
        AccountEntry* acc = table_.findAccountMutable(accountId);
        if (!acc) { return false; }
        std::string chosenSlot = slotId;
        if (chosenSlot.empty() || !table_.findSlot(accountId, chosenSlot)) {
            if (!acc->activeSlotId.empty() && table_.findSlot(accountId, acc->activeSlotId)) {
                chosenSlot = acc->activeSlotId;
            } else if (!acc->slots.empty()) {
                chosenSlot = acc->slots.front().slotId;
            } else {
                return false;
            }
        }
        table_.activeAccountId = acc->accountId;
        table_.activeSlotId = chosenSlot;
        acc->activeSlotId = chosenSlot;
        return persistIndex();
    }

    /// 新建账号（在 SD 卡分配独立子目录 acc_XXXX 与初始 slot_01，并写入映射表）。
    std::string createAccount(const std::string& displayName, bool selectNew = true) {
        if (rootDir_.empty() || table_.accounts.size() >= 32) { return {}; }
        int maxSeq = 0;
        for (const auto& acc : table_.accounts) {
            int seq = 0;
            if (detail::parseTrailingSeq(acc.accountId, "acc_", seq)) {
                maxSeq = std::max(maxSeq, seq);
            }
        }
        const int nextSeq = maxSeq + 1;
        AccountEntry acc;
        acc.accountId = detail::formatSeqId("acc_", nextSeq, 4);
        acc.dirName = acc.accountId;
        acc.displayName = displayName.empty()
            ? ("勇者" + std::to_string(nextSeq) + "号")
            : displayName;
        acc.activeSlotId = "slot_01";

        AccountSlotEntry slot;
        slot.slotId = "slot_01";
        slot.relPath = acc.dirName + "/slot_01.hrz";
        slot.label = "主线存档";
        acc.slots.push_back(std::move(slot));

        if (!ensureDirectory(rootDir_ + "/" + acc.dirName)) { return {}; }
        const std::string createdId = acc.accountId;
        table_.accounts.push_back(std::move(acc));
        if (selectNew) {
            table_.activeAccountId = createdId;
            table_.activeSlotId = "slot_01";
        }
        if (!persistIndex()) { return {}; }
        return createdId;
    }

    bool renameAccount(const std::string& accountId, const std::string& newName) {
        if (newName.empty()) { return false; }
        AccountEntry* acc = table_.findAccountMutable(accountId);
        if (!acc) { return false; }
        acc->displayName = newName;
        return persistIndex();
    }

    bool deleteAccount(const std::string& accountId) {
        if (table_.accounts.size() <= 1) { return false; }
        auto it = std::find_if(table_.accounts.begin(), table_.accounts.end(),
                               [&](const AccountEntry& a) { return a.accountId == accountId; });
        if (it == table_.accounts.end()) { return false; }
        std::error_code ec;
        for (const auto& s : it->slots) {
            std::filesystem::remove(rootDir_ + "/" + s.relPath, ec);
        }
        std::filesystem::remove(rootDir_ + "/" + it->dirName, ec);
        table_.accounts.erase(it);
        table_.ensureDefaultAccount();
        const bool ok = persistIndex();
        commitPath(rootDir_);
        return ok;
    }

    /// 在指定账号下新增存档槽位并映射到独立压缩文件。
    std::string createSlot(const std::string& accountId, const std::string& label, bool selectNew = true) {
        AccountEntry* acc = table_.findAccountMutable(accountId);
        if (!acc || acc->slots.size() >= 16) { return {}; }
        int maxSeq = 0;
        for (const auto& s : acc->slots) {
            int seq = 0;
            if (detail::parseTrailingSeq(s.slotId, "slot_", seq)) {
                maxSeq = std::max(maxSeq, seq);
            }
        }
        const int nextSeq = maxSeq + 1;
        AccountSlotEntry slot;
        slot.slotId = detail::formatSeqId("slot_", nextSeq, 2);
        slot.relPath = acc->dirName + "/" + slot.slotId + ".hrz";
        slot.label = label.empty() ? ("存档 " + std::to_string(nextSeq)) : label;
        const std::string createdId = slot.slotId;
        acc->slots.push_back(std::move(slot));
        if (selectNew) {
            acc->activeSlotId = createdId;
            table_.activeAccountId = acc->accountId;
            table_.activeSlotId = createdId;
        }
        if (!persistIndex()) { return {}; }
        return createdId;
    }

    bool deleteSlot(const std::string& accountId, const std::string& slotId) {
        AccountEntry* acc = table_.findAccountMutable(accountId);
        if (!acc) { return false; }
        auto it = std::find_if(acc->slots.begin(), acc->slots.end(),
                               [&](const AccountSlotEntry& s) { return s.slotId == slotId; });
        if (it == acc->slots.end()) { return false; }
        std::error_code ec;
        std::filesystem::remove(rootDir_ + "/" + it->relPath, ec);
        if (acc->slots.size() <= 1) {
            it->hasData = false;
            it->generation = 0;
            it->level = 1;
            it->mage = false;
            it->cleared = false;
            it->rawBytes = 0;
            it->packedBytes = 0;
        } else {
            acc->slots.erase(it);
        }
        table_.ensureDefaultAccount();
        const bool ok = persistIndex();
        commitPath(rootDir_);
        return ok;
    }

    /// 使用 HRLZ 压缩算法将存档原子写入指定账号槽位，并同步更新 accounts.map 映射表。
    bool saveSlot(const std::string& accountId, const std::string& slotId,
                  SaveGame& save, const std::string& slotLabel = {}, CompressStats* statsOut = nullptr) {
        if (rootDir_.empty() || save.generation == std::numeric_limits<std::uint32_t>::max()) {
            return false;
        }
        AccountEntry* acc = table_.findAccountMutable(accountId);
        AccountSlotEntry* slot = table_.findSlotMutable(accountId, slotId);
        if (!acc || !slot) { return false; }
        if (!ensureDirectory(rootDir_ + "/" + acc->dirName)) { return false; }

        const std::uint32_t nextGen = std::max(save.generation, slot->generation) + 1;
        const std::string body = savePayload(save);
        std::ostringstream plain;
        plain << "YONGZHE_PLAYER_V1 " << nextGen << ' ' << std::hex << saveChecksum(body) << std::dec << '\n' << body;

        std::string packed;
        CompressStats stats;
        packSaveBytes(plain.str(), packed, &stats);

        const std::string fullPath = rootDir_ + "/" + slot->relPath;
        if (!detail::atomicWritePublishedFile(fullPath, packed)) { return false; }
        commitPath(fullPath);

        save.generation = nextGen;
        save.active = 0;
        slot->generation = nextGen;
        slot->level = save.level;
        slot->mage = save.mage;
        slot->cleared = save.level1Cleared;
        slot->hasData = true;
        slot->codec = stats.codec;
        slot->rawBytes = stats.rawBytes;
        slot->packedBytes = stats.packedBytes;
        if (!slotLabel.empty()) { slot->label = slotLabel; }
        acc->activeSlotId = slot->slotId;
        table_.activeAccountId = acc->accountId;
        table_.activeSlotId = slot->slotId;
        if (statsOut) { *statsOut = stats; }
        return persistIndex();
    }

    bool saveActive(SaveGame& save, const std::string& slotLabel = {}, CompressStats* statsOut = nullptr) {
        return saveSlot(table_.activeAccountId, table_.activeSlotId, save, slotLabel, statsOut);
    }

    /// 读取并解压指定账号槽位；槽位尚无数据时返回 SaveRead::Missing 并清零 out。
    SaveRead loadSlot(const std::string& accountId, const std::string& slotId,
                      SaveGame& out, CompressStats* statsOut = nullptr) const {
        const std::string fullPath = resolveSlotFullPath(accountId, slotId);
        if (fullPath.empty()) {
            out = {};
            return SaveRead::Missing;
        }
        std::string packed;
        bool missing = false;
        if (!detail::readFileAll(fullPath, packed, missing)) {
            out = {};
            return missing ? SaveRead::Missing : SaveRead::Invalid;
        }
        std::string plain;
        if (!unpackSaveBytes(packed, plain, statsOut)) {
            return SaveRead::Invalid;
        }
        const std::size_t nl = plain.find('\n');
        if (nl == std::string::npos) { return SaveRead::Invalid; }
        std::istringstream head(plain.substr(0, nl));
        std::string magic;
        unsigned generation = 0, checksum = 0;
        char extra = 0;
        if (!(head >> magic >> generation >> std::hex >> checksum >> std::dec) || (head >> extra) ||
            magic != "YONGZHE_PLAYER_V1" || generation == 0) {
            return SaveRead::Invalid;
        }
        const std::string body = plain.substr(nl + 1);
        if (saveChecksum(body) != checksum) { return SaveRead::Invalid; }
        SaveGame parsed;
        if (!parseSavePayload(body, parsed)) { return SaveRead::Invalid; }
        parsed.generation = generation;
        parsed.active = 0;
        out = std::move(parsed);
        return SaveRead::Valid;
    }

    SaveRead loadActive(SaveGame& out, CompressStats* statsOut = nullptr) const {
        return loadSlot(table_.activeAccountId, table_.activeSlotId, out, statsOut);
    }

private:
    static std::string normalizeDir(std::string dir) {
        std::replace(dir.begin(), dir.end(), '\\', '/');
        while (dir.size() > 1 && dir.back() == '/') { dir.pop_back(); }
        return dir;
    }

    std::string rootDir_;
    EnsureDirFn ensureDirFn_ = nullptr;
    CommitFn commitFn_ = nullptr;
    AccountMappingTable table_;
};

} // namespace heroroad
