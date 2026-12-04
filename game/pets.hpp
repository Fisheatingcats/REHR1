#pragma once

#include <array>
#include <string>
#include <vector>

namespace heroroad {

// Original pet record. The Flash object is {id, lev, exp, pk}; pk is the
// family key ("1".."3") and is derived from the id here because it never
// differs from the first digit of the form id.
struct Pet {
    int id = 0;
    int level = 1;
    int exp = 0;
};

// Strength values come from knapsack/SprtieXml.as, which is what
// PatKnapsack.setSpriteInfo shows. Battle stats come from each petrole
// subclass; petrole2_1 is the one form whose HP growth differs from the XML.
struct PetForm {
    int id = 0;
    int family = 0;
    const char* name = "";
    const char* info = "";
    int hp = 0, stepHp = 0, mp = 0, stepMp = 0;
    int pAtt = 0, stepPAtt = 0, pDef = 0, stepPDef = 0;
    int mAtt = 0, stepMAtt = 0, mDef = 0, stepMDef = 0;
    // petrole.specialLevel/nextId; 0/-1 for the final forms.
    int specialLevel = 0;
    int nextId = -1;
};

inline const std::array<PetForm, 9>& petForms() {
    static const std::array<PetForm, 9> forms{{
        {10101, 1, "紫月幼兽", "可爱的谜样生物，碧蓝色肤色让人联想到它也许生活在大海里。总是微笑着，海棉似的柔软让它不好跳，所以它随身携带跳高器，让它可以随意的蹦蹦跳跳。",
         100, 50, 50, 25, 0, 0, 0, 3, 10, 8, 0, 3, 10, 10102},
        {10102, 1, "紫月兽", "玄月身型，头上圆角慢慢变尖，身体渐渐变得纤细，眼慢慢变大，眼神变的锐利。胸前挂的十字背带镶着一块红宝石。也许宝石里有着神秘力量。",
         100, 50, 50, 25, 0, 0, 0, 3, 10, 8, 0, 3, 20, 10103},
        {10103, 1, "紫月神兽", "头上的双角像是头盔一般，蛇的身型，在背上长出了一对粗壮的触手。不再柔软可爱，像传说中美杜莎那样狰狞。它也许是一种传说中的神秘生物吧。",
         100, 50, 50, 25, 0, 0, 0, 3, 10, 8, 0, 3, 0, -1},
        {10201, 2, "石子怪", "脾气暴躁，总是本着脸的小石块。头上长顶着角。不听话小不点，上上下下的跳窜。",
         150, 75, 30, 15, 10, 7, 0, 4, 0, 0, 0, 4, 10, 10202},
        {10202, 2, "石像怪", "力气和个头都比前一段高。哎~总是喜欢找别的精灵打架，乖宝宝不要这么做哦。",
         150, 75, 30, 15, 10, 7, 0, 4, 0, 0, 0, 4, 20, 10203},
        {10203, 2, "石像恶魔", "它终于长大了，成为了一个职业的打架人士——拳击手。他终于可以把爱好变成了职业。暴躁的，不安的。跳动躁动……总之好孩子不要跟风学习他哦。",
         150, 75, 30, 15, 10, 7, 0, 4, 0, 0, 0, 4, 0, -1},
        {10301, 3, "沃特种子", "液态小布点，头上的小喷头，天真的眼睛眨巴看着这个美丽的世界。总是对身边的事物产生浓厚兴趣，像新出生的婴儿一样，见到什么都想碰一下。",
         100, 50, 50, 35, 0, 0, 0, 3, 10, 6, 0, 3, 10, 10302},
        {10302, 3, "沃特宝", "抛弃了蹦蹦跳跳性格开始装大人，会学着大人的口气去教育那些小精灵。头上小花苞逐渐要开花喽。也许它以后会是个漂亮的好老师吧。",
         100, 50, 50, 35, 0, 0, 0, 3, 10, 6, 0, 3, 20, 10303},
        {10303, 3, "沃特花仙", "完全形态的精灵。头上的花朵已经完全盛开，穿着叶子的外衣，眼睛淡定的看着世界。",
         100, 50, 50, 35, 0, 0, 0, 3, 10, 6, 0, 3, 0, -1},
    }};
    return forms;
}

inline const PetForm* findPetForm(int id) {
    for (const PetForm& form : petForms()) {
        if (form.id == id) { return &form; }
    }
    return nullptr;
}

// petrole's pk is the hundreds digit of the form id (10101 -> 1, 10201 -> 2).
inline int petFamily(int id) { return (id / 100) % 10; }

// knapsack/SprtieXml.as XmlResolver.getSprite(id, lev).
struct PetSheetStats {
    int hp = 0, mp = 0, pAtt = 0, pDef = 0, mAtt = 0, mDef = 0;
};
inline PetSheetStats petSheetStats(int id, int level) {
    const PetForm* form = findPetForm(id);
    if (!form) { return {}; }
    return {form->hp + form->stepHp * level, form->mp + form->stepMp * level,
            form->pAtt + form->stepPAtt * level, form->pDef + form->stepPDef * level,
            form->mAtt + form->stepMAtt * level, form->mDef + form->stepMDef * level};
}

// petrole* initMyPro; the panel shows the XML values, battle uses these.
inline PetSheetStats petBattleStats(int id, int level) {
    const PetForm* form = findPetForm(id);
    if (!form) { return {}; }
    if (form->family == 2 && id == 10201) {
        return {150 + level * 70, 30 + level * 15, 10 + level * 7, level * 4, 0, level * 4};
    }
    return {form->hp + form->stepHp * level, form->mp + form->stepMp * level,
            form->pAtt + form->stepPAtt * level, form->pDef + form->stepPDef * level,
            form->mAtt + form->stepMAtt * level, form->mDef + form->stepMDef * level};
}

// petrole.levelArr, index 0 is level 1 -> level 2.
inline int petExpToNextLevel(int level) {
    static constexpr std::array<int, 29> thresholds{{
        100, 200, 300, 400, 500, 600, 700, 800, 1000, 1200, 1400, 1600, 1800,
        2000, 2200, 2400, 2600, 2800, 3000, 5000, 7000, 9000, 10000, 15000,
        20000, 25000, 30000, 40000, 50000}};
    if (level < 1 || level >= 30) { return 0; }
    return thresholds[std::size_t(level - 1)];
}

inline constexpr int kPetMaxLevel = 30;
// PatKnapsack.pushPad stops when the array is longer than 15, so 16 entries.
inline constexpr int kPetBagCapacity = 16;

// petrole.getExp/levelUp: add exp, level up while the threshold is crossed,
// and turn into specialLevel's nextId through petEvolve. Returns true when the
// form changed so the caller can refresh battle/panel visuals.
inline bool petGainExperience(Pet& pet, int amount) {
    if (pet.level >= kPetMaxLevel) { return false; }
    const PetForm* form = findPetForm(pet.id);
    if (!form) { return false; }
    pet.exp += amount;
    bool evolved = false;
    while (pet.level < kPetMaxLevel) {
        const int need = petExpToNextLevel(pet.level);
        if (need <= 0 || pet.exp < need) { break; }
        pet.exp -= need;
        ++pet.level;
        if (form->specialLevel > 0 && pet.level == form->specialLevel && form->nextId > 0) {
            pet.id = form->nextId;
            evolved = true;
            // petrole.levelUp calls petEvolve and delThis; the replacement
            // pet keeps the same thisPro object, so exp carries over.
        }
        form = findPetForm(pet.id);
        if (!form) { break; }
    }
    return evolved;
}

} // namespace heroroad
