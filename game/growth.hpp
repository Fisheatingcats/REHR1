#pragma once
#include <array>
#include <algorithm>

namespace heroroad {
// mainrole.as levelArr/getExp; mainrole1.as/mainrole2.as initial HP and MP with
// the starter dress and weapon (warrior 401/101, mage 801/501). e401 and e801
// both contribute hp 100; neither starter weapon contributes mp.
class HeroGrowth {
public:
    explicit HeroGrowth(bool mage = false) : mage_(mage) {}
    int level() const { return level_; }
    int experience() const { return experience_; }
    // mrEquipDealer.dealPro: the base profession values plus every equipped
    // hp/mp bonus. The starter dress contributes 100 hp through this path.
    int maxHp() const { return (mage_ ? 100 : 150) + level_ * (mage_ ? 30 : 35) + equipmentHp_; }
    int maxMp() const { return (mage_ ? 30 : 20) + level_ * (mage_ ? 7 : 5) + equipmentMp_; }
    void setEquipmentBonus(int hp, int mp) {
        equipmentHp_ = std::max(0, hp);
        equipmentMp_ = std::max(0, mp);
    }
    int equipmentHp() const { return equipmentHp_; }
    int equipmentMp() const { return equipmentMp_; }
    bool mage() const { return mage_; }
    int experienceNeeded() const { return level_ < 40 ? thresholds_[level_ - 1] : 0; }
    // Restored by the local save file; level is clamped to the 1..40 table.
    void setProgress(int level, int experience) {
        level_ = std::clamp(level, 1, 40);
        experience_ = std::max(0, experience);
    }
    bool addExperience(int amount) {
        if (amount <= 0 || level_ >= 40) { return false; }
        experience_ += amount;
        bool leveled = false;
        while (level_ < 40 && experience_ >= thresholds_[level_ - 1]) {
            experience_ -= thresholds_[level_ - 1];
            ++level_; leveled = true;
        }
        return leveled;
    }
private:
    inline static constexpr std::array<int, 39> thresholds_{{50,100,200,350,500,750,1000,1300,1800,2500,3500,5000,7000,9000,11000,13000,15000,17000,19000,21000,23000,25000,27000,29000,31000,33000,35000,37000,39000,41000,43000,45000,47000,49000,51000,53000,55000,57000,59000}};
    bool mage_ = false;
    int level_ = 1, experience_ = 0;
    int equipmentHp_ = 0, equipmentMp_ = 0;
};
}
