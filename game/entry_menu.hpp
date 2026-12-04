#pragma once

namespace heroroad {

// The three timeline menus of the original Main movie clip. Main.as shows
// menu1 first; menu1 selects the single- or two-player submenu. Main
// .showOnePlayMenu/showTwoPlayMenu show menu3 (New Game / Continue / Back)
// when checkDate finds a save, and menu2 (New Game / Back) otherwise.
enum class EntryPage { Main, Single, Two };

enum class EntryCommand {
    None,
    OpenSingle,
    OpenTwo,
    NewGame,
    Continue,
    Settings,
    Help,
    Maker,
    Back
};

// Pure menu state; SDL input and rendering stay in platform/sdl_main.cpp.
// Unavailable originals (key settings, help, maker, two-player) are still
// selectable and reported instead of being silently skipped.
class EntryMenu {
public:
    static constexpr int kMainItems = 5;
    static constexpr int kSingleItems = 2;
    static constexpr int kSingleItemsWithSave = 3;
    static constexpr int kTwoItems = 3;

    EntryPage page() const { return page_; }
    int selection() const { return selection_; }
    int itemCount() const {
        if (page_ == EntryPage::Main) { return kMainItems; }
        if (page_ == EntryPage::Single) { return hasSave_ ? kSingleItemsWithSave : kSingleItems; }
        return kTwoItems;
    }

    // Main.checkDate(1): menu3 with Continue is only shown when a save exists.
    bool hasSave() const { return hasSave_; }
    void setHasSave(bool value) {
        hasSave_ = value;
        if (selection_ >= itemCount()) { selection_ = itemCount() - 1; }
    }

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
        if (selection_ == 0) { return EntryCommand::NewGame; }
        if (selection_ == 1) { return EntryCommand::Continue; }
        open(EntryPage::Main);
        return EntryCommand::Back;
    }

    bool back() {
        if (page_ == EntryPage::Main) { return false; }
        open(EntryPage::Main);
        return true;
    }

    const char* pageName() const { return page_ == EntryPage::Main ? "main" : page_ == EntryPage::Single ? "single" : "two"; }

private:
    EntryPage page_ = EntryPage::Main;
    int selection_ = 0;
    bool hasSave_ = false;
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
