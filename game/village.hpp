#pragma once

namespace heroroad {
enum class VillageView { World, Pet, Equipment, Map };

// Coordinates and activation boundaries from fightMain.dealHitNpc/dealOutDoor.
class Village {
public:
    VillageView view() const { return view_; }
    int equipmentTab() const { return equipmentTab_; }
    bool equipmentHelp() const { return equipmentHelp_; }
    void selectEquipmentTab(int tab) { if (view_ == VillageView::Equipment && tab >= 0 && tab < 3) { equipmentTab_ = tab; } }
    void showEquipmentHelp(bool show) { if (view_ == VillageView::Equipment) { equipmentHelp_ = show; } }
    void releaseUp() { upWasDown_ = false; }
    void close() { view_ = VillageView::World; }
    void interact(int x, int y, bool up) {
        const bool pressed = up && !upWasDown_;
        upWasDown_ = up;
        if (!pressed || view_ != VillageView::World) { return; }
        if (x >= 1200 && x <= 1240 && y >= 600 && y <= 640) { view_ = VillageView::Map; }
        else if (x >= 360 && x <= 440 && y >= 560 && y <= 640) { view_ = VillageView::Pet; }
        else if (x >= 710 && x <= 790 && y >= 560 && y <= 640) { view_ = VillageView::Equipment; equipmentTab_ = 0; equipmentHelp_ = false; }
    }
private:
    VillageView view_ = VillageView::World;
    bool upWasDown_ = false;
    int equipmentTab_ = 0;
    bool equipmentHelp_ = false;
};
}
