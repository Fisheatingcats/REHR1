#pragma once

#include "game/pets.hpp"

#include <array>

namespace heroroad {

// petrole*.dealPic animation data. Frames are the root-timeline picture
// numbers of monster/pet*_mc.swf exported by export_pet_battle.py; a track is
// the list of picture changes, and the picture persists until the next key.
// Wait/Walk tracks loop on their original modulo; attack/hurt/dead tracks do
// not loop, so the last key keeps showing.
struct PetFrameKey {
    int phase;
    int frame;
};
struct PetFrameTrack {
    const PetFrameKey* keys = nullptr;
    int count = 0;
    int cycle = 0;
};

// allrole.setHitObj captured at an attack keyframe. left/right/top/bottom are
// the facing-1 box relative to the pet's feet; the renderer mirrors it for
// facing -1 like the original's two setHitObj branches.
struct PetHitSpec {
    int phase = 0;
    int timer = 0;
    int left = 0, right = 0, top = 0, bottom = 0;
    int multipleTenths = 10;
    int knockX = 0, knockY = 0;
    bool magic = false;
};
// lineskill.addSkill at an attack keyframe. 1 = p1mc, 2 = p2mc, 3 = p3mc,
// 4 = p4mc.
struct PetProjectileSpec {
    int phase = 0;
    int skill = 0;
    int dx = 0, dy = 0;
};

struct PetBattleForm {
    PetFrameTrack wait, walk, jump, attack1, attack2, hurt, dead;
    int attack1Lock = 0, attack2Lock = 0;
    int attack2Cost = 0;
    // mainrole-style pets pay attack2 at setCtrl time; family 3 checks the MP
    // when the action starts but deducts it at the heal frame.
    bool costAtStart = true;
    // petrole3_x.findHelpTar/changState at the heal picture.
    int healPhase = 0;
    // petrole.dead calls delThis at this picture phase.
    int deadRemovePhase = 10;
    const PetHitSpec* hits = nullptr;
    int hitCount = 0;
    const PetProjectileSpec* projectiles = nullptr;
    int projectileCount = 0;
    // petrole2_2's attack2 moves 15 px per tick and re-arms its hit box every
    // fight frame between these phases instead of at a single keyframe.
    int dashFrom = 0, dashTo = 0, dashSpeed = 0;
};

namespace pet_battle_data {

// 10101 紫月幼兽
inline constexpr PetFrameKey k10101_wait[] = {{0,1},{4,2},{8,3},{12,4},{16,5},{20,6}};
inline constexpr PetFrameKey k10101_walk[] = {{0,7},{2,8},{4,9},{6,10},{8,11}};
inline constexpr PetFrameKey k10101_jump[] = {{0,23}};
inline constexpr PetFrameKey k10101_attack1[] = {{0,19},{2,20},{4,21},{6,22}};
inline constexpr PetFrameKey k10101_attack2[] = {{0,24},{2,25},{4,26},{6,27},{8,28},{10,29},{12,30},{14,31},{16,32},{18,33},{20,34}};
inline constexpr PetFrameKey k10101_hurt[] = {{0,12},{4,13}};
inline constexpr PetFrameKey k10101_dead[] = {{0,14},{2,15},{4,16},{6,17},{8,18}};
inline constexpr PetHitSpec k10101_hits[] = {{6,10,0,250,-50,0,25,10,-20,true}};
inline constexpr PetProjectileSpec k10101_projectiles[] = {{6,1,0,-20}};

// 10102 紫月兽: wait falls through to walk in the original switch.
inline constexpr PetFrameKey k10102_walk[] = {{0,1},{4,2},{8,3},{12,4},{16,5},{20,5}};
inline constexpr PetFrameKey k10102_jump[] = {{0,17}};
inline constexpr PetFrameKey k10102_attack1[] = {{0,16},{5,17}};
inline constexpr PetFrameKey k10102_attack2[] = {{0,16},{2,17},{4,18},{6,19},{8,20},{10,21},{12,22},{14,23},{16,24},{18,25}};
inline constexpr PetFrameKey k10102_hurt[] = {{0,7},{4,8}};
inline constexpr PetFrameKey k10102_dead[] = {{0,9},{2,10},{4,11},{6,12},{8,13},{10,14},{12,15}};
inline constexpr PetHitSpec k10102_hits[] = {{10,10,0,250,-100,-20,25,10,-20,true}};
inline constexpr PetProjectileSpec k10102_projectiles[] = {{5,1,0,-20}};

// 10103 紫月神兽: three p3mc columns at phases 29/33/37.
inline constexpr PetFrameKey k10103_walk[] = {{0,1},{4,2},{8,3},{12,4},{16,5},{20,6}};
inline constexpr PetFrameKey k10103_jump[] = {{0,1}};
inline constexpr PetFrameKey k10103_attack1[] = {{0,18},{2,19},{4,20},{6,21},{8,22}};
inline constexpr PetFrameKey k10103_attack2[] = {{0,16},{2,17},{4,18},{6,19},{8,20},{10,21},{12,22},{14,23},{16,24},{18,25},{20,26},{22,27},{24,28},{26,29},{28,30}};
inline constexpr PetFrameKey k10103_hurt[] = {{0,7},{4,8}};
inline constexpr PetFrameKey k10103_dead[] = {{0,9},{2,10},{4,11},{6,12},{8,13},{10,14},{12,15}};
inline constexpr PetProjectileSpec k10103_projectiles[] = {{6,2,0,-30},{29,3,0,0},{33,3,-100,0},{37,3,100,0}};

// 10201 石子怪
inline constexpr PetFrameKey k10201_wait[] = {{0,6},{4,7},{8,8},{12,9},{16,10},{20,11}};
inline constexpr PetFrameKey k10201_walk[] = {{0,1},{2,2},{4,3},{6,4},{8,5}};
inline constexpr PetFrameKey k10201_jump[] = {{0,5}};
inline constexpr PetFrameKey k10201_attack1[] = {{0,19},{4,20},{6,21},{8,22}};
inline constexpr PetFrameKey k10201_attack2[] = {{0,23},{2,24},{4,25},{6,26},{8,27},{10,28},{12,29},{14,30},{16,31},{18,32},{20,33}};
inline constexpr PetFrameKey k10201_hurt[] = {{0,13},{4,12}};
inline constexpr PetFrameKey k10201_dead[] = {{0,14},{2,15},{4,16},{6,17},{8,18}};
inline constexpr PetHitSpec k10201_hits[] = {{4,4,0,120,-60,0,10,3,-10,false},{8,10,0,120,-60,0,25,10,-20,false}};

// 10202 石像怪: attack2 dashes from phase 6 through 20.
inline constexpr PetFrameKey k10202_wait[] = {{0,7},{4,8},{8,9},{12,10}};
inline constexpr PetFrameKey k10202_walk[] = {{0,1},{4,2},{8,3},{12,4},{16,5},{20,6}};
inline constexpr PetFrameKey k10202_jump[] = {{0,5}};
inline constexpr PetFrameKey k10202_attack1[] = {{0,19},{2,20},{4,21},{6,22},{8,23},{10,24}};
inline constexpr PetFrameKey k10202_attack2[] = {{0,25},{2,26},{4,27},{6,28},{8,29},{21,30},{23,31},{25,32},{27,33},{29,34}};
inline constexpr PetFrameKey k10202_hurt[] = {{0,12},{4,11}};
inline constexpr PetFrameKey k10202_dead[] = {{0,13},{2,14},{4,15},{6,16},{8,17},{10,18}};
inline constexpr PetHitSpec k10202_hits[] = {{4,2,-30,30,-70,10,10,10,-20,false},{21,5,120,160,-80,-10,10,10,-10,false}};

// 10203 石像恶魔
inline constexpr PetFrameKey k10203_wait[] = {{0,1},{4,2},{8,3},{12,4}};
inline constexpr PetFrameKey k10203_walk[] = {{0,5},{2,6},{4,7},{6,8}};
inline constexpr PetFrameKey k10203_jump[] = {{0,9}};
inline constexpr PetFrameKey k10203_attack1[] = {{0,9},{5,10},{7,11},{9,12},{11,13},{13,14}};
inline constexpr PetFrameKey k10203_attack2[] = {{0,15},{3,16},{6,17},{9,18},{12,19},{15,20},{18,21},{21,22},{24,23},{27,24}};
inline constexpr PetFrameKey k10203_hurt[] = {{0,27},{4,26}};
inline constexpr PetFrameKey k10203_dead[] = {{0,28},{2,29},{4,30},{6,31},{8,32},{10,33}};
inline constexpr PetHitSpec k10203_hits[] = {{5,6,0,150,-80,10,10,3,-10,false},{18,10,-180,180,-150,30,25,10,-20,false}};

// 10301 沃特种子
inline constexpr PetFrameKey k10301_wait[] = {{0,5},{4,6},{8,7},{12,8}};
inline constexpr PetFrameKey k10301_walk[] = {{0,1},{2,2},{4,3},{6,4}};
inline constexpr PetFrameKey k10301_jump[] = {{0,3}};
inline constexpr PetFrameKey k10301_attack1[] = {{0,17},{2,18},{4,19},{6,20}};
inline constexpr PetFrameKey k10301_attack2[] = {{0,21},{2,22},{4,23},{6,24},{8,25},{10,26},{12,27},{14,28},{16,29},{18,30},{20,31}};
inline constexpr PetFrameKey k10301_hurt[] = {{0,10},{4,9}};
inline constexpr PetFrameKey k10301_dead[] = {{0,11},{2,12},{4,13},{6,14},{8,15}};
inline constexpr PetProjectileSpec k10301_projectiles[] = {{6,4,0,-20}};

// 10302 沃特宝
inline constexpr PetFrameKey k10302_wait[] = {{0,5},{4,6},{8,7},{12,8}};
inline constexpr PetFrameKey k10302_walk[] = {{0,1},{2,2},{4,3},{6,4}};
inline constexpr PetFrameKey k10302_jump[] = {{0,3}};
inline constexpr PetFrameKey k10302_attack1[] = {{0,17},{2,18},{4,19},{6,20}};
inline constexpr PetFrameKey k10302_attack2[] = {{0,21},{2,22},{4,23},{6,24},{8,25},{10,26},{12,27},{14,28},{16,29},{18,30},{20,31}};
inline constexpr PetFrameKey k10302_hurt[] = {{0,10},{4,9}};
inline constexpr PetFrameKey k10302_dead[] = {{0,11},{2,12},{4,13},{6,14},{8,15},{10,16}};
inline constexpr PetProjectileSpec k10302_projectiles[] = {{6,4,0,-20},{10,4,0,-20}};

// 10303 沃特花仙
inline constexpr PetFrameKey k10303_wait[] = {{0,5},{4,6},{8,7},{12,8}};
inline constexpr PetFrameKey k10303_walk[] = {{0,1},{2,2},{4,3},{6,4}};
inline constexpr PetFrameKey k10303_jump[] = {{0,3}};
inline constexpr PetFrameKey k10303_attack1[] = {{0,17},{2,18},{4,19},{6,20},{8,21},{10,22},{12,23},{14,24},{16,25},{18,26}};
inline constexpr PetFrameKey k10303_attack2[] = {{0,27},{2,28},{4,29},{6,30},{8,31},{10,32},{12,33},{14,34},{16,35},{18,36},{20,37},{22,38},{24,39},{26,40},{28,41},{30,42},{32,43}};
inline constexpr PetFrameKey k10303_hurt[] = {{0,10},{4,9}};
inline constexpr PetFrameKey k10303_dead[] = {{0,11},{2,12},{4,13},{6,14},{8,15},{10,16}};
inline constexpr PetProjectileSpec k10303_projectiles[] = {{4,4,0,-20},{10,4,0,-20},{16,4,0,-20}};

} // namespace pet_battle_data

inline const PetBattleForm& petBattleForm(int id) {
    using namespace pet_battle_data;
    static const std::array<PetBattleForm, 9> forms{{
        { {k10101_wait,6,24}, {k10101_walk,5,10}, {k10101_jump,1,0},
          {k10101_attack1,4,0}, {k10101_attack2,11,0}, {k10101_hurt,2,0}, {k10101_dead,5,0},
          20, 30, 10, true, 0, 10, k10101_hits, 1, k10101_projectiles, 1, 0,0,0 },
        { {k10102_walk,6,24}, {k10102_walk,6,24}, {k10102_jump,1,0},
          {k10102_attack1,2,0}, {k10102_attack2,10,0}, {k10102_hurt,2,0}, {k10102_dead,7,0},
          15, 30, 10, true, 0, 14, k10102_hits, 1, k10102_projectiles, 1, 0,0,0 },
        { {k10103_walk,6,24}, {k10103_walk,6,24}, {k10103_jump,1,0},
          {k10103_attack1,5,0}, {k10103_attack2,15,0}, {k10103_hurt,2,0}, {k10103_dead,7,0},
          40, 50, 50, true, 0, 14, nullptr, 0, k10103_projectiles, 4, 0,0,0 },
        { {k10201_wait,6,24}, {k10201_walk,5,10}, {k10201_jump,1,0},
          {k10201_attack1,4,0}, {k10201_attack2,11,0}, {k10201_hurt,2,0}, {k10201_dead,5,0},
          15, 30, 10, true, 0, 10, k10201_hits, 2, nullptr, 0, 0,0,0 },
        { {k10202_wait,4,16}, {k10202_walk,6,24}, {k10202_jump,1,0},
          {k10202_attack1,6,0}, {k10202_attack2,10,0}, {k10202_hurt,2,0}, {k10202_dead,6,0},
          15, 30, 20, true, 0, 14, k10202_hits, 3, nullptr, 0, 6,20,15 },
        { {k10203_wait,4,16}, {k10203_walk,4,8}, {k10203_jump,1,0},
          {k10203_attack1,6,0}, {k10203_attack2,10,0}, {k10203_hurt,2,0}, {k10203_dead,6,0},
          15, 30, 30, true, 0, 12, k10203_hits, 2, nullptr, 0, 0,0,0 },
        { {k10301_wait,4,16}, {k10301_walk,4,8}, {k10301_jump,1,0},
          {k10301_attack1,4,0}, {k10301_attack2,11,0}, {k10301_hurt,2,0}, {k10301_dead,5,0},
          20, 40, 20, false, 30, 10, nullptr, 0, k10301_projectiles, 1, 0,0,0 },
        { {k10302_wait,4,16}, {k10302_walk,4,8}, {k10302_jump,1,0},
          {k10302_attack1,4,0}, {k10302_attack2,11,0}, {k10302_hurt,2,0}, {k10302_dead,6,0},
          20, 40, 30, false, 30, 12, nullptr, 0, k10302_projectiles, 2, 0,0,0 },
        { {k10303_wait,4,16}, {k10303_walk,4,8}, {k10303_jump,1,0},
          {k10303_attack1,10,0}, {k10303_attack2,17,0}, {k10303_hurt,2,0}, {k10303_dead,6,0},
          30, 40, 40, false, 30, 12, nullptr, 0, k10303_projectiles, 3, 0,0,0 },
    }};
    const auto& list = petForms();
    for (std::size_t i = 0; i < list.size(); ++i) {
        if (list[i].id == id) { return forms[i]; }
    }
    return forms[0];
}

// petrole1_1/1_2/1_3/2_1/2_3 DealPic attack2 pictures that call
// addSound("otherskill1"); petrole2_2 dashes silently and family 3 plays
// "lvup" with its heal instead.
inline bool petAttack2SpecialSound(int id, int phase) {
    switch (id) {
        case 10101: return phase == 6;
        case 10102: return phase == 10;
        case 10103: return phase == 29 || phase == 33 || phase == 37;
        case 10201: return phase == 8;
        case 10203: return phase == 18;
        default: return false;
    }
}

// petrole.dealPic picture selection: modulo for looping tracks, then the most
// recent key at or before the phase.
inline int petFrameAt(const PetFrameTrack& track, int phase) {
    if (!track.keys || track.count <= 0) { return 0; }
    int value = phase;
    if (track.cycle > 0) { value %= track.cycle; }
    int frame = track.keys[0].frame;
    for (int i = 0; i < track.count; ++i) {
        if (track.keys[i].phase > value) { break; }
        frame = track.keys[i].frame;
    }
    return frame;
}

} // namespace heroroad
