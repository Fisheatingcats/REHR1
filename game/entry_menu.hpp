#pragma once

namespace heroroad {

// LanMenu/LanClient are the port's additions for the LAN (M3) submenu: the
// original Flash build had no networking. LanMenu is the mode picker
// (create / join / back), LanClient lists discovered rooms plus a rescan row.
enum class EntryPage { Main, Single, Two, LanMenu, LanClient };

enum class EntryCommand {
    None,
    OpenSingle,
    OpenTwo,
    NewGame,
    Continue,
    Settings,
    Help,
    Maker,
    Back,
    // 新增:局域网联机。OpenLan 打开模式选择页;LanHostRoom 创建房间等待客机;
    // LanClientFind 扫描局域网房间;LanStart 对选中房间发起加入。
    OpenLan,
    LanHostRoom,
    LanClientFind,
    LanStart
};

// Pure menu state; SDL input and rendering stay in platform/sdl_main.cpp.
class EntryMenu {
public:
    static constexpr int kMainItems = 5;
    static constexpr int kSingleItems = 2;
    static constexpr int kSingleItemsWithSave = 3;
    static constexpr int kTwoItems = 3;
    // 局域网模式选择页:创建房间 / 加入房间 / 返回。
    static constexpr int kLanMenuItems = 3;
    static constexpr int kLanMaxRooms = 8;

    EntryPage page() const { return page_; }
    int selection() const { return selection_; }
    int itemCount() const {
        if (page_ == EntryPage::Main) { return kMainItems; }
        if (page_ == EntryPage::Single) { return hasSave_ ? kSingleItemsWithSave : kSingleItems; }
        if (page_ == EntryPage::Two) { return kTwoItems; }
        if (page_ == EntryPage::LanMenu) { return kLanMenuItems; }
        // 客机页:发现到的房间行 + 返回一行。
        return lanRoomCount_ + 1;
    }

    // Main.checkDate(1): menu3 with Continue is only shown when a save exists.
    bool hasSave() const { return hasSave_; }
    void setHasSave(bool value) {
        hasSave_ = value;
        if (selection_ >= itemCount()) { selection_ = itemCount() - 1; }
    }
    // 客机房间列表:0 个房间时只剩"返回"一行。
    int lanRoomCount() const { return lanRoomCount_; }
    void setLanRoomCount(int count) {
        lanRoomCount_ = count < 0 ? 0 : count > kLanMaxRooms ? kLanMaxRooms : count;
        if (selection_ >= itemCount()) { selection_ = itemCount() - 1; }
        if (selection_ < 0) { selection_ = 0; }
    }
    // 客机页:选中的房间下标;等于房间数表示选中了"返回"。
    int lanSelectedRoom() const {
        return page_ == EntryPage::LanClient && selection_ < lanRoomCount_ ? selection_ : -1;
    }
    int lanBackRow() const { return lanRoomCount_; }

    void reset() { page_ = EntryPage::Main; selection_ = 0; }
    void open(EntryPage page) { page_ = page; selection_ = 0; }
    void setSelection(int index) { if (index >= 0 && index < itemCount()) { selection_ = index; } }
    void move(int delta) {
        const int count = itemCount();
        selection_ = (selection_ + delta % count + count) % count;
    }

    EntryCommand activate() {
        if (page_ == EntryPage::Main) {
            if (selection_ == 0) { open(EntryPage::Single); return EntryCommand::OpenSingle; }
            if (selection_ == 1) { open(EntryPage::Two); return EntryCommand::OpenTwo; }
            return selection_ == 2 ? EntryCommand::Settings :
                   selection_ == 3 ? EntryCommand::Help : EntryCommand::Maker;
        }
        if (page_ == EntryPage::Single) {
            if (selection_ == 0) { return EntryCommand::NewGame; }
            if (hasSave_ && selection_ == 1) { return EntryCommand::Continue; }
            open(EntryPage::Main);
            return EntryCommand::Back;
        }
        if (page_ == EntryPage::Two) {
            if (selection_ == 0) { return EntryCommand::NewGame; }   // 本地双人同屏
            if (selection_ == 1) { open(EntryPage::LanMenu); return EntryCommand::OpenLan; }
            open(EntryPage::Main);
            return EntryCommand::Back;
        }
        if (page_ == EntryPage::LanMenu) {
            // 创建/加入房间后由应用层进入战斗或切换到房间列表;菜单本身停留在
            // 当前页,便于创建失败时直接重试。
            if (selection_ == 0) { return EntryCommand::LanHostRoom; }
            if (selection_ == 1) { open(EntryPage::LanClient); return EntryCommand::LanClientFind; }
            open(EntryPage::Main);
            return EntryCommand::Back;
        }
        // 客机页:房间行 -> 加入;最后一行 -> 返回。
        if (selection_ < lanRoomCount_) { return EntryCommand::LanStart; }
        open(EntryPage::LanMenu);
        return EntryCommand::Back;
    }

    bool back() {
        if (page_ == EntryPage::Main) { return false; }
        // 客机/主机页返回上一层局域网模式选择,其余直接回主菜单。
        if (page_ == EntryPage::LanClient) { open(EntryPage::LanMenu); return true; }
        open(EntryPage::Main);
        return true;
    }

    const char* pageName() const {
        switch (page_) {
            case EntryPage::Main: return "main";
            case EntryPage::Single: return "single";
            case EntryPage::Two: return "two";
            case EntryPage::LanMenu: return "lanmenu";
            case EntryPage::LanClient: return "lanclient";
        }
        return "main";
    }

private:
    EntryPage page_ = EntryPage::Main;
    int selection_ = 0;
    bool hasSave_ = false;
    int lanRoomCount_ = 0;
};

// Main.helpMc is a three-frame clip. Main.helpPrev/helpNext wrap around the
// clip's frame count; the closed state is page 0 unless the panel is open.
class HelpBrowser {
public:
    static constexpr int kPages = 3;

    bool open() const { return open_; }
    int page() const { return page_; }

    void reset() { open_ = false; page_ = 1; }
    void show() { open_ = true; page_ = 1; }
    void close() { open_ = false; }
    void next() { page_ = page_ >= kPages ? 1 : page_ + 1; }
    void prev() { page_ = page_ <= 1 ? kPages : page_ - 1; }
    void setPage(int page) {
        if (page >= 1 && page <= kPages) { page_ = page; }
    }

private:
    bool open_ = false;
    int page_ = 1;
};

} // namespace heroroad
