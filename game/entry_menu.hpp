#pragma once

#include <string>

namespace heroroad {

// LanMenu/LanClient are the port's additions for the LAN (M3) submenu: the
// original Flash build had no networking. LanMenu is the mode picker
// (create / join / back), LanClient lists discovered rooms plus a rescan row.
// NetMenu/NetClient 是互联网(M4)分支:创建房间显示房间码、加入房间需要输入房间码。
// LanRoom 是"开局房间等待页":主机创建房间后停在这里显示房间码/等待客机,
// 客机加入(或互联网打洞完成)后才离开菜单进入关卡。整页只有一行"取消"。
enum class EntryPage { Main, Single, Two, LanMenu, LanClient, NetMenu, NetClient, LanRoom };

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
    LanStart,
    // 互联网联机(M4):OpenNet 打开互联网模式页;NetHostRoom 向信令服务器登记房间;
    // NetJoinRoom 输入房间码并解析;NetConnect 用已解析/已输入的房间码加入。
    OpenNet,
    NetHostRoom,
    NetJoinRoom,
    NetConnect
};

// Pure menu state; SDL input and rendering stay in platform/sdl_main.cpp.
class EntryMenu {
public:
    static constexpr int kMainItems = 5;
    static constexpr int kSingleItems = 2;
    static constexpr int kSingleItemsWithSave = 3;
    // 双人页:本地双人 / 局域网 / 互联网 / 返回。
    static constexpr int kTwoItems = 4;
    // 局域网模式选择页:创建房间 / 加入房间 / 返回。
    static constexpr int kLanMenuItems = 3;
    static constexpr int kLanMaxRooms = 8;
    // 互联网模式页:创建房间 / 输入房间码加入 / 返回。
    static constexpr int kNetMenuItems = 3;
    // 房间等待页:只有一行"取消",所以 itemCount 恒为 1。
    static constexpr int kLanRoomItems = 1;

    EntryPage page() const { return page_; }
    int selection() const { return selection_; }
    int itemCount() const {
        if (page_ == EntryPage::Main) { return kMainItems; }
        if (page_ == EntryPage::Single) { return hasSave_ ? kSingleItemsWithSave : kSingleItems; }
        if (page_ == EntryPage::Two) { return kTwoItems; }
        if (page_ == EntryPage::LanMenu) { return kLanMenuItems; }
        if (page_ == EntryPage::NetMenu) { return kNetMenuItems; }
        if (page_ == EntryPage::NetClient) { return 2; } // 房间码输入 + 返回
        if (page_ == EntryPage::LanRoom) { return kLanRoomItems; } // 仅"取消"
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
            if (selection_ == 2) { open(EntryPage::NetMenu); return EntryCommand::OpenNet; }
            open(EntryPage::Main);
            return EntryCommand::Back;
        }
        if (page_ == EntryPage::LanMenu) {
            // 创建/加入房间后由应用层进入战斗或切换到房间列表;菜单本身停留在
            // 当前页,便于创建失败时直接重试。
            if (selection_ == 0) { return EntryCommand::LanHostRoom; }
            if (selection_ == 1) { open(EntryPage::LanClient); return EntryCommand::LanClientFind; }
            open(EntryPage::Two);
            return EntryCommand::Back;
        }
        if (page_ == EntryPage::NetMenu) {
            if (selection_ == 0) { return EntryCommand::NetHostRoom; }
            if (selection_ == 1) { open(EntryPage::NetClient); return EntryCommand::NetJoinRoom; }
            open(EntryPage::Two);
            return EntryCommand::Back;
        }
        if (page_ == EntryPage::NetClient) {
            // 第 0 行:输入房间码并连接;第 1 行:返回。
            if (selection_ == 0) { return EntryCommand::NetConnect; }
            open(EntryPage::NetMenu);
            return EntryCommand::Back;
        }
        if (page_ == EntryPage::LanRoom) {
            // 房间等待页只有"取消"一行,整行都是取消。
            open(roomInternet_ ? EntryPage::NetMenu : EntryPage::LanMenu);
            return EntryCommand::Back;
        }
        // 客机页:房间行 -> 加入;最后一行 -> 返回。
        if (selection_ < lanRoomCount_) { return EntryCommand::LanStart; }
        open(EntryPage::LanMenu);
        return EntryCommand::Back;
    }

    bool back() {
        if (page_ == EntryPage::Main) { return false; }
        // 客机/主机页返回上一层模式选择,其余直接回主菜单。
        if (page_ == EntryPage::LanClient) { open(EntryPage::LanMenu); return true; }
        if (page_ == EntryPage::NetClient) { open(EntryPage::NetMenu); return true; }
        // 房间等待页取消后回到各自的模式选择页(局域/互联网)。
        if (page_ == EntryPage::LanRoom) {
            open(roomInternet_ ? EntryPage::NetMenu : EntryPage::LanMenu);
            return true;
        }
        if (page_ == EntryPage::LanMenu || page_ == EntryPage::NetMenu) { open(EntryPage::Two); return true; }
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
            case EntryPage::NetMenu: return "netmenu";
            case EntryPage::NetClient: return "netclient";
            case EntryPage::LanRoom: return "lanroom";
        }
        return "main";
    }

    // 互联网房间码(由应用层填入,菜单只负责显示与行选择)。
    void setRoomCode(const std::string& code) { roomCode_ = code; }
    const std::string& roomCode() const { return roomCode_; }
    // 房间等待页的取消目标:互联网房间回 NetMenu,局域网房间回 LanMenu。
    void setRoomInternet(bool internet) { roomInternet_ = internet; }
    bool roomInternet() const { return roomInternet_; }

private:
    EntryPage page_ = EntryPage::Main;
    int selection_ = 0;
    bool hasSave_ = false;
    int lanRoomCount_ = 0;
    bool roomInternet_ = false;
    std::string roomCode_;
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
