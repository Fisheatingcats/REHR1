#pragma once

namespace heroroad {
// creatRoleMc defaults and the four appearance/sex/career choices.
class RoleSelection {
public:
    bool female() const { return female_; }
    int appearance() const { return appearance_; }
    bool mage() const { return mage_; }
    void setFemale(bool value) { female_ = value; }
    void setAppearance(int value) { if (value >= 1 && value <= 4) { appearance_ = value; } }
    void setMage(bool value) { mage_ = value; }
private:
    bool female_ = false, mage_ = false;
    int appearance_ = 1;
};
}
