#include "engine/fixed_clock.hpp"
#include "engine/pause_state.hpp"
#include "game/battle.hpp"
#include "game/source_scene.hpp"
#include "game/tip_frames.hpp"
#include "game/map_progress.hpp"
#include "game/level_data.hpp"
#include "game/village.hpp"
#include "game/progress.hpp"
#include "game/role_selection.hpp"
#include "game/entry_menu.hpp"
#include "game/net_lan.hpp"
#include "game/net_relay.hpp"
#include "game/net_rooms.hpp"
#include "game/net_session.hpp"
#include "platform/net_udp.hpp"
#include "game/input_mapping.hpp"
#include "game/settings.hpp"
#include "game/save_repository.hpp"
#include "platform/host.hpp"
#include "platform/audio.hpp"
#include "platform/font.hpp"
#include "platform/resource_pack.hpp"

#include <SDL.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace heroroad;

static_assert(padcode::kButtonA == SDL_CONTROLLER_BUTTON_A);
static_assert(padcode::kButtonB == SDL_CONTROLLER_BUTTON_B);
static_assert(padcode::kButtonX == SDL_CONTROLLER_BUTTON_X);
static_assert(padcode::kButtonY == SDL_CONTROLLER_BUTTON_Y);
static_assert(padcode::kButtonBack == SDL_CONTROLLER_BUTTON_BACK);
static_assert(padcode::kButtonStart == SDL_CONTROLLER_BUTTON_START);
static_assert(padcode::kButtonLeftStick == SDL_CONTROLLER_BUTTON_LEFTSTICK);
static_assert(padcode::kButtonRightStick == SDL_CONTROLLER_BUTTON_RIGHTSTICK);
static_assert(padcode::kButtonLeftShoulder == SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
static_assert(padcode::kButtonRightShoulder == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
static_assert(padcode::kButtonDpadUp == SDL_CONTROLLER_BUTTON_DPAD_UP);
static_assert(padcode::kButtonDpadDown == SDL_CONTROLLER_BUTTON_DPAD_DOWN);
static_assert(padcode::kButtonDpadLeft == SDL_CONTROLLER_BUTTON_DPAD_LEFT);
static_assert(padcode::kButtonDpadRight == SDL_CONTROLLER_BUTTON_DPAD_RIGHT);

// Explicit top-level scene instead of two mutually-exclusive booleans.
enum class AppScene { Entry, RoleSelect, Play };

// Main.makerMc/helpMc/setKeyBoard are shown above the title menu by their show buttons.
enum class EntryOverlay { None, Help, Maker, KeyMap, Settings };

// --smoke-flow drives the scripted regression through named stages instead of
// bare integers. The two "To..." stages are the village walks after closing a
// panel; kFlowCampaign and kFlowReturned cover the level and the return.
enum SmokeFlowStage : int {
    kFlowEntry = 0, kFlowRole = 1, kFlowPet = 2, kFlowToEquipment = 3,
    kFlowEquipment = 4, kFlowToMap = 5, kFlowMap = 6, kFlowLevel = 7,
    kFlowCampaign = 8, kFlowReturned = 9
};

namespace {
// Original, tiny debug alphabet; no extracted game art/fonts are linked.
const std::array<std::array<unsigned char, 7>, 37> glyphs = {{
    {{14,17,17,31,17,17,17}}, {{30,17,17,30,17,17,30}}, {{14,17,16,16,16,17,14}},
    {{30,17,17,17,17,17,30}}, {{31,16,16,30,16,16,31}}, {{31,16,16,30,16,16,16}},
    {{14,17,16,23,17,17,14}}, {{17,17,17,31,17,17,17}}, {{14,4,4,4,4,4,14}},
    {{7,2,2,2,18,18,12}}, {{17,18,20,24,20,18,17}}, {{16,16,16,16,16,16,31}},
    {{17,27,21,21,17,17,17}}, {{17,25,21,19,17,17,17}}, {{14,17,17,17,17,17,14}},
    {{30,17,17,30,16,16,16}}, {{14,17,17,17,21,18,13}}, {{30,17,17,30,20,18,17}},
    {{15,16,16,14,1,1,30}}, {{31,4,4,4,4,4,4}}, {{17,17,17,17,17,17,14}},
    {{17,17,17,17,17,10,4}}, {{17,17,17,21,21,21,10}}, {{17,17,10,4,10,17,17}},
    {{17,17,10,4,4,4,4}}, {{31,1,2,4,8,16,31}},
    {{14,17,19,21,25,17,14}}, {{4,12,4,4,4,4,14}}, {{14,17,1,2,4,8,31}},
    {{30,1,1,14,1,1,30}}, {{2,6,10,18,31,2,2}}, {{31,16,16,30,1,1,30}},
    {{14,16,16,30,17,17,14}}, {{31,1,2,4,8,8,8}}, {{14,17,17,14,17,17,14}},
    {{14,17,17,15,1,1,14}}, {{0,0,0,0,0,0,0}}
}};

void color(SDL_Renderer* renderer, SDL_Color c) {
    SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, c.a);
}

void fill(SDL_Renderer* renderer, Rect rect, SDL_Color c) {
    color(renderer, c);
    const SDL_Rect target{rect.x, rect.y, rect.w, rect.h};
    SDL_RenderFillRect(renderer, &target);
}

void text(SDL_Renderer* renderer, int x, int y, const char* value, int scale, SDL_Color c) {
    color(renderer, c);
    for (; *value; ++value, x += 6 * scale) {
        const char letter = *value >= 'a' && *value <= 'z' ? char(*value - 'a' + 'A') : *value;
        const int index = letter >= 'A' && letter <= 'Z' ? letter - 'A' :
                          letter >= '0' && letter <= '9' ? letter - '0' + 26 : 36;
        for (int row = 0; row < 7; ++row) {
            for (int col = 0; col < 5; ++col) {
                if (glyphs[index][row] & (1 << (4 - col))) {
                    const SDL_Rect pixel{x + col * scale, y + row * scale, scale, scale};
                    SDL_RenderFillRect(renderer, &pixel);
                }
            }
        }
    }
}

constexpr SDL_Color white{226,235,245,255}, muted{140,163,183,255}, blue{74,191,220,255}, gold{240,196,92,255};

// creatRoleMc stores only the first line of the letter (it is clipped at the
// source text field, ending in "故"). The final "事。" completes the obvious
// sentence; the paragraph is wrapped inside the wooden panel instead of being
// clipped to the field width.
constexpr const char* kLetterText = "每个人在孩提时代都会听到的\n同样故事。";
constexpr const std::array<SDL_Point, 4> kPreviewOrigins{{
    {104, 464}, {233, 372}, {248, 343}, {209, 356},
}};
constexpr std::array<const char*, 4> kPreviewFiles{{
    "preview-1-", "preview-2-", "preview-3-", "preview-4-",
}};

struct RolePreviewMotion {
    int shownGroup = -1;
    int pendingGroup = 0;
    float alpha = 0.0f;
    float slide = 0.0f;
    bool movingOut = false;
};

// The right-hand cards are baked without their contents (export_role_screen.py
// strips symbol 108/131/136 from the backdrop). These layers recreate the
// current sex, appearance and career at the original card origins.
struct RoleChoiceAssets {
    std::array<SDL_Texture*, 10> icons{};
    std::array<SDL_Texture*, 10> iconsFlipped{};
    std::array<SDL_Texture*, 8> bodies{};
    std::array<SDL_Texture*, 2> clothes{};
    bool ready = false;
};

void stepRolePreview(RolePreviewMotion& motion, int targetGroup) {
    if (motion.shownGroup < 0) {
        motion.shownGroup = targetGroup;
        motion.alpha = 0.0f;
        motion.slide = 0.0f;
        motion.movingOut = false;
        return;
    }
    if (!motion.movingOut && targetGroup != motion.shownGroup) {
        motion.movingOut = true;
        motion.pendingGroup = targetGroup;
    }
    if (motion.movingOut) {
        motion.alpha = std::max(0.0f, motion.alpha - 0.16f);
        motion.slide += 4.0f;
        if (motion.alpha <= 0.0f) {
            motion.shownGroup = motion.pendingGroup;
            motion.slide = 0.0f;
            motion.movingOut = false;
        }
    } else if (motion.alpha < 1.0f) {
        motion.alpha = std::min(1.0f, motion.alpha + 0.16f);
        motion.slide = std::min(32.0f, motion.slide + 3.0f);
    }
}

void drawRoleSelection(SDL_Renderer* renderer, SDL_Texture* screen,
                       const std::array<SDL_Texture*, 16>& previews, const RoleChoiceAssets& choice,
                       const RoleSelection& role, const RolePreviewMotion& motion, const Font& font,
                       const std::string& name, bool nameFocused, const char* noticeText, int noticeFrames,
                       bool gamepadMode, int roleCursor) {
    SDL_RenderCopy(renderer, screen, nullptr, nullptr);
    if (font.ready()) {
        font.draw(renderer, kLetterText, 89, 225, white, 15, 205);
    }
    if (choice.ready) {
        // Sex cards: the left card always previews the male look and the
        // right card the female look for the current appearance; the border
        // marks which one is selected. Body is symbol 131 and clothing 136.
        SDL_Texture* clothesTexture = choice.clothes[role.mage() ? 1 : 0];
        for (int i = 0; i < 2; ++i) {
            SDL_Texture* bodyTexture = choice.bodies[i * 4 + (role.appearance() - 1)];
            const int x = 663 + i * 140, y = 143;
            if (bodyTexture) { const SDL_Rect target{x, y, 95, 100}; SDL_RenderCopy(renderer, bodyTexture, nullptr, &target); }
            if (clothesTexture) { const SDL_Rect target{x, y, 95, 100}; SDL_RenderCopy(renderer, clothesTexture, nullptr, &target); }
        }
        // Appearance row (1-4 male, 5-8 female) and career row (9/10).
        for (int i = 0; i < 4; ++i) {
            SDL_Texture* icon = choice.icons[(role.female() ? 4 : 0) + i];
            if (icon) { const SDL_Rect target{640 + i * 75, 264, 60, 60}; SDL_RenderCopy(renderer, icon, nullptr, &target); }
        }
        const int careerIcons[2] = {8, 9};
        for (int i = 0; i < 2; ++i) {
            SDL_Texture* icon = choice.icons[careerIcons[i]];
            if (icon) { const SDL_Rect target{640 + i * 75, 342, 60, 60}; SDL_RenderCopy(renderer, icon, nullptr, &target); }
        }
    }
    const int group = (role.female() ? 2 : 0) + (role.mage() ? 1 : 0);
    SDL_Texture* preview = previews[group * 4 + (role.appearance() - 1)];
    if (preview && motion.alpha > 0.0f) {
        const SDL_Point& origin = kPreviewOrigins[group];
        int width = 0, height = 0;
        SDL_QueryTexture(preview, nullptr, nullptr, &width, &height);
        const SDL_Rect target{400 - origin.x + int(motion.slide), 490 - origin.y, width, height};
        SDL_SetTextureAlphaMod(preview, Uint8(std::min(1.0f, motion.alpha) * 255.0f));
        SDL_RenderCopy(renderer, preview, nullptr, &target);
        SDL_SetTextureAlphaMod(preview, 255);
    }
    const auto border = [&](int x, int y, int w, int h, SDL_Color tint) {
        color(renderer, tint); const SDL_Rect rect{x, y, w, h}; SDL_RenderDrawRect(renderer, &rect);
    };
    border(role.female() ? 803 : 663, 143, 95, 100, blue);
    border(640 + (role.appearance() - 1) * 75, 264, 60, 60, blue);
    border(role.mage() ? 715 : 640, 342, 60, 60, blue);
    if (gamepadMode) {
        const std::array<SDL_Rect, 5> focusRects{{
            {658, 138, 245, 110}, {635, 259, 295, 70}, {635, 337, 150, 70},
            {664, 423, 194, 28}, {690, 500, 190, 45}
        }};
        const SDL_Rect& focus = focusRects[std::size_t(std::clamp(roleCursor, 0, 4))];
        border(focus.x, focus.y, focus.w, focus.h, gold);
        border(focus.x + 1, focus.y + 1, focus.w - 2, focus.h - 2, gold);
    }
    fill(renderer, {667, 426, 188, 22}, {244, 244, 238, 255});
    if (font.ready()) {
        std::string shown = name;
        while (!shown.empty() && font.textWidth(shown.c_str(), 18) > 176) {
            removeLastCodepoint(shown); // keep the caret visible, so show the head
        }
        font.draw(renderer, shown.c_str(), 676, 429, {28, 28, 28, 255}, 18, 176);
        if (nameFocused && !gamepadMode) {
            const int caret = 676 + font.textWidth(shown.c_str(), 18) + 1;
            fill(renderer, {caret, 430, 2, 15}, {28, 28, 28, 255});
        }
    } else {
        text(renderer, 676, 433, name.empty() ? "NAME" : name.c_str(), 1, {28, 28, 28, 255});
    }
    fill(renderer, {610, 544, 335, 42}, {13,22,34,235});
    if (font.ready()) {
        const char* hint = gamepadMode
            ? "十字键/摇杆 选区  A 确认  X 职业  Y 改名  + 开始  B 返回"
            : "ENTER START  Q/E SEX  1-4 LOOK  TAB CLASS";
        font.draw(renderer, hint, 618, 549, white, 11, 320);
    } else {
        text(renderer, 620, 553, gamepadMode ? "PAD MOVE  A START  X CLASS  B BACK" : "ENTER TO START  Q E SEX  1 4 LOOK", 1, white);
    }
    if (noticeFrames > 0 && noticeText) {
        fill(renderer, {252, 560, 456, 30}, {13, 22, 34, 230});
        text(renderer, 268, 569, noticeText, 1, gold);
    }
}

struct EntryButtonTextures {
    SDL_Texture* up = nullptr;
    SDL_Texture* over = nullptr;
    SDL_Texture* down = nullptr;
};

struct EntryButton {
    const EntryButtonTextures* art = nullptr;
    SDL_Rect dest{};
    SDL_Rect hit{};
};

// Button order shared by the art table and the per-page layouts.
enum EntryArt { kOnePlayer, kTwoPlayer, kSetKey, kShowHelp, kShowMaker, kNewGame, kContinue, kBack, kEntryArtCount };

struct EntryButtonLayout {
    EntryArt art;
    SDL_Rect dest;
    SDL_Rect hit;
};

// Original Main menu layout: menu1/2/3 share the mainMenu origin. Offsets and
// sizes come from the SWF PlaceObject matrices; see export_entry_menu.py.
struct EntryAssets {
    SDL_Texture* background = nullptr;
    std::array<SDL_Texture*, 3> pages{};
    std::array<SDL_Rect, 3> pageDest{};
    std::array<EntryButtonTextures, kEntryArtCount> art{};
    std::array<EntryButton, 5> mainButtons{};
    std::array<EntryButton, 2> singleButtons{};
    std::array<EntryButton, 3> twoButtons{};
    // Original helpMC pages and the maker/author board. Optional: when the
    // export is absent the title menu still loads and reports the pages as
    // unavailable instead of showing blank screens.
    std::array<SDL_Texture*, 3> help{};
    SDL_Texture* maker = nullptr;
    bool overlaysReady = false;
};

void releaseTexture(SDL_Texture*& texture) {
    if (texture) { SDL_DestroyTexture(texture); texture = nullptr; }
}

void destroyEntryAssets(EntryAssets& entry) {
    releaseTexture(entry.background);
    for (auto*& texture : entry.pages) { releaseTexture(texture); }
    for (auto& button : entry.art) {
        releaseTexture(button.up); releaseTexture(button.over); releaseTexture(button.down);
    }
    for (auto*& texture : entry.help) { releaseTexture(texture); }
    releaseTexture(entry.maker);
    entry.overlaysReady = false;
}

SDL_Texture* loadEntryTexture(SDL_Renderer* renderer, const std::string& path, int width, int height) {
    SDL_Surface* image = loadBmpResource(path.c_str());
    SDL_Texture* texture = image && image->w == width && image->h == height ?
        SDL_CreateTextureFromSurface(renderer, image) : nullptr;
    if (image) { SDL_FreeSurface(image); }
    if (texture) { SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND); }
    else { std::fprintf(stderr, "Unable to load entry asset %s (expected %dx%d): %s\n", path.c_str(), width, height, SDL_GetError()); }
    return texture;
}

SDL_Texture* loadOptionalTexture(SDL_Renderer* renderer, const std::string& path, int width, int height) {
    SDL_Surface* image = loadBmpResource(path.c_str());
    SDL_Texture* texture = image && image->w == width && image->h == height ?
        SDL_CreateTextureFromSurface(renderer, image) : nullptr;
    if (image) { SDL_FreeSurface(image); }
    if (texture) { SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND); }
    return texture;
}

/**
 * 将表面按指定单元格宽高做水平镜像拷贝；整张图镜像时传 cellW = w, cellH = h。
 * 避免依赖 SDL_RenderCopyEx 在部分 Switch/GLES2 模拟器上的翻转路径。
 * @param source 源表面。
 * @param cellW 单元格宽度。
 * @param cellH 单元格高度。
 * @return 新建的 ARGB8888 表面，调用方负责 SDL_FreeSurface；失败返回 nullptr。
 */
SDL_Surface* createCellFlippedSurface(SDL_Surface* source, int cellW, int cellH) {
    if (!source || cellW <= 0 || cellH <= 0 || source->w % cellW != 0 || source->h % cellH != 0) {
        return nullptr;
    }
    SDL_Surface* rgba = source->format && source->format->format == SDL_PIXELFORMAT_ARGB8888
        ? source : SDL_ConvertSurfaceFormat(source, SDL_PIXELFORMAT_ARGB8888, 0);
    if (!rgba) { return nullptr; }
    SDL_Surface* flipped = SDL_CreateRGBSurfaceWithFormat(0, rgba->w, rgba->h, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!flipped) {
        if (rgba != source) { SDL_FreeSurface(rgba); }
        return nullptr;
    }
    if (SDL_MUSTLOCK(rgba)) { SDL_LockSurface(rgba); }
    if (SDL_MUSTLOCK(flipped)) { SDL_LockSurface(flipped); }
    const int cols = rgba->w / cellW;
    const int rows = rgba->h / cellH;
    for (int row = 0; row < rows; ++row) {
        for (int col = 0; col < cols; ++col) {
            const int baseX = col * cellW;
            const int baseY = row * cellH;
            for (int y = 0; y < cellH; ++y) {
                const auto* srcRow = reinterpret_cast<const Uint32*>(
                    static_cast<const Uint8*>(rgba->pixels) + (baseY + y) * rgba->pitch);
                auto* dstRow = reinterpret_cast<Uint32*>(
                    static_cast<Uint8*>(flipped->pixels) + (baseY + y) * flipped->pitch);
                for (int x = 0; x < cellW; ++x) {
                    dstRow[baseX + x] = srcRow[baseX + (cellW - 1 - x)];
                }
            }
        }
    }
    if (SDL_MUSTLOCK(flipped)) { SDL_UnlockSurface(flipped); }
    if (SDL_MUSTLOCK(rgba)) { SDL_UnlockSurface(rgba); }
    if (rgba != source) { SDL_FreeSurface(rgba); }
    return flipped;
}

/**
 * 从单个表面创建正反两张纹理，运行时仅用 SDL_RenderCopy 绘制。
 * @param renderer 目标渲染器。
 * @param source 源表面。
 * @param normal 输出正向纹理。
 * @param flipped 输出水平翻转纹理。
 * @param blend 纹理混合模式。
 * @return 两张纹理都创建成功返回 true。
 */
bool createTexturePair(SDL_Renderer* renderer, SDL_Surface* source,
                       SDL_Texture*& normal, SDL_Texture*& flipped,
                       SDL_BlendMode blend = SDL_BLENDMODE_BLEND) {
    normal = nullptr;
    flipped = nullptr;
    if (!renderer || !source) { return false; }
    SDL_Surface* mirrored = createCellFlippedSurface(source, source->w, source->h);
    if (!mirrored) { return false; }
    normal = SDL_CreateTextureFromSurface(renderer, source);
    flipped = SDL_CreateTextureFromSurface(renderer, mirrored);
    SDL_FreeSurface(mirrored);
    if (!normal || !flipped) {
        releaseTexture(normal);
        releaseTexture(flipped);
        return false;
    }
    SDL_SetTextureBlendMode(normal, blend);
    SDL_SetTextureBlendMode(flipped, blend);
    return true;
}

/**
 * 读取指定路径的 BMP 资源并生成正反两张纹理。
 * @param renderer 目标渲染器。
 * @param path 资源路径。
 * @param width 期望宽度（<=0 不限制）。
 * @param height 期望高度（<=0 不限制）。
 * @param normal 输出正向纹理。
 * @param flipped 输出水平翻转纹理。
 * @param blend 纹理混合模式。
 * @return 加载与创建成功返回 true。
 */
bool loadTexturePairResource(SDL_Renderer* renderer, const std::string& path, int width, int height,
                             SDL_Texture*& normal, SDL_Texture*& flipped,
                             SDL_BlendMode blend = SDL_BLENDMODE_BLEND) {
    SDL_Surface* image = loadBmpResource(path.c_str());
    const bool validSize = image && (width <= 0 || image->w == width) && (height <= 0 || image->h == height);
    const bool ok = validSize && createTexturePair(renderer, image, normal, flipped, blend);
    if (image) { SDL_FreeSurface(image); }
    return ok;
}

/**
 * 主角 44 帧单帧纹理集（282x229 正向与预翻转）。
 * 把 1128x2519 大图拆分为小帧并使用 SDL_RenderCopy，可同时规避高度 > 2048
 * 与 SDL_RenderCopyEx 在模拟器/GLES2 上的不可见问题。
 */
struct CharacterFrames {
    static constexpr int kColumns = 4;
    static constexpr int kRows = 11;
    static constexpr int kCount = kColumns * kRows;
    static constexpr int kCellW = 282;
    static constexpr int kCellH = 229;
    std::array<SDL_Texture*, kCount> normal{};
    std::array<SDL_Texture*, kCount> flipped{};
    bool ready = false;
};

/**
 * 释放主角全部单帧纹理并重置状态。
 * @param frames 主角纹理集。
 */
void destroyCharacterFrames(CharacterFrames& frames) {
    for (auto*& texture : frames.normal) { releaseTexture(texture); }
    for (auto*& texture : frames.flipped) { releaseTexture(texture); }
    frames.ready = false;
}

/**
 * 从 1128x2519 主角表 BMP 切片生成 44 组正反 282x229 纹理。
 * @param renderer 目标渲染器。
 * @param path 主角表路径。
 * @param out 输出纹理集（成功时自动替换原有纹理，失败保持原状）。
 * @return 全部 44 帧均生成成功返回 true。
 */
bool loadCharacterFrames(SDL_Renderer* renderer, const char* path, CharacterFrames& out) {
    if (!renderer || !path) { return false; }
    SDL_Surface* sheet = loadBmpResource(path);
    if (!sheet || sheet->w != CharacterFrames::kColumns * CharacterFrames::kCellW ||
        sheet->h != CharacterFrames::kRows * CharacterFrames::kCellH) {
        if (sheet) { SDL_FreeSurface(sheet); }
        return false;
    }
    SDL_Surface* rgba = sheet->format && sheet->format->format == SDL_PIXELFORMAT_ARGB8888
        ? sheet : SDL_ConvertSurfaceFormat(sheet, SDL_PIXELFORMAT_ARGB8888, 0);
    if (rgba != sheet) { SDL_FreeSurface(sheet); }
    if (!rgba) { return false; }

    CharacterFrames next;
    SDL_Surface* cell = SDL_CreateRGBSurfaceWithFormat(
        0, CharacterFrames::kCellW, CharacterFrames::kCellH, 32, SDL_PIXELFORMAT_ARGB8888);
    bool ok = cell != nullptr;
    if (ok) {
        SDL_SetSurfaceBlendMode(rgba, SDL_BLENDMODE_NONE);
        for (int index = 0; index < CharacterFrames::kCount && ok; ++index) {
            SDL_Rect src{(index % CharacterFrames::kColumns) * CharacterFrames::kCellW,
                         (index / CharacterFrames::kColumns) * CharacterFrames::kCellH,
                         CharacterFrames::kCellW, CharacterFrames::kCellH};
            SDL_FillRect(cell, nullptr, 0);
            if (SDL_BlitSurface(rgba, &src, cell, nullptr) != 0 ||
                !createTexturePair(renderer, cell, next.normal[size_t(index)], next.flipped[size_t(index)])) {
                ok = false;
            }
        }
    }
    if (cell) { SDL_FreeSurface(cell); }
    SDL_FreeSurface(rgba);
    if (!ok) {
        destroyCharacterFrames(next);
        return false;
    }
    next.ready = true;
    destroyCharacterFrames(out);
    out = next;
    return true;
}

void destroyRoleChoiceAssets(RoleChoiceAssets& choice) {
    for (auto*& texture : choice.icons) { releaseTexture(texture); }
    for (auto*& texture : choice.iconsFlipped) { releaseTexture(texture); }
    for (auto*& texture : choice.bodies) { releaseTexture(texture); }
    for (auto*& texture : choice.clothes) { releaseTexture(texture); }
    choice.ready = false;
}

bool loadRoleChoiceAssets(SDL_Renderer* renderer, const std::string& dir, RoleChoiceAssets& choice) {
    bool ok = true;
    for (int i = 0; i < 10; ++i) {
        ok = loadTexturePairResource(renderer, dir + "/choice-" + std::to_string(i + 1) + ".bmp",
                                     60, 60, choice.icons[i], choice.iconsFlipped[i]) && ok;
    }
    for (int i = 0; i < 8; ++i) {
        choice.bodies[i] = loadEntryTexture(renderer, dir + "/sex-" + std::to_string(i + 1) + ".bmp", 95, 100);
        ok = ok && choice.bodies[i] != nullptr;
    }
    for (int i = 0; i < 2; ++i) {
        choice.clothes[i] = loadEntryTexture(renderer, dir + "/career-" + std::to_string(i + 1) + ".bmp", 95, 100);
        ok = ok && choice.clothes[i] != nullptr;
    }
    choice.ready = ok;
    return ok;
}

// Original ms1mc orb frames (120x50 each, six frames).
struct SkillEffectAssets {
    std::array<SDL_Texture*, 6> ms1{};
    std::array<SDL_Texture*, 6> ms1Flipped{};
    bool ready = false;
};

void destroySkillEffectAssets(SkillEffectAssets& effects) {
    for (auto*& texture : effects.ms1) { releaseTexture(texture); }
    for (auto*& texture : effects.ms1Flipped) { releaseTexture(texture); }
    effects.ready = false;
}

bool loadSkillEffectAssets(SDL_Renderer* renderer, const std::string& dir, SkillEffectAssets& effects) {
    bool ok = true;
    for (int i = 0; i < 6; ++i) {
        ok = loadTexturePairResource(renderer, dir + "/ms1-" + std::to_string(i + 1) + ".bmp",
                                     120, 50, effects.ms1[i], effects.ms1Flipped[i]) && ok;
    }
    effects.ready = ok;
    return ok;
}

// lightDealer symbols exported by export_lights.py. Duplicate frames share
// one texture; the generated table maps the Flash frame to that texture.
struct LightTextureSet {
    std::vector<SDL_Texture*> frames;
    std::vector<SDL_Texture*> flipped;
};

struct LightAssets {
    std::array<LightTextureSet, size_t(SourceLightKind::Count)> sets{};
    bool ready = false;
};

void destroyLightAssets(LightAssets& lights) {
    for (auto& set : lights.sets) {
        for (auto*& texture : set.frames) { releaseTexture(texture); }
        for (auto*& texture : set.flipped) { releaseTexture(texture); }
    }
    lights.ready = false;
}

bool loadLightAssets(SDL_Renderer* renderer, const std::string& dir, LightAssets& lights) {
    bool ok = true;
    for (int kind = 1; kind < int(SourceLightKind::Count); ++kind) {
        const auto& data = sourceLightFrameData(SourceLightKind(kind));
        auto& frames = lights.sets[size_t(kind)].frames;
        auto& flipped = lights.sets[size_t(kind)].flipped;
        frames.resize(size_t(data.uniqueFrames));
        flipped.resize(size_t(data.uniqueFrames));
        const SDL_BlendMode blend = SourceLightKind(kind) != SourceLightKind::Dead ? SDL_BLENDMODE_ADD : SDL_BLENDMODE_BLEND;
        for (int index = 0; index < data.uniqueFrames; ++index) {
            ok = loadTexturePairResource(renderer,
                                         dir + "/" + data.name + "-" + std::to_string(index + 1) + ".bmp",
                                         data.width, data.height,
                                         frames[size_t(index)], flipped[size_t(index)], blend) && ok;
        }
    }
    lights.ready = ok;
    return ok;
}

// worddealer.addWord digits. Each style (w1 for enemy victims, w2 for the
// hero and battle pet) has ten static cells exported by export_words.py.
struct WordAssets {
    std::array<std::array<SDL_Texture*, 10>, int(SourceWordStyle::Count)> digits{};
    bool ready = false;
};

void destroyWordAssets(WordAssets& words) {
    for (auto& style : words.digits) {
        for (auto*& texture : style) { releaseTexture(texture); }
    }
    words.ready = false;
}

bool loadWordAssets(SDL_Renderer* renderer, const std::string& dir, WordAssets& words) {
    bool ok = true;
    for (int style = 0; style < int(SourceWordStyle::Count); ++style) {
        for (int digit = 0; digit < 10; ++digit) {
            const auto& data = kSourceWordDigits[style][digit];
            words.digits[size_t(style)][size_t(digit)] = loadEntryTexture(
                renderer, dir + "/" + data.name + ".bmp", data.width, data.height);
            ok = ok && words.digits[size_t(style)][size_t(digit)] != nullptr;
        }
    }
    words.ready = ok;
    return ok;
}

struct BagAssets {
    SDL_Texture* panel = nullptr;
    SDL_Texture* enhance = nullptr;
    SDL_Texture* slot = nullptr;
    std::array<SDL_Texture*, kEquipDefinitions.size()> icons{};
    std::array<SDL_Texture*, 5> gems{};
    bool ready = false;
};

constexpr std::array<int, 5> kGemIds{{2001, 2002, 2003, 2004, 2005}};

void destroyBagAssets(BagAssets& bag) {
    releaseTexture(bag.panel);
    releaseTexture(bag.enhance);
    releaseTexture(bag.slot);
    for (auto*& texture : bag.icons) { releaseTexture(texture); }
    for (auto*& texture : bag.gems) { releaseTexture(texture); }
    bag.ready = false;
}

SDL_Texture* bagEquipmentIcon(const BagAssets& bag, int id) {
    for (std::size_t i = 0; i < kEquipDefinitions.size(); ++i) {
        if (kEquipDefinitions[i].id == id) { return bag.icons[i]; }
    }
    return nullptr;
}

SDL_Texture* bagGemIcon(const BagAssets& bag, int id) {
    for (std::size_t i = 0; i < kGemIds.size(); ++i) {
        if (kGemIds[i] == id) { return bag.gems[i]; }
    }
    return nullptr;
}

bool loadBagAssets(SDL_Renderer* renderer, const std::string& dir, BagAssets& bag) {
    bag.panel = loadEntryTexture(renderer, dir + "/bag-panel.bmp", 616, 400);
    bag.enhance = loadEntryTexture(renderer, dir + "/enhance-panel.bmp", 677, 396);
    bag.slot = loadEntryTexture(renderer, dir + "/item-slot.bmp", 39, 39);
    bool ok = bag.panel && bag.enhance && bag.slot;
    for (std::size_t i = 0; i < kEquipDefinitions.size(); ++i) {
        bag.icons[i] = loadEntryTexture(renderer, dir + "/icons/" +
            std::to_string(kEquipDefinitions[i].id) + ".bmp", 32, 32);
        ok = ok && bag.icons[i];
    }
    for (std::size_t i = 0; i < kGemIds.size(); ++i) {
        bag.gems[i] = loadEntryTexture(renderer, dir + "/icons/" + std::to_string(kGemIds[i]) + ".bmp", 32, 32);
        ok = ok && bag.gems[i];
    }
    bag.ready = ok;
    return ok;
}

// Dropped-item icons exported by export_items.py: 9 consumables, the 5 o<id>_i
// gems and the 54 e<id>_i equipment icons. Every icon is 32x32 and shares one
// MovieClip registration point taken from the SVG root transform.
constexpr std::array<const char*, 9> kItemConsumableNames{{"hps", "hpm", "hpb", "mps", "mpm", "mpb",
                                                          "exps", "expm", "expb"}};
constexpr double kItemIconOriginX = 14.65;
constexpr double kItemIconOriginY = 25.65;

struct ItemAssets {
    std::array<SDL_Texture*, kItemConsumableNames.size()> consumables{};
    std::array<SDL_Texture*, kGemIds.size()> gems{};
    std::array<SDL_Texture*, kEquipDefinitions.size()> equipment{};
    bool ready = false;
};

void destroyItemAssets(ItemAssets& items) {
    for (auto*& texture : items.consumables) { releaseTexture(texture); }
    for (auto*& texture : items.gems) { releaseTexture(texture); }
    for (auto*& texture : items.equipment) { releaseTexture(texture); }
    items.ready = false;
}

bool loadItemAssets(SDL_Renderer* renderer, const std::string& dir, ItemAssets& items) {
    bool ok = true;
    for (std::size_t i = 0; i < kItemConsumableNames.size(); ++i) {
        items.consumables[i] = loadEntryTexture(renderer, dir + "/" +
            std::string(kItemConsumableNames[i]) + ".bmp", 32, 32);
        ok = ok && items.consumables[i];
    }
    for (std::size_t i = 0; i < kGemIds.size(); ++i) {
        items.gems[i] = loadEntryTexture(renderer, dir + "/gem-" + std::to_string(kGemIds[i]) + ".bmp", 32, 32);
        ok = ok && items.gems[i];
    }
    for (std::size_t i = 0; i < kEquipDefinitions.size(); ++i) {
        items.equipment[i] = loadEntryTexture(renderer, dir + "/equip-" +
            std::to_string(kEquipDefinitions[i].id) + ".bmp", 32, 32);
        ok = ok && items.equipment[i];
    }
    items.ready = ok;
    return ok;
}

SDL_Texture* itemIcon(const ItemAssets& items, const SourceItem& item) {
    switch (item.kind) {
        case SourceItemKind::HealthSmall: return items.consumables[0];
        case SourceItemKind::HealthMedium: return items.consumables[1];
        case SourceItemKind::HealthBig: return items.consumables[2];
        case SourceItemKind::MpSmall: return items.consumables[3];
        case SourceItemKind::MpMedium: return items.consumables[4];
        case SourceItemKind::MpBig: return items.consumables[5];
        case SourceItemKind::ExpSmall: return items.consumables[6];
        case SourceItemKind::ExpMedium: return items.consumables[7];
        case SourceItemKind::ExpBig: return items.consumables[8];
        case SourceItemKind::Material:
            for (std::size_t i = 0; i < kGemIds.size(); ++i) {
                if (kGemIds[i] == item.id) { return items.gems[i]; }
            }
            return nullptr;
        case SourceItemKind::Equipment:
            for (std::size_t i = 0; i < kEquipDefinitions.size(); ++i) {
                if (kEquipDefinitions[i].id == item.id) { return items.equipment[i]; }
            }
            return nullptr;
    }
    return nullptr;
}

// PatKnapsack (mcPatKnapsack 961): the panel background is the static
// npc-panels/pet.bmp export; export_pets.py adds the Work/Rest buttons, the
// selection and work markers, the close button, 9 pet icons and 9 animated
// 15-frame previews. Grid/text geometry is from PatKnapsack.as/setSpriteInfo.
constexpr int kPetPanelX = 150, kPetPanelY = 150;
constexpr double kPetGridX = 372.15, kPetGridY = 84.75;
constexpr double kPetGridStepX = 62.05, kPetGridStepY = 63.25;
constexpr int kPetGridColumns = 4, kPetGridCapacity = 16;
constexpr int kPetPreviewFrames = 15;
constexpr int kPetIconSize = 47;
// Pet form order matches heroroad::petForms().
constexpr int kPetPreviewSize[9][2] = {{56,46},{56,81},{109,118},{52,55},{75,64},{89,82},{37,50},{60,80},{88,90}};
// export_pets.py metadata: buttons are children of the panel symbol.
constexpr int kPetWorkButtonX = 159, kPetWorkButtonY = 187;
constexpr int kPetCloseX = 576, kPetCloseY = 4;
constexpr double kPetChoseOffsetX = -27.05, kPetChoseOffsetY = -28.15;
constexpr double kPetWorkMarkOffsetX = 0.55, kPetWorkMarkOffsetY = 3.8; // (2,5)+origin
constexpr int kPetDetailX = 263;
constexpr int kPetInfoY = 227;

struct PetAssets {
    SDL_Texture* work = nullptr;
    SDL_Texture* rest = nullptr;
    SDL_Texture* chose = nullptr;
    SDL_Texture* workMark = nullptr;
    SDL_Texture* close = nullptr;
    std::array<SDL_Texture*, 9> icons{};
    std::array<std::array<SDL_Texture*, kPetPreviewFrames>, 9> previews{};
    bool ready = false;
};

struct PetPanelState {
    int selected = -1;
    int hover = -1;
};

int petFormIndex(int id) {
    const auto& forms = petForms();
    for (std::size_t i = 0; i < forms.size(); ++i) {
        if (forms[i].id == id) { return int(i); }
    }
    return -1;
}

void destroyPetAssets(PetAssets& assets) {
    releaseTexture(assets.work); releaseTexture(assets.rest); releaseTexture(assets.chose);
    releaseTexture(assets.workMark); releaseTexture(assets.close);
    for (auto*& texture : assets.icons) { releaseTexture(texture); }
    for (auto& frames : assets.previews) { for (auto*& texture : frames) { releaseTexture(texture); } }
    assets.ready = false;
}

bool loadPetAssets(SDL_Renderer* renderer, const std::string& dir, PetAssets& assets) {
    bool ok = true;
    assets.work = loadEntryTexture(renderer, dir + "/panel/btnwork.bmp", 50, 23);
    assets.rest = loadEntryTexture(renderer, dir + "/panel/btnrest.bmp", 50, 23);
    assets.chose = loadEntryTexture(renderer, dir + "/panel/mcchose.bmp", 55, 55);
    assets.workMark = loadEntryTexture(renderer, dir + "/panel/mcwork.bmp", 20, 19);
    assets.close = loadEntryTexture(renderer, dir + "/panel/btnclose.bmp", 24, 22);
    ok = ok && assets.work && assets.rest && assets.chose && assets.workMark && assets.close;
    const auto& forms = petForms();
    for (std::size_t i = 0; i < forms.size(); ++i) {
        assets.icons[i] = loadEntryTexture(renderer, dir + "/icons/" +
            std::to_string(forms[i].id) + ".bmp", kPetIconSize, kPetIconSize);
        ok = ok && assets.icons[i];
        for (int frame = 0; frame < kPetPreviewFrames; ++frame) {
            char name[32];
            std::snprintf(name, sizeof(name), "/preview/%d-%02d.bmp", forms[i].id, frame + 1);
            assets.previews[i][std::size_t(frame)] = loadEntryTexture(renderer, dir + name,
                kPetPreviewSize[i][0], kPetPreviewSize[i][1]);
            ok = ok && assets.previews[i][std::size_t(frame)];
        }
    }
    assets.ready = ok;
    return ok;
}

// export_pet_battle.py battle art. Frames are 240x170 with the pet's feet at
// (110,140); the four skill projectiles are 240x300 with the spawn point at
// (110,250). Only the active form and the projectiles in flight are kept
// resident, because all nine forms together are about 55 MB of RGBA.
constexpr int kPetBattleCellW = 240, kPetBattleCellH = 170;
constexpr int kPetBattleOriginX = 110, kPetBattleOriginY = 140;
constexpr int kPetProjectileCellW = 240, kPetProjectileCellH = 300;
constexpr int kPetProjectileOriginX = 110, kPetProjectileOriginY = 250;
constexpr int kPetPeticonW = 80, kPetPeticonH = 40;
constexpr int kPetHeadSize = 48;
// petStaBoard1 registration is the SVG group translation (-24.5,-24.75); the
// petrole places it at (-30,500), so the bitmap's top-left is (-5.5,524.75).
constexpr int kPetBoardWidth = 243, kPetBoardHeight = 55;
constexpr int kPetBoardX = -5, kPetBoardY = 525;
// petStaBoard1 bar/text transforms minus the group translation.
constexpr int kPetBarX[3] = {60, 147, 60};
constexpr int kPetBarY[3] = {22, 22, 38};
constexpr int kPetBarWidth[3] = {78, 78, 165};
constexpr int kPetBarHeight = 9;
constexpr int kPetLvTextX = 38, kPetLvTextY = 39;
constexpr int kPetHpTextX = 63, kPetHpTextY = 20;
constexpr int kPetMpTextX = 151, kPetMpTextY = 20;
constexpr int kPetExpTextX = 103, kPetExpTextY = 36;
// tipShow.showTip("npt",1) adds the clip at (-70,100). Its own 450x65 content
// starts at mc-local x=-100 after bgMC's scaleX=-1/x=350, hence -170 on screen.
constexpr int kPetTipWidth = 450, kPetTipHeight = 65;
constexpr int kPetTipX = -170, kPetTipY = 100;
constexpr int kPetTipTicks = 70;
constexpr const char* kPetBattleFormNames[9] = {"pet1_1", "pet1_2", "pet1_3", "pet2_1", "pet2_2",
                                                "pet2_3", "pet3_1", "pet3_2", "pet3_3"};
constexpr int kPetBattleFormFrames[9] = {34, 25, 30, 43, 34, 33, 35, 37, 48};
constexpr const char* kPetProjectileNames[4] = {"p1mc", "p2mc", "p3mc", "p4mc"};
constexpr int kPetProjectileFrames[4] = {4, 6, 15, 1};

struct PetBattleAssets {
    std::string dir;
    std::array<std::vector<SDL_Texture*>, 9> forms;
    std::array<std::vector<SDL_Texture*>, 9> formsFlipped;
    std::array<bool, 9> formLoaded{};
    // The battle pet and a specialrole enemy can show two different forms in
    // one frame; keep the previous form resident instead of reloading it.
    int lastForm = -1;
    std::array<std::vector<SDL_Texture*>, 4> projectiles;
    std::array<std::vector<SDL_Texture*>, 4> projectilesFlipped;
    std::array<bool, 4> projectileLoaded{};
    std::array<SDL_Texture*, 9> peticons{};
    std::array<SDL_Texture*, 9> heads{};
    SDL_Texture* board = nullptr;
    std::array<SDL_Texture*, 3> bars{};
    // tipShow "npt": the new-pet banner has three unique pictures.
    std::array<SDL_Texture*, 3> tipFrames{};
    bool tipLoaded = false;
    // tipShow "stN": mainrole.checkNewSkill banners. Pictures are loaded on
    // first use because a hero only unlocks one or two of them per career.
    std::array<std::vector<SDL_Texture*>, size_t(SourceTipKind::Count)> tipSets;
    std::array<bool, size_t(SourceTipKind::Count)> tipSetLoaded{};
    bool extrasLoaded = false;
    bool available = false;
};

void releasePetTextureVector(std::vector<SDL_Texture*>& frames) {
    for (auto*& texture : frames) { releaseTexture(texture); }
    frames.clear();
}

// export_boss.py: bigroleN's pictures are trimmed cells with a per-frame world
// offset (relative to the feet loader). The attack2 projectile of each boss
// (s1mc for b1, s2mc for b2, s8mc for b7) is a separate sprite. The 306x19
// bossStaBoard is shared by every boss bar.
constexpr int kBossIndexMax = 12; // bigrole b1..b11
struct BossAssets {
    int index = 0;
    std::vector<SDL_Texture*> frames;
    std::vector<SDL_Texture*> framesFlipped;
    std::vector<SDL_Rect> bounds;
    std::vector<SDL_Texture*> shots;
    std::vector<SDL_Texture*> shotsFlipped;
    std::vector<SDL_Rect> shotBounds;
    bool ready = false;
};
struct BossBoardAssets {
    SDL_Texture* base = nullptr;
    SDL_Texture* bar = nullptr;
    bool ready = false;
};

// bigmapdealer.initBigMap plays btnN only for the ids in
// gameActorDate.mapArray, so export_world_ui.py writes the map art and each
// button (btn1..btn13) as separate layers. The visible art of each layer is
// also the clickable btnN movieclip area.
constexpr int kMapButtonCount = 13;

struct MapButtonAssets {
    std::array<SDL_Texture*, kMapButtonCount> buttons{};
    std::array<SDL_Rect, kMapButtonCount> boxes{};
    // bigmapdealer listens on the btnN clip itself, so the clickable area is
    // the drawn parchment. Keep a 1-bit-per-pixel mask of each exported layer.
    std::array<std::vector<std::uint32_t>, kMapButtonCount> hitMasks{};
    std::array<int, kMapButtonCount> maskWidths{};
};

// btnN.play() runs the button's 1..10 timeline once; frames 2..9 are the same
// art at 1/8..7/8 alpha and frame 10 is the resting frame. The flagged buttons
// keep their visible state for the whole process, like bigMapMc's children.
struct MapButtonState {
    std::array<bool, kMapButtonCount> revealed{};
    std::array<int, kMapButtonCount> frame{};
    MapButtonState() { frame.fill(10); }
};

// The map button layers are full-stage transparent BMPs. Record the alpha
// bounding box and a bit per opaque pixel so a click has to land on the drawn
// part of the original btnN clip, not just its rectangle.
SDL_Rect captureButtonHitArea(SDL_Surface* image, std::vector<std::uint32_t>& mask, int& maskWidth) {
    SDL_Rect box{0, 0, 0, 0};
    mask.clear();
    maskWidth = 0;
    if (!image || !image->format || image->format->BytesPerPixel != 4) { return box; }
    if (SDL_MUSTLOCK(image) && SDL_LockSurface(image) != 0) { return box; }
    const std::size_t pixels = std::size_t(image->w) * std::size_t(image->h);
    mask.assign((pixels + 31) / 32, 0);
    int minX = image->w, minY = image->h, maxX = -1, maxY = -1;
    for (int y = 0; y < image->h; ++y) {
        const auto* row = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(image->pixels) + y * image->pitch);
        for (int x = 0; x < image->w; ++x) {
            Uint8 r = 0, g = 0, b = 0, a = 0;
            SDL_GetRGBA(row[x], image->format, &r, &g, &b, &a);
            if (a == 0) { continue; }
            const std::size_t bit = std::size_t(y) * std::size_t(image->w) + std::size_t(x);
            mask[bit / 32] |= std::uint32_t(1) << (bit % 32);
            if (x < minX) { minX = x; }
            if (x > maxX) { maxX = x; }
            if (y < minY) { minY = y; }
            if (y > maxY) { maxY = y; }
        }
    }
    if (SDL_MUSTLOCK(image)) { SDL_UnlockSurface(image); }
    if (maxX >= minX && maxY >= minY) {
        box = SDL_Rect{minX, minY, maxX - minX + 1, maxY - minY + 1};
    }
    maskWidth = image->w;
    return box;
}

int mapButtonAlpha(int frame) {
    static constexpr int kAlpha[] = {0, 0, 32, 63, 96, 127, 160, 191, 224, 255, 255};
    return kAlpha[std::clamp(frame, 1, 10)];
}

bool readFrameManifest(const std::string& path, std::vector<SDL_Rect>& bounds) {
    std::string text;
    if (!readTextResource(path, text)) { return false; }
    std::istringstream stream(text);
    int count = 0;
    if (!(stream >> count) || count < 0) { return false; }
    bounds.clear();
    for (int i = 0; i < count; ++i) {
        int frame = 0;
        SDL_Rect rect{};
        if (!(stream >> frame >> rect.x >> rect.y >> rect.w >> rect.h) || frame != i + 1) { return false; }
        bounds.push_back(rect);
    }
    return true;
}

// A briefless sprite directory: frames.txt plus numbered BMP cells.
bool loadSpriteDirectory(SDL_Renderer* renderer, const std::string& dir,
                         std::vector<SDL_Texture*>& frames, std::vector<SDL_Texture*>& flipped,
                         std::vector<SDL_Rect>& bounds) {
    if (!readFrameManifest(dir + "/frames.txt", bounds) || bounds.empty()) { return false; }
    for (std::size_t i = 0; i < bounds.size(); ++i) {
        char name[32];
        std::snprintf(name, sizeof(name), "/%02d.bmp", int(i) + 1);
        SDL_Texture* normalTex = nullptr;
        SDL_Texture* flippedTex = nullptr;
        if (!loadTexturePairResource(renderer, dir + name, bounds[i].w, bounds[i].h, normalTex, flippedTex)) {
            std::fprintf(stderr, "Sprite cell %zu is missing or has the wrong size: %s\n", i + 1, dir.c_str());
            return false;
        }
        frames.push_back(normalTex);
        flipped.push_back(flippedTex);
    }
    return true;
}

bool loadBossAssets(SDL_Renderer* renderer, const std::string& dir,
                    std::array<BossAssets, kBossIndexMax>& assets, BossBoardAssets& board) {
    // bigrole1's attack2 uses s1mc, bigrole2's s2mc and bigrole7's s8mc; every
    // other boss casts no projectile.
    struct Shot { int index; const char* name; };
    static const Shot kShots[] = {{1, "s1mc"}, {2, "s2mc"}, {7, "s8mc"}};
    for (int index = 1; index < kBossIndexMax; ++index) {
        char folder[16];
        std::snprintf(folder, sizeof(folder), "/b%d", index);
        const std::string bossDir = dir + folder;
        if (!readFrameManifest(bossDir + "/frames.txt", assets[std::size_t(index)].bounds)) { continue; }
        BossAssets& boss = assets[std::size_t(index)];
        boss.index = index;
        if (!loadSpriteDirectory(renderer, bossDir, boss.frames, boss.framesFlipped, boss.bounds)) {
            std::fprintf(stderr, "Unable to load boss pictures: %s\n", bossDir.c_str());
            return false;
        }
        for (const Shot& shot : kShots) {
            if (shot.index != index) { continue; }
            const std::string shotDir = dir + "/" + shot.name;
            if (readFrameManifest(shotDir + "/frames.txt", boss.shotBounds)) {
                if (!loadSpriteDirectory(renderer, shotDir, boss.shots, boss.shotsFlipped, boss.shotBounds)) {
                    std::fprintf(stderr, "Unable to load boss projectile: %s\n", shotDir.c_str());
                    return false;
                }
            }
        }
        boss.ready = true;
    }
    SDL_Surface* base = loadBmpResource((dir + "/board/base.bmp").c_str());
    SDL_Surface* bar = loadBmpResource((dir + "/board/hpbar.bmp").c_str());
    if (base && base->w == 306 && base->h == 19) { board.base = SDL_CreateTextureFromSurface(renderer, base); }
    if (bar && bar->w == 300 && bar->h == 10) { board.bar = SDL_CreateTextureFromSurface(renderer, bar); }
    if (base) { SDL_FreeSurface(base); }
    if (bar) { SDL_FreeSurface(bar); }
    if (board.base) { SDL_SetTextureBlendMode(board.base, SDL_BLENDMODE_BLEND); }
    if (board.bar) { SDL_SetTextureBlendMode(board.bar, SDL_BLENDMODE_BLEND); }
    board.ready = board.base && board.bar;
    bool any = false;
    for (const auto& boss : assets) { if (boss.ready) { any = true; break; } }
    return any;
}

void destroyBossAssets(std::array<BossAssets, kBossIndexMax>& assets, BossBoardAssets& board) {
    for (auto& boss : assets) {
        releasePetTextureVector(boss.frames);
        releasePetTextureVector(boss.framesFlipped);
        releasePetTextureVector(boss.shots);
        releasePetTextureVector(boss.shotsFlipped);
        boss.bounds.clear();
        boss.shotBounds.clear();
        boss.ready = false;
    }
    releaseTexture(board.base);
    releaseTexture(board.bar);
    board.ready = false;
}

void destroyPetBattleAssets(PetBattleAssets& assets) {
    for (auto& frames : assets.forms) { releasePetTextureVector(frames); }
    for (auto& frames : assets.formsFlipped) { releasePetTextureVector(frames); }
    for (auto& frames : assets.projectiles) { releasePetTextureVector(frames); }
    for (auto& frames : assets.projectilesFlipped) { releasePetTextureVector(frames); }
    for (auto*& texture : assets.peticons) { releaseTexture(texture); }
    for (auto*& texture : assets.heads) { releaseTexture(texture); }
    releaseTexture(assets.board);
    for (auto*& texture : assets.bars) { releaseTexture(texture); }
    for (auto*& texture : assets.tipFrames) { releaseTexture(texture); }
    for (auto& frames : assets.tipSets) { releasePetTextureVector(frames); }
    assets.formLoaded.fill(false);
    assets.projectileLoaded.fill(false);
    assets.extrasLoaded = false;
    assets.tipLoaded = false;
    assets.tipSetLoaded.fill(false);
    assets.lastForm = -1;
    assets.available = false;
}

SDL_Texture* loadPetFrame(SDL_Renderer* renderer, const std::string& dir, const char* folder,
                          int frame, int width, int height) {
    char name[32];
    std::snprintf(name, sizeof(name), "%02d.bmp", frame);
    return loadOptionalTexture(renderer, dir + "/" + folder + "/" + name, width, height);
}

bool loadPetBattleExtras(SDL_Renderer* renderer, PetBattleAssets& assets) {
    if (!assets.available || assets.extrasLoaded) { return assets.extrasLoaded; }
    assets.extrasLoaded = true;
    bool ok = true;
    for (int frame = 1; frame <= 9; ++frame) {
        assets.peticons[size_t(frame - 1)] = loadPetFrame(renderer, assets.dir, "peticon", frame,
                                                           kPetPeticonW, kPetPeticonH);
        assets.heads[size_t(frame - 1)] = loadPetFrame(renderer, assets.dir, "head", frame,
                                                       kPetHeadSize, kPetHeadSize);
        ok = ok && assets.peticons[size_t(frame - 1)] && assets.heads[size_t(frame - 1)];
    }
    assets.board = loadOptionalTexture(renderer, assets.dir + "/board/base.bmp", kPetBoardWidth, kPetBoardHeight);
    static const int widths[3] = {78, 78, 165};
    static const char* names[3] = {"hpBar", "mpBar", "expBar"};
    for (int i = 0; i < 3; ++i) {
        assets.bars[size_t(i)] = loadOptionalTexture(renderer,
            assets.dir + "/board/" + names[i] + ".bmp", widths[i], kPetBarHeight);
        ok = ok && assets.bars[size_t(i)] != nullptr;
    }
    ok = ok && assets.board != nullptr;
    // tipShow("npt"): 450x65 pictures rasterized with bgMC's scaleX=-1/x=350
    // applied, so the banner is drawn unchanged. Missing tip art is optional.
    if (!assets.tipLoaded) {
        assets.tipLoaded = true;
        bool tipOk = true;
        for (int frame = 1; frame <= 3; ++frame) {
            assets.tipFrames[size_t(frame - 1)] = loadPetFrame(renderer, assets.dir + "/tips", "npt",
                                                               frame, kPetTipWidth, kPetTipHeight);
            tipOk = tipOk && assets.tipFrames[size_t(frame - 1)] != nullptr;
        }
        if (!tipOk) { std::fprintf(stderr, "New-pet tip art is missing in %s/tips\n", assets.dir.c_str()); }
    }
    if (!ok) {
        std::fprintf(stderr, "Battle pet art is incomplete in %s\n", assets.dir.c_str());
    }
    return ok;
}

// tipShow("stN"): mainrole.checkNewSkill banners. Each set is loaded on first
// use; the generated map folds the 70 clip frames onto 3 unique pictures.
bool loadTipSet(SDL_Renderer* renderer, PetBattleAssets& assets, SourceTipKind kind) {
    const int index = int(kind);
    if (!assets.available || kind == SourceTipKind::None || index >= int(SourceTipKind::Count)) { return false; }
    if (assets.tipSetLoaded[size_t(index)]) { return !assets.tipSets[size_t(index)].empty(); }
    assets.tipSetLoaded[size_t(index)] = true;
    const SourceTipData& data = sourceTipData(kind);
    auto& frames = assets.tipSets[size_t(index)];
    bool ok = true;
    for (int frame = 1; frame <= data.uniqueFrames; ++frame) {
        SDL_Texture* texture = loadPetFrame(renderer, assets.dir + "/tips", data.name, frame,
                                            data.width, data.height);
        ok = ok && texture != nullptr;
        frames.push_back(texture);
    }
    if (!ok) {
        std::fprintf(stderr, "Level-up tip art is missing in %s/tips/%s\n", assets.dir.c_str(), data.name);
        releasePetTextureVector(frames);
    }
    return ok;
}

bool loadPetBattleForm(SDL_Renderer* renderer, PetBattleAssets& assets, int form) {
    if (!assets.available || form < 0 || form >= 9) { return false; }
    if (assets.formLoaded[size_t(form)]) { assets.lastForm = form; return !assets.forms[size_t(form)].empty(); }
    // fightMain.petEvolve replaces the old form, so keep the previous one
    // resident; a specialrole enemy may need a different form in this frame.
    const int previous = assets.lastForm;
    for (int i = 0; i < 9; ++i) {
        if (i != form && i != previous) {
            releasePetTextureVector(assets.forms[size_t(i)]);
            releasePetTextureVector(assets.formsFlipped[size_t(i)]);
            assets.formLoaded[size_t(i)] = false;
        }
    }
    assets.lastForm = form;
    assets.formLoaded[size_t(form)] = true;
    auto& frames = assets.forms[size_t(form)];
    auto& flipped = assets.formsFlipped[size_t(form)];
    frames.reserve(size_t(kPetBattleFormFrames[form]));
    flipped.reserve(size_t(kPetBattleFormFrames[form]));
    for (int frame = 1; frame <= kPetBattleFormFrames[form]; ++frame) {
        char name[32];
        std::snprintf(name, sizeof(name), "%02d.bmp", frame);
        SDL_Texture* normalTex = nullptr;
        SDL_Texture* flippedTex = nullptr;
        if (!loadTexturePairResource(renderer, assets.dir + "/pets/" + kPetBattleFormNames[form] + "/" + name,
                                     kPetBattleCellW, kPetBattleCellH, normalTex, flippedTex)) {
            break;
        }
        frames.push_back(normalTex);
        flipped.push_back(flippedTex);
    }
    return !frames.empty();
}

bool loadPetBattleProjectile(SDL_Renderer* renderer, PetBattleAssets& assets, int skill) {
    if (!assets.available || skill < 1 || skill > 4) { return false; }
    const int index = skill - 1;
    if (assets.projectileLoaded[size_t(index)]) { return !assets.projectiles[size_t(index)].empty(); }
    assets.projectileLoaded[size_t(index)] = true;
    auto& frames = assets.projectiles[size_t(index)];
    auto& flipped = assets.projectilesFlipped[size_t(index)];
    frames.reserve(size_t(kPetProjectileFrames[index]));
    flipped.reserve(size_t(kPetProjectileFrames[index]));
    for (int frame = 1; frame <= kPetProjectileFrames[index]; ++frame) {
        char name[32];
        std::snprintf(name, sizeof(name), "%02d.bmp", frame);
        SDL_Texture* normalTex = nullptr;
        SDL_Texture* flippedTex = nullptr;
        if (!loadTexturePairResource(renderer, assets.dir + "/projectiles/" + kPetProjectileNames[index] + "/" + name,
                                     kPetProjectileCellW, kPetProjectileCellH, normalTex, flippedTex)) {
            break;
        }
        frames.push_back(normalTex);
        flipped.push_back(flippedTex);
    }
    return !frames.empty();
}

// --smoke-item accepts the original item class name ("hps", ..., "exps"), a
// gem id (2001-2005) or an equipment id, and spawns one icon beside the hero
// for a deterministic dropped-item screenshot.
bool parseSmokeItem(const char* name, SourceItemKind& kind, int& id) {
    struct Named { const char* name; SourceItemKind kind; };
    static const Named kNames[] = {
        {"hps", SourceItemKind::HealthSmall}, {"hpm", SourceItemKind::HealthMedium},
        {"hpb", SourceItemKind::HealthBig}, {"mps", SourceItemKind::MpSmall},
        {"mpm", SourceItemKind::MpMedium}, {"mpb", SourceItemKind::MpBig},
        {"exps", SourceItemKind::ExpSmall}, {"expm", SourceItemKind::ExpMedium},
        {"expb", SourceItemKind::ExpBig},
    };
    for (const auto& entry : kNames) {
        if (std::strcmp(name, entry.name) == 0) { kind = entry.kind; id = 0; return true; }
    }
    char* end = nullptr;
    const long value = std::strtol(name, &end, 10);
    if (!*name || *end || value <= 0) { return false; }
    for (int gem : kGemIds) {
        if (gem == int(value)) { kind = SourceItemKind::Material; id = gem; return true; }
    }
    if (equipmentDefinition(int(value))) { kind = SourceItemKind::Equipment; id = int(value); return true; }
    return false;
}

// fightMain.gameOver(false) adds overBoard (symbol 541) and stops dealGame.
// The clip is a 40-frame MovieClip: a constant 30% black rectangle from y=26,
// a title that drops in over the first 15 frames and two instruction lines
// with a per-frame shine. export_overboard.py strips the margin and the dim
// rectangle (drawn here as one fill), deduplicates the eight title states and
// keeps all 40 text frames.
constexpr int kOverBoardFrames = 40;
constexpr int kOverBoardTitleStates = 8;

struct OverBoardAssets {
    std::array<SDL_Texture*, kOverBoardTitleStates> titles{};
    std::array<Rect, kOverBoardTitleStates> titleBox{};
    std::array<SDL_Texture*, kOverBoardFrames> text{};
    std::array<int, kOverBoardFrames> titleState{};
    Rect dim{};
    SDL_Color dimColor{0, 0, 0, 76};
    Rect textBox{};
    bool ready = false;
};

struct GameOverState {
    bool active = false;
    bool finished = false;
    int frame = 0;
};

// tipShow.showTip(site 1): the "npt" and "stN" banners share one slot, so a
// new tip deletes the previous clip (delMc1). showTip stops at frame 1 and
// runThis advances one picture per fight frame; a clip is removed once its
// currentFrame reaches totalFrames. runThis runs before role updates, so a
// banner created by this tick's checkNewSkill does not advance until the next
// tick.
struct TipBannerState {
    bool active = false;
    SourceTipKind kind = SourceTipKind::None; // None is the "npt" banner
    int frame = 1;
};
int tipBannerFrames(const TipBannerState& tip) {
    return tip.kind == SourceTipKind::None ? kPetTipTicks : sourceTipData(tip.kind).frames;
}
void showTipBanner(TipBannerState& tip, SourceTipKind kind) {
    if (int(kind) < 0 || int(kind) >= int(SourceTipKind::Count)) { return; }
    tip = {};
    tip.active = true;
    tip.kind = kind;
    tip.frame = 1;
}
// Pictures 1 and 2 fade the banner in, 3 holds, then 2 and 1 play backwards.
int tipBannerPicture(const TipBannerState& tip) {
    if (tip.kind == SourceTipKind::None) {
        if (tip.frame <= 1 || tip.frame >= kPetTipTicks) { return 0; }
        if (tip.frame == 2 || tip.frame == kPetTipTicks - 1) { return 1; }
        return 2;
    }
    const SourceTipData& data = sourceTipData(tip.kind);
    if (tip.frame < 1 || tip.frame > data.frames) { return 0; }
    return data.map[tip.frame - 1] - 1;
}

void destroyOverBoardAssets(OverBoardAssets& board) {
    for (auto*& texture : board.titles) { releaseTexture(texture); }
    for (auto*& texture : board.text) { releaseTexture(texture); }
    board.ready = false;
}

bool loadOverBoardAssets(SDL_Renderer* renderer, const std::string& dir, OverBoardAssets& board) {
    std::string text;
    if (!readTextResource(dir + "/overboard.txt", text)) {
        std::fprintf(stderr, "Unable to read overBoard manifest in %s\n", dir.c_str());
        return false;
    }
    std::istringstream manifest(text);
    std::string line;
    std::string version;
    std::getline(manifest, version);
    if (version != "YONGZHE_OVERBOARD_V1") {
        std::fprintf(stderr, "Unable to read overBoard manifest in %s\n", dir.c_str());
        return false;
    }
    bool ok = true;
    while (std::getline(manifest, line)) {
        std::istringstream tokens(line);
        std::string kind;
        tokens >> kind;
        if (kind == "dim") {
            tokens >> board.dim.x >> board.dim.y >> board.dim.w >> board.dim.h
                   >> board.dimColor.r >> board.dimColor.g >> board.dimColor.b >> board.dimColor.a;
        } else if (kind == "title") {
            int index = 0;
            Rect box;
            std::string file;
            tokens >> index >> box.x >> box.y >> box.w >> box.h >> file;
            if (index < 1 || index > kOverBoardTitleStates) { ok = false; continue; }
            board.titleBox[std::size_t(index - 1)] = box;
            board.titles[std::size_t(index - 1)] = loadEntryTexture(renderer, dir + "/" + file, box.w, box.h);
            ok = ok && board.titles[std::size_t(index - 1)];
        } else if (kind == "text") {
            tokens >> board.textBox.x >> board.textBox.y >> board.textBox.w >> board.textBox.h;
        } else if (kind == "text_frame") {
            int index = 0;
            std::string file;
            tokens >> index >> file;
            if (index < 1 || index > kOverBoardFrames) { ok = false; continue; }
            board.text[std::size_t(index - 1)] =
                loadEntryTexture(renderer, dir + "/" + file, board.textBox.w, board.textBox.h);
            ok = ok && board.text[std::size_t(index - 1)];
        } else if (kind == "title_state") {
            for (int index = 0; index < kOverBoardFrames; ++index) {
                int value = 0;
                tokens >> value;
                if (value < 1 || value > kOverBoardTitleStates) { ok = false; value = 1; }
                board.titleState[std::size_t(index)] = value;
            }
        }
    }
    board.ready = ok;
    return ok;
}

struct BagState {
    bool open = false;
    int mode = 0; // 0 knapsack, 1 weapon enhancement
    int cursor = 0, tab = 0;
    // 双人:当前查看/操作谁的背包(0=P1,1=P2)。背包内容与装备栏完全独立,
    // 单人时恒为 0。
    int owner = 0;
    bool luck = false, wish = false, protect = false;
    std::string notice;
    int noticeTicks = 0;
};

struct HudAssets {
    SDL_Texture* stateBoard = nullptr;
    std::array<SDL_Texture*, 3> bars{};
    SDL_Texture* labels = nullptr;
    SDL_Texture* skillBoard = nullptr;
    SDL_Texture* mageSkillBoard = nullptr;
    // mainrole.initSkillBoard reveals s1/s2/s3 at levels 5/7/15; the full
    // board at level 20 uses skillBoard. Index 0..2 = levels 5/7/15.
    std::array<SDL_Texture*, 3> skillTiers{};
    std::array<SDL_Texture*, 3> mageSkillTiers{};
    std::array<SDL_Texture*, 2> careerBadges{};
    SDL_Texture* enemyBar = nullptr;
    SDL_Texture* combo = nullptr;
    std::array<SDL_Texture*, 10> digits{};
    bool ready = false;
};

void destroyHudAssets(HudAssets& hud) {
    releaseTexture(hud.stateBoard);
    for (auto*& texture : hud.bars) { releaseTexture(texture); }
    releaseTexture(hud.labels);
    releaseTexture(hud.skillBoard);
    releaseTexture(hud.mageSkillBoard);
    for (auto*& texture : hud.skillTiers) { releaseTexture(texture); }
    for (auto*& texture : hud.mageSkillTiers) { releaseTexture(texture); }
    for (auto*& texture : hud.careerBadges) { releaseTexture(texture); }
    releaseTexture(hud.enemyBar);
    releaseTexture(hud.combo);
    for (auto*& texture : hud.digits) { releaseTexture(texture); }
    hud.ready = false;
}

SDL_Texture* loadHudTexture(SDL_Renderer* renderer, const std::string& path, int width, int height) {
    SDL_Surface* image = loadBmpResource(path.c_str());
    SDL_Texture* texture = image && (width <= 0 || image->w == width) && (height <= 0 || image->h == height) ?
        SDL_CreateTextureFromSurface(renderer, image) : nullptr;
    if (image) { SDL_FreeSurface(image); }
    if (texture) { SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND); }
    else { std::fprintf(stderr, "Unable to load HUD asset %s: %s\n", path.c_str(), SDL_GetError()); }
    return texture;
}

// mainrole.initSkillBoard: -1 hides the board below level 5, 0..2 are the
// level 5/7/15 tiers and 3 is the full board from level 20.
int skillBoardTier(int level) {
    if (level < 5) { return -1; }
    if (level >= 20) { return 3; }
    return level >= 15 ? 2 : level >= 7 ? 1 : 0;
}

bool loadHudAssets(SDL_Renderer* renderer, const std::string& dir, HudAssets& hud) {
    hud.stateBoard = loadHudTexture(renderer, dir + "/state-board.bmp", 305, 100);
    hud.bars[0] = loadHudTexture(renderer, dir + "/bar-hp.bmp", 125, 12);
    hud.bars[1] = loadHudTexture(renderer, dir + "/bar-mp.bmp", 125, 12);
    hud.bars[2] = loadHudTexture(renderer, dir + "/bar-exp.bmp", 125, 8);
    hud.labels = loadHudTexture(renderer, dir + "/bar-labels.bmp", 40, 50);
    hud.skillBoard = loadHudTexture(renderer, dir + "/skill-board.bmp", 163, 52);
    // Optional: older slices do not have the mage board; fall back to the
    // warrior board rather than rejecting the whole HUD.
    hud.mageSkillBoard = loadHudTexture(renderer, dir + "/skill-board-2.bmp", 163, 52);
    // Optional level-gated boards; without them the full board is shown.
    static constexpr int kSkillTierLevels[3] = {5, 7, 15};
    for (int tier = 0; tier < 3; ++tier) {
        const std::string suffix = "-" + std::to_string(kSkillTierLevels[tier]) + ".bmp";
        hud.skillTiers[size_t(tier)] = loadOptionalTexture(renderer, dir + "/skill-board" + suffix, 163, 52);
        hud.mageSkillTiers[size_t(tier)] = loadOptionalTexture(renderer, dir + "/skill-board-2" + suffix, 163, 52);
    }
    hud.careerBadges[0] = loadHudTexture(renderer, dir + "/career-warrior.bmp", 37, 33);
    hud.careerBadges[1] = loadHudTexture(renderer, dir + "/career-mage.bmp", 37, 33);
    hud.enemyBar = loadHudTexture(renderer, dir + "/enemy-hp.bmp", 41, 6);
    hud.combo = loadHudTexture(renderer, dir + "/combo.bmp", 197, 53);
    bool ok = hud.stateBoard && hud.bars[0] && hud.bars[1] && hud.bars[2] && hud.labels &&
              hud.skillBoard && hud.enemyBar && hud.combo;
    for (int digit = 0; digit < 10; ++digit) {
        hud.digits[digit] = loadHudTexture(renderer, dir + "/combo-" + std::to_string(digit) + ".bmp", 0, 0);
        ok = ok && hud.digits[digit];
    }
    hud.ready = ok;
    return ok;
}

bool wireEntryButtons(const EntryAssets& entry, const EntryButtonLayout* layouts, EntryButton* buttons, int count) {
    bool ok = true;
    for (int i = 0; i < count; ++i) {
        const auto& texture = entry.art[layouts[i].art];
        buttons[i] = {&texture, layouts[i].dest, layouts[i].hit};
        ok = ok && texture.up && texture.over && texture.down;
    }
    return ok;
}

// Loads every menu page and the three states of every wooden sign. The menu
// renders nothing unless the whole set is present, so a partial export cannot
// silently fall back to a blank title screen.
bool loadEntryAssets(SDL_Renderer* renderer, const std::string& dir, EntryAssets& entry) {
    entry.background = loadEntryTexture(renderer, dir + "/background.bmp", kStageWidth, kStageHeight);
    const std::array<const char*, 3> pageNames{{"menu1.bmp", "menu2.bmp", "menu3.bmp"}};
    const std::array<SDL_Point, 3> pageSizes{{{216, 413}, {211, 197}, {211, 271}}};
    for (std::size_t i = 0; i < pageNames.size(); ++i) {
        entry.pages[i] = loadEntryTexture(renderer, dir + "/" + pageNames[i], pageSizes[i].x, pageSizes[i].y);
        entry.pageDest[i] = {399, 183, pageSizes[i].x, pageSizes[i].y};
    }
    const std::array<const char*, kEntryArtCount> artNames{{
        "onePlayer", "twoPlayer", "setKey", "showHelp", "showMaker", "newGame", "continue", "back"}};
    const std::array<SDL_Point, kEntryArtCount> artSizes{{
        {203, 89}, {210, 80}, {211, 74}, {203, 89}, {210, 81}, {203, 89}, {210, 80}, {211, 74}}};
    for (int i = 0; i < kEntryArtCount; ++i) {
        const std::string base = dir + "/buttons/" + artNames[i];
        auto& button = entry.art[i];
        button.up = loadEntryTexture(renderer, base + "-up.bmp", artSizes[i].x, artSizes[i].y);
        button.over = loadEntryTexture(renderer, base + "-over.bmp", artSizes[i].x, artSizes[i].y);
        button.down = loadEntryTexture(renderer, base + "-down.bmp", artSizes[i].x, artSizes[i].y);
    }
    // Hit rectangles inset the artwork so neighbouring signs never overlap.
    const std::array<EntryButtonLayout, 5> mainLayouts{{
        {kOnePlayer, {400, 224, 203, 89}, {416, 235, 184, 57}},
        {kTwoPlayer, {399, 300, 210, 80}, {414, 310, 190, 51}},
        {kSetKey, {399, 374, 211, 74}, {414, 384, 190, 47}},
        {kShowHelp, {400, 439, 203, 89}, {416, 451, 184, 56}},
        {kShowMaker, {405, 515, 210, 81}, {418, 528, 184, 51}},
    }};
    const std::array<EntryButtonLayout, 2> singleLayouts{{
        {kNewGame, {404, 222, 203, 89}, {414, 235, 184, 57}},
        {kBack, {399, 306, 211, 74}, {412, 316, 188, 47}},
    }};
    const std::array<EntryButtonLayout, 3> twoLayouts{{
        {kNewGame, {400, 222, 203, 89}, {414, 235, 184, 57}},
        {kContinue, {399, 301, 210, 80}, {412, 311, 188, 51}},
        {kBack, {399, 380, 211, 74}, {412, 390, 188, 47}},
    }};
    bool ok = entry.background != nullptr;
    for (auto* page : entry.pages) { ok = ok && page; }
    ok = wireEntryButtons(entry, mainLayouts.data(), entry.mainButtons.data(), 5) && ok;
    ok = wireEntryButtons(entry, singleLayouts.data(), entry.singleButtons.data(), 2) && ok;
    ok = wireEntryButtons(entry, twoLayouts.data(), entry.twoButtons.data(), 3) && ok;
    if (!ok) {
        std::fprintf(stderr, "Entry menu art is incomplete in %s\n", dir.c_str());
        destroyEntryAssets(entry);
        return false;
    }
    // Help pages and the maker board are optional so an older export still
    // runs; Main.helpShow/makerShow report them unavailable in that case.
    for (int i = 0; i < 3; ++i) {
        entry.help[i] = loadOptionalTexture(renderer, dir + "/help" + std::to_string(i + 1) + ".bmp", kStageWidth, kStageHeight);
    }
    entry.maker = loadOptionalTexture(renderer, dir + "/maker.bmp", kStageWidth, kStageHeight);
    entry.overlaysReady = entry.maker != nullptr;
    for (auto* texture : entry.help) { entry.overlaysReady = entry.overlaysReady && texture != nullptr; }
    if (!entry.overlaysReady) {
        std::fprintf(stderr, "Help/maker pages are not exported in %s; those buttons stay unavailable\n", dir.c_str());
        for (auto*& texture : entry.help) { releaseTexture(texture); }
        releaseTexture(entry.maker);
    }
    return true;
}

void drawEntryMenu(SDL_Renderer* renderer, const EntryAssets& entry, int pageIndex, const EntryButton* buttons,
                   int count, int selection, bool pressed, const char* footer, int noticeFrames, const char* notice,
                   const Font& font, bool gamepadMode) {
    SDL_RenderCopy(renderer, entry.background, nullptr, nullptr);
    SDL_RenderCopy(renderer, entry.pages[pageIndex], nullptr, &entry.pageDest[pageIndex]);
    for (int i = 0; i < count; ++i) {
        const auto& button = buttons[i];
        SDL_Texture* texture = i != selection ? button.art->up : pressed ? button.art->down : button.art->over;
        SDL_RenderCopy(renderer, texture, nullptr, &button.dest);
    }
    fill(renderer, {8, 8, 944, 22}, {10, 10, 14, 205});
    if (gamepadMode && font.ready()) {
        font.draw(renderer, footer, 18, 12, white, 13);
    } else {
        text(renderer, 18, 15, footer, 1, white);
    }
    if (noticeFrames > 0 && notice) {
        fill(renderer, {252, 548, 456, 30}, {13, 22, 34, 230});
        text(renderer, 268, 557, notice, 1, gold);
    }
}

// 局域网菜单页(主机/客机)。原版 Flash 没有联机,这里用菜单底图 + 文本行
// 绘制:主机页显示房间状态与端口;客机页列出扫描到的房间。选中行高亮。
void drawLanMenuPage(SDL_Renderer* renderer, const EntryAssets& entry, int artIndex,
                     const EntryMenu& menu, const std::vector<std::pair<NetAddress, LanAdvertiseInfo>>& rooms,
                     const char* status, const Font& font, bool gamepadMode) {
    SDL_RenderCopy(renderer, entry.background, nullptr, nullptr);
    SDL_RenderCopy(renderer, entry.pages[artIndex], nullptr, &entry.pageDest[artIndex]);
    fill(renderer, {8, 8, 944, 22}, {10, 10, 14, 205});
    fill(renderer, {330, 200, 560, 300}, {12, 16, 24, 225});
    color(renderer, {194, 140, 68, 255});
    const SDL_Rect border{330, 200, 560, 300};
    SDL_RenderDrawRect(renderer, &border);
    auto drawText = [&](const char* str, int x, int y, SDL_Color tint, int px) {
        if (font.ready()) { font.draw(renderer, str, x, y, tint, px); }
        else { text(renderer, x, y, str, 1, tint); }
    };
    drawText(menu.page() == EntryPage::LanMenu ? "LOCAL NETWORK"
             : menu.page() == EntryPage::NetMenu ? "INTERNET"
             : menu.page() == EntryPage::NetClient ? "JOIN ROOM"
             : menu.page() == EntryPage::LanRoom ? "WAITING FOR PLAYER" : "LAN ROOMS",
             350, 214, gold, 18);
    int rowY = 252;
    if (menu.page() == EntryPage::LanRoom) {
        // 房间等待页:显示房间信息 + 一行"取消"。整页没有其他可操作项,
        // 连接建立后应用层会把页面切走并进关卡。
        drawText(menu.roomInternet() ? "share your room code with a friend"
                                     : "room open on the local network",
                 366, rowY, SDL_Color{190, 204, 220, 255}, 14);
        if (!menu.roomCode().empty()) {
            const std::string codeLine = std::string("ROOM CODE  ") + menu.roomCode();
            drawText(codeLine.c_str(), 366, rowY + 34, gold, 22);
        }
        drawText("waiting for the other player to join...", 366, rowY + 82,
                 SDL_Color{150, 200, 160, 255}, 14);
        const bool sel = menu.selection() == 0;
        drawText("CANCEL", 366, rowY + 128, sel ? white : SDL_Color{170, 186, 204, 255}, 16);
        if (sel) { drawText(">", 348, rowY + 128, gold, 16); }
    } else if (menu.page() == EntryPage::LanMenu || menu.page() == EntryPage::NetMenu) {
        // 主机页:创建/加入/返回。局域网待客中显示"等客机加入";互联网主机要
        // 等服务器分配房间码后分享给客机。第 0 行使鼠标/触屏"创建"也可用。
        const char* labels[3] = {"CREATE ROOM (HOST)", "JOIN ROOM (CLIENT)", "BACK"};
        for (int i = 0; i < 3; ++i) {
            const bool sel = menu.selection() == i;
            drawText(labels[i], 366, rowY + i * 40, sel ? white : SDL_Color{170, 186, 204, 255}, 16);
            if (sel) { drawText(">", 348, rowY + i * 40, gold, 16); }
        }
    } else if (menu.page() == EntryPage::NetClient) {
        // 互联网客机页:输入房间码 + 连接(第 0 行) / 返回(第 1 行)。
        const char* labels[2] = {"CONNECT  " /* 房间码由 status 显示 */, "BACK"};
        const std::string code = menu.roomCode();
        for (int i = 0; i < 2; ++i) {
            const bool sel = menu.selection() == i;
            const char* text = i == 0
                ? (code.empty() ? "ENTER ROOM CODE..." : code.c_str())
                : labels[1];
            drawText(text, 366, rowY + i * 40, sel ? white : SDL_Color{170, 186, 204, 255}, 16);
            if (sel) { drawText(">", 348, rowY + i * 40, gold, 16); }
        }
    } else {
        // 局域网客机页:房间列表 + "扫描中…" 状态 + 返回。
        const int roomCount = menu.lanRoomCount();
        if (roomCount == 0) {
            drawText("no rooms found yet...", 366, rowY, SDL_Color{150, 164, 180, 255}, 15);
        }
        for (int i = 0; i < roomCount && i < 6; ++i) {
            const bool sel = menu.selection() == i;
            char line[128];
            std::snprintf(line, sizeof(line), "%s  (Lv %u%s)",
                          rooms[std::size_t(i)].second.hostName.c_str(),
                          unsigned(rooms[std::size_t(i)].second.levelId),
                          rooms[std::size_t(i)].second.playerCount >= 2 ? ", FULL" : "");
            drawText(line, 366, rowY + i * 32, sel ? white : SDL_Color{170, 186, 204, 255}, 15);
            if (sel) { drawText(">", 348, rowY + i * 32, gold, 15); }
        }
        const int backY = rowY + 6 * 32 + 8;
        const bool backSel = menu.lanSelectedRoom() < 0;
        drawText("BACK", 366, backY, backSel ? white : SDL_Color{170, 186, 204, 255}, 15);
        if (backSel) { drawText(">", 348, backY, gold, 15); }
    }
    if (status && *status) { drawText(status, 350, 470, gold, 13); }
    const char* footer = gamepadMode ? "D-Pad: Select   A: OK   B: Back"
                                     : "UP/DOWN SELECT  ENTER OK  ESC BACK";
    drawText(footer, 350, 486, muted, 12);
}

// Original help panel with its three-frame helpMC. Prev/next wrap around the
// clip exactly like Main.helpPrev/helpNext; back leaves the panel.
void drawHelpOverlay(SDL_Renderer* renderer, const EntryAssets& entry, const HelpBrowser& help,
                     const Font& font, bool gamepadMode) {
    SDL_RenderCopy(renderer, entry.help[std::size_t(help.page() - 1)], nullptr, nullptr);
    fill(renderer, {8, 8, 944, 22}, {10, 10, 14, 205});
    if (gamepadMode && font.ready()) {
        font.draw(renderer, "帮助页   左/右翻页   B 返回   支持触屏点击按钮", 18, 12, white, 13);
    } else {
        text(renderer, 18, 15, "HELP  LEFT/RIGHT OR A/D TURN PAGE  ESC BACK", 1, white);
    }
    if (font.ready()) {
        const std::string label = "帮助 " + std::to_string(help.page()) + " / 3";
        font.draw(renderer, label.c_str(), 800, 12, white, 15);
    }
}

// Original author/maker board. The original credits are the exported board
// itself; the port author line is drawn below them. The original close button
// sits partly outside the 960 px stage at (918, 38), so the visible corner
// plus ESC/Back closes the page.
void drawMakerOverlay(SDL_Renderer* renderer, const EntryAssets& entry, const Font& font, bool gamepadMode) {
    SDL_RenderCopy(renderer, entry.maker, nullptr, nullptr);
    fill(renderer, {0, 582, kStageWidth, 18}, {26, 16, 8, 215});
    if (font.ready()) {
        const char* hint = gamepadMode
            ? "移植作者：WestTower (GitHub)   原版作者与制作信息保留自原游戏   按 B 或触屏右上角返回"
            : "移植作者：WestTower (GitHub)   原版作者与制作信息保留自原游戏   ESC / 右上角关闭";
        font.draw(renderer, hint, 12, 584, {255, 233, 184, 255}, 12, kStageWidth - 24);
    } else {
        text(renderer, 12, 587, "ORIGINAL CREDITS ABOVE  PORT BY WESTTOWER (GITHUB)  ESC CLOSE", 1, {255, 233, 184, 255});
    }
}

// fightMain adds overBoard above the frozen fight frame. The dim rectangle and
// both text lines come from symbol 541; the title state is deduplicated by the
// exporter. Without exported art the port still freezes the fight and shows a
// plain defeat message, so the flow stays testable.
void drawGameOver(SDL_Renderer* renderer, const OverBoardAssets& board, const GameOverState& state, const Font& font) {
    if (!state.active) { return; }
    const int frame = std::clamp(state.frame, 0, kOverBoardFrames - 1);
    if (board.ready) {
        fill(renderer, board.dim, board.dimColor);
        const int title = board.titleState[std::size_t(frame)] - 1;
        if (title >= 0 && title < kOverBoardTitleStates && board.titles[std::size_t(title)]) {
            const Rect box = board.titleBox[std::size_t(title)];
            const SDL_Rect target{box.x, box.y, box.w, box.h};
            SDL_RenderCopy(renderer, board.titles[std::size_t(title)], nullptr, &target);
        }
        if (board.text[std::size_t(frame)]) {
            const SDL_Rect target{board.textBox.x, board.textBox.y, board.textBox.w, board.textBox.h};
            SDL_RenderCopy(renderer, board.text[std::size_t(frame)], nullptr, &target);
        }
    } else {
        fill(renderer, {0, 26, kStageWidth, 574}, {0, 0, 0, 76});
        if (font.ready()) {
            font.draw(renderer, "失败  当勇士失败时，回到以前的进度继续冒险吧！", 250, 250,
                      {255, 233, 184, 255}, 24);
        }
        text(renderer, 330, 320, "DEFEAT - PRESS ANY KEY TO RETURN", 2, {255, 233, 184, 255});
    }
}

// PatKnapsack: background, slot grid, selection/work markers, Work/Rest
// buttons, the 15-frame preview and the text fields setSpriteInfo updates.
void petSlotCenter(int index, int& x, int& y) {
    x = int(kPetPanelX + kPetGridX + kPetGridStepX * (index % kPetGridColumns));
    y = int(kPetPanelY + kPetGridY + kPetGridStepY * (index / kPetGridColumns));
}

void drawPetPanel(SDL_Renderer* renderer, SDL_Texture* panel, const PetAssets& assets,
                  const PetPanelState& state, const SourceScene* scene, const Font& font) {
    if (panel) {
        const SDL_Rect destination{kPetPanelX, kPetPanelY, 606, 333};
        SDL_RenderCopy(renderer, panel, nullptr, &destination);
    }
    if (!scene) { return; }
    const auto& pets = scene->pets();
    const int selected = state.selected >= 0 && state.selected < int(pets.size()) ? state.selected : -1;
    if (!assets.ready) {
        if (font.ready()) { font.draw(renderer, "宠物面板素材缺失", kPetPanelX + 30, kPetPanelY + 300, {255, 120, 120, 255}, 12); }
        return;
    }
    const auto drawAt = [renderer](SDL_Texture* texture, int x, int y) {
        if (!texture) { return; }
        int w = 0, h = 0;
        SDL_QueryTexture(texture, nullptr, nullptr, &w, &h);
        const SDL_Rect target{x, y, w, h};
        SDL_RenderCopy(renderer, texture, nullptr, &target);
    };
    // mcChose is behind the icon layer; it marks the chosen pet and the
    // mouse-over slot (PatIcon.patOver).
    const int marked = selected >= 0 ? selected : (state.hover >= 0 && state.hover < int(pets.size()) ? state.hover : -1);
    if (marked >= 0) {
        int cx = 0, cy = 0; petSlotCenter(marked, cx, cy);
        drawAt(assets.chose, int(cx + kPetChoseOffsetX), int(cy + kPetChoseOffsetY));
    }
    for (std::size_t i = 0; i < pets.size() && i < std::size_t(kPetGridCapacity); ++i) {
        const int index = petFormIndex(pets[i].id);
        if (index < 0) { continue; }
        int cx = 0, cy = 0; petSlotCenter(int(i), cx, cy);
        drawAt(assets.icons[std::size_t(index)], cx - kPetIconSize / 2, cy - kPetIconSize / 2);
    }
    if (scene->activePet() >= 0 && scene->activePet() < int(pets.size())) {
        int cx = 0, cy = 0; petSlotCenter(scene->activePet(), cx, cy);
        drawAt(assets.workMark, int(cx + kPetWorkMarkOffsetX), int(cy + kPetWorkMarkOffsetY));
    }
    if (selected >= 0) {
        drawAt(selected == scene->activePet() ? assets.rest : assets.work,
               kPetPanelX + kPetWorkButtonX, kPetPanelY + kPetWorkButtonY);
        const Pet& pet = pets[std::size_t(selected)];
        const int index = petFormIndex(pet.id);
        if (index >= 0 && font.ready()) {
            const PetForm& form = petForms()[std::size_t(index)];
            const PetSheetStats stats = petSheetStats(pet.id, pet.level);
            const auto field = [&](const char* value, int x, int y, int size = 12) {
                font.draw(renderer, value, kPetPanelX + x, kPetPanelY + y, {255, 255, 255, 255}, size);
            };
            field(form.name, 81, 45, 13);
            field(std::to_string(pet.level).c_str(), 196, 45);
            const std::string exp = pet.level >= kPetMaxLevel ? "MAX" :
                std::to_string(pet.exp) + "/" + std::to_string(petExpToNextLevel(pet.level));
            field(exp.c_str(), 85, 70);
            const int values[6] = {stats.hp, stats.mp, stats.pAtt, stats.pDef, stats.mAtt, stats.mDef};
            const int rows[6] = {65, 87, 109, 131, 153, 175};
            for (int i = 0; i < 6; ++i) { field(std::to_string(values[i]).c_str(), kPetDetailX, rows[i]); }
            font.draw(renderer, form.info, kPetPanelX + 25, kPetPanelY + kPetInfoY,
                      {235, 235, 235, 255}, 11, 184);
        }
        const int frame = int((SDL_GetTicks() / 42) % kPetPreviewFrames);
        if (index >= 0) {
            SDL_Texture* preview = assets.previews[std::size_t(index)][std::size_t(frame)];
            if (preview) {
                const int w = kPetPreviewSize[index][0], h = kPetPreviewSize[index][1];
                drawAt(preview, int(kPetPanelX + 117.5 - w / 2.0), int(kPetPanelY + 155 - h / 2.0));
            }
        }
    }
    drawAt(assets.close, kPetPanelX + kPetCloseX, kPetPanelY + kPetCloseY);
}

void draw(SDL_Renderer* renderer, const CharacterFrames& characterFrames, const std::array<SDL_Texture*, 16>& enemySheets, const std::array<SDL_Texture*, 16>& enemySheetsFlipped, SDL_Texture* background, SDL_Texture* farBackground, const Battle& battle, const Actor& previous, int previousCamera, double alpha, const PauseState& pause, const Village& village, const std::array<SDL_Texture*, 3>& ui, const std::array<SDL_Texture*, kMapButtonCount>& mapButtons, const MapButtonState& mapButtonState, const std::vector<int>& unlockedMaps, const std::array<SDL_Texture*, 3>& npcPanels, const std::array<SDL_Texture*, 2>& finish, const Progress& progress, bool progressError, const HudAssets& hud, const Font& hudFont, int comboCount, float comboAlpha,
                   const RoleChoiceAssets& choice, int headIcon, const SkillEffectAssets& effects,
                   const LightAssets& lights, const WordAssets& words, const ItemAssets& itemAssets,
                   PetBattleAssets& petBattle, const TipBannerState& petTip,
                   const std::array<BossAssets, kBossIndexMax>& bossAssets, const BossBoardAssets& bossBoard,
                   bool gamepadMode, int mapSelectedId) {
    color(renderer, {17,27,40,255});
    SDL_RenderClear(renderer);
    const Actor& player = battle.player();
    const bool villagePreview = battle.sourceScene() && battle.sourceScene()->level().id() == 0;
    const bool campaign = battle.sourceScene() && battle.sourceScene()->campaign();
    Rect p = player.box;
    p.x = int(previous.box.x + (p.x - previous.box.x) * alpha);
    p.y = int(previous.box.y + (p.y - previous.box.y) * alpha);
    // Campaign camera is driven by 24 Hz logic; interpolate it with the same
    // alpha as the hero so the world scrolls smoothly at the render rate.
    // shakeStage jitters the whole world container, so its offset is applied
    // without interpolation until it restores.
    const SourceScene* source = battle.sourceScene();
    const bool shaking = source && source->shaking();
    const int camera = campaign ?
        (shaking ? source->cameraX() : int(previousCamera + (source->cameraX() - previousCamera) * alpha)) :
        std::clamp(p.x - 380, 0, std::max(0, battle.worldWidth() - kStageWidth)) + (shaking ? source->cameraX() : 0);
    const int cameraY = std::clamp(p.y + p.h - 420, 0, std::max(0, battle.worldHeight() - kStageHeight)) +
                        (shaking ? source->shakeY() : 0);
    if (farBackground) {
        const SDL_Rect source{camera / 5, cameraY / 5, kStageWidth, kStageHeight};
        SDL_RenderCopy(renderer, farBackground, &source, nullptr);
    }
    for (int i = 0; !background && i < 12; ++i) {
        fill(renderer, {i * 180 - camera / 3, 240 + (i % 3) * 35, 100, 300}, {23,39,54,255});
    }
    if (background) {
        const SDL_Rect source{camera, cameraY, kStageWidth, kStageHeight};
        SDL_RenderCopy(renderer, background, &source, nullptr);
    } else if (battle.sourceScene()) {
        const SourceLevel& level = battle.sourceScene()->level();
        for (int row = 0; row < level.height(); ++row) {
            for (int column = camera / 40; column < std::min(level.width(), (camera + kStageWidth) / 40 + 1); ++column) {
                const int kind = level.cell(column, row);
                const Rect tile{column * 40 - camera, row * 40 - cameraY, 40, 40};
                if (kind == 2) { fill(renderer, tile, {36,65,68,255}); }
                if (kind == 1) { fill(renderer, {tile.x, tile.y + 36, 40, 4}, {97,158,139,255}); }
            }
        }
    } else {
        for (const auto& platform : battle.platforms()) {
            Rect r = platform.box;
            r.x -= camera;
            fill(renderer, r, platform.oneWay ? SDL_Color{67,96,105,255} : SDL_Color{36,65,68,255});
            fill(renderer, {r.x, r.y, r.w, 4}, {97,158,139,255});
        }
    }
    if (villagePreview) {
        for (int i = 0; i < 2; ++i) {
            if (!ui[i]) { continue; }
            const SDL_Rect target{i == 0 ? 400 - 32 - camera : 750 - 43 - camera,
                                  (i == 0 ? 640 - 119 : 640 - 99) - cameraY, 80, i == 0 ? 120 : 100};
            SDL_RenderCopy(renderer, ui[i], nullptr, &target);
        }
    }
    if (villagePreview || (campaign && battle.sourceScene()->exitReady())) {
        const LevelDoorCell cell = villagePreview ? LevelDoorCell{30, 15}
            : levelDoorCell(battle.sourceScene()->level().id());
        const int x = cell.x * kCellSize, y = cell.y * kCellSize;
        if (finish[1]) {
            const int frame = int(battle.ticks() % 16);
            const SDL_Rect source{frame % 4 * 102, frame / 4 * 270, 102, 270};
            const SDL_Rect target{x - 31 - camera, y - 214 - cameraY, 102, 270};
            SDL_RenderCopy(renderer, finish[1], &source, &target);
        } else {
            fill(renderer, {x - camera, y - 60 - cameraY, 40, 100}, {85, 54, 35, 220});
            text(renderer, x - camera, y - 85 - cameraY, "EXIT", 2, white);
        }
    }
    // itemLoader sits above the stage and below the role layer. Items spawn at
    // the enemy feet point, which is the icon MovieClip origin; the exported
    // bitmap has that origin at (14.65,25.65). A collected item rises 10 px per
    // tick while item.dealAfterGet subtracts 0.1 alpha and removes it at <=0.2.
    if (source) {
        const int iconOriginX = int(std::lround(kItemIconOriginX));
        const int iconOriginY = int(std::lround(kItemIconOriginY));
        for (const auto& item : source->items()) {
            const int x = item.x - camera - iconOriginX;
            const int y = item.y - cameraY - iconOriginY;
            SDL_Texture* texture = itemAssets.ready ? itemIcon(itemAssets, item) : nullptr;
            if (!texture) {
                fill(renderer, {x + 11, y + 21, 10, 10},
                     {245, 211, 120, Uint8(item.collected ? 90 : 220)});
                continue;
            }
            const int alpha = item.collected ? std::clamp(255 - 26 * item.fadeTicks, 0, 255) : 255;
            SDL_SetTextureAlphaMod(texture, Uint8(alpha));
            const SDL_Rect target{x, y, 32, 32};
            SDL_RenderCopy(renderer, texture, nullptr, &target);
            SDL_SetTextureAlphaMod(texture, 255);
        }
    }
    const auto drawEnemy = [&](const Actor& body, const SourceActor* targetActor, int kind, int maxHp, int special) {
        if (body.hp <= 0 && (!targetActor || targetActor->action != SourceAction::Dead)) { return; }
        Rect enemy = body.box;
        enemy.x -= camera; enemy.y -= cameraY;
        SDL_Texture* enemySheet = special == 0 && kind >= 1 && kind <= 15 ? enemySheets[std::size_t(kind)] : nullptr;
        SDL_Texture* enemyFlipped = special == 0 && kind >= 1 && kind <= 15 ? enemySheetsFlipped[std::size_t(kind)] : nullptr;
        bool drawn = false;
        if (kind >= kBigRoleBase && kind < kSpecialRoleBase && targetActor) {
            // bigroleN.loadPic("bN"): each exported cell is trimmed and carries
            // its offset from the loader's feet point; use pre-flipped texture.
            const BossAssets& boss = bossAssets[std::size_t(kind - kBigRoleBase)];
            // Flash gotoAndStop clamps requests beyond totalFrames: b8's
            // script asks for pictures 19..23 but the supplied movie has 18.
            const int index = boss.frames.empty() ? -1 :
                std::clamp(targetActor->spriteFrame, 0, int(boss.frames.size()) - 1);
            if (boss.ready && index >= 0) {
                const SDL_Rect& cell = boss.bounds[std::size_t(index)];
                const int feetX = enemy.x + enemy.w / 2;
                const int left = body.facing < 0 ? -(cell.x + cell.w) : cell.x;
                const SDL_Rect destination{feetX + left, enemy.y + enemy.h + cell.y, cell.w, cell.h};
                SDL_Texture* tex = body.facing < 0 ? boss.framesFlipped[std::size_t(index)] : boss.frames[std::size_t(index)];
                SDL_RenderCopy(renderer, tex, nullptr, &destination);
                drawn = true;
            }
        }
        if (special != 0 && targetActor) {
            // specialrole1/2/3 loadPic pet1_2/pet2_2/pet3_2 and run their own
            // dealPic, whose picture numbers are the stage-two pet frames.
            const int formIndex = special * 3 - 2;
            if (loadPetBattleForm(renderer, petBattle, formIndex)) {
                const auto& form = petBattleForm(special == 1 ? 10102 : special == 2 ? 10202 : 10302);
                const PetFrameTrack& track = targetActor->action == SourceAction::Walk ? form.walk :
                    targetActor->action == SourceAction::Jump ? form.jump :
                    targetActor->action == SourceAction::Attack1 ? form.attack1 :
                    targetActor->action == SourceAction::Attack2 ? form.attack2 :
                    targetActor->action == SourceAction::Hurt ? form.hurt :
                    targetActor->action == SourceAction::Dead ? form.dead :
                    form.wait.count > 0 ? form.wait : form.walk;
                const int frame = petFrameAt(track, targetActor->displayPhase);
                const auto& frames = body.facing < 0 ? petBattle.formsFlipped[size_t(formIndex)] : petBattle.forms[size_t(formIndex)];
                const int index = frame - 1;
                SDL_Texture* sprite = index >= 0 && size_t(index) < frames.size() ? frames[size_t(index)] : nullptr;
                if (sprite) {
                    const SDL_Rect destination{enemy.x + enemy.w / 2 - kPetBattleOriginX,
                                               enemy.y + enemy.h - kPetBattleOriginY,
                                               kPetBattleCellW, kPetBattleCellH};
                    SDL_RenderCopy(renderer, sprite, nullptr, &destination);
                    drawn = true;
                }
            }
        }
        if (!drawn && enemySheet && targetActor) {
            int frame = targetActor->displayPhase / 4 % 4;
            if (targetActor->action == SourceAction::Hurt) { frame = targetActor->displayPhase >= 4 ? 9 : 8; }
            else if (targetActor->action == SourceAction::Walk) { frame = 4 + targetActor->displayPhase / 2 % 4; }
            else if (targetActor->action == SourceAction::Attack1) { frame = targetActor->displayPhase >= (kind == 3 ? 6 : 10) ? 16 : 15; }
            else if (targetActor->action == SourceAction::Dead) { frame = 10 + std::min(4, targetActor->displayPhase / 2); }
            const SDL_Rect source{frame % 4 * 320, frame / 4 * 240, 320, 240};
            const SDL_Rect destination{enemy.x + enemy.w / 2 - 160, enemy.y + enemy.h - 160, 320, 240};
            SDL_Texture* sheetTex = body.facing < 0 && enemyFlipped ? enemyFlipped : enemySheet;
            SDL_RenderCopy(renderer, sheetTex, &source, &destination);
        } else if (!drawn) { fill(renderer, enemy, {207,110,94,255}); }
        if (hud.ready && hud.enemyBar && body.hp > 0 && kind != 4) {
            const int width = std::max(1, 41 * body.hp / std::max(1, maxHp));
            const SDL_Rect target{enemy.x + enemy.w / 2 - 20, enemy.y + enemy.h - 80, width, 6};
            SDL_RenderCopy(renderer, hud.enemyBar, nullptr, &target);
        } else if (kind != 4) {
            fill(renderer, {enemy.x, enemy.y - 12, enemy.w * body.hp / maxHp, 4}, {242,170,110,255});
        }
        if (!enemySheet && !drawn) { fill(renderer, {enemy.x + 6, enemy.y + 9, 5, 5}, white); }
    };
    if (campaign) {
        for (const auto& enemy : battle.sourceScene()->enemies()) { drawEnemy(enemy.actor.body, &enemy.actor, enemy.kind, enemy.maxHp, enemy.special); }
    } else if (battle.enemy().hp > 0) { drawEnemy(battle.enemy(), battle.sourceScene() ? &battle.sourceScene()->target() : nullptr, 1, battle.enemyMaxHp(), 0); }
    // fightMain.dealBossBar: bossStaBoard at ui (330,20); hpBar.x moves from 0
    // to -300 inside the 300x10 clip as thisCurHp drains. The bar bitmap is the
    // rightmost slice that remains visible.
    if (source) {
        const SourceEnemy* boss = source->bossEnemy();
        if (boss && boss->actor.body.hp > 0 && boss->maxHp > 0 && bossBoard.ready) {
            const SDL_Rect board{330, 20, 306, 19};
            SDL_RenderCopy(renderer, bossBoard.base, nullptr, &board);
            const int width = std::max(0, boss->actor.body.hp * 300 / boss->maxHp);
            if (width > 0) {
                const SDL_Rect barSource{300 - width, 0, width, 10};
                const SDL_Rect bar{330 + 3 + 300 - width, 20 + 7, width, 10};
                SDL_RenderCopy(renderer, bossBoard.bar, &barSource, &bar);
            }
        } else if (boss && boss->actor.body.hp > 0 && boss->maxHp > 0) {
            fill(renderer, {330, 20, 306, 19}, {13,22,34,230});
            fill(renderer, {333, 27, std::max(1, boss->actor.body.hp * 300 / boss->maxHp), 10}, {196,54,54,255});
        }
    }
    p.x -= camera; p.y -= cameraY;
    const SDL_Color playerColor = player.hp <= 0 ? muted :
        player.invulnerableTicks > 0 && battle.ticks() % 2 == 0 ? white : blue;
    // mainrole2 skill1 hides the caster until skill phase 14; the dead branch
    // hides the role loader and plays deadMc through the light dealer.
    const bool casterHidden = battle.sourceScene() &&
        ((battle.sourceScene()->mage() && battle.sourceScene()->hero().action == SourceAction::Skill1 &&
          battle.sourceScene()->hero().displayPhase < 14) ||
         battle.sourceScene()->hero().action == SourceAction::Dead);
    if (characterFrames.ready && !casterHidden) {
        int index = player.state == ActorState::Run ? 4 + int(battle.ticks() / 2 % 4) :
                    player.state == ActorState::Jump || player.state == ActorState::Fall ? 8 :
                    player.state == ActorState::Attack ? (player.attackTicks > 6 ? 12 : 13) : int(battle.ticks() / 4 % 4);
        if (battle.sourceScene()) { index = battle.sourceScene()->hero().spriteFrame; }
        index = std::clamp(index, 0, CharacterFrames::kCount - 1);
        const int anchorX = p.x + p.w / 2;
        const SDL_Rect target{anchorX + (player.facing > 0 ? -125 : 125 - 282), p.y + p.h - 161,
                              CharacterFrames::kCellW, CharacterFrames::kCellH};
        SDL_Texture* frameTex = player.facing > 0 ? characterFrames.normal[size_t(index)] : characterFrames.flipped[size_t(index)];
        SDL_RenderCopy(renderer, frameTex, nullptr, &target);
    } else if (!casterHidden) {
        fill(renderer, p, playerColor);
        fill(renderer, {p.x + (player.facing > 0 ? 22 : 5), p.y + 9, 5, 5}, {17,27,40,255});
    }
    // 本地双人:P2 采用战士贴图(characterFrames 的战士帧)或矩形占位,画在
    // P2 的世界坐标处;贴图面向随 facing。P2 隐藏时(死亡)不绘制。
    if (source && source->coop()) {
        const SourceActor& p2 = source->hero2();
        if (p2.body.hp > 0) {
            const int p2x = p2.body.box.x - camera;
            const int p2y = p2.body.box.y - cameraY;
            const SDL_Color p2Color = p2.body.invulnerableTicks > 0 && battle.ticks() % 2 == 0
                ? white : SDL_Color{120, 200, 120, 255}; // 绿色调区分 P2
            if (characterFrames.ready) {
                const int idx = std::clamp(p2.spriteFrame, 0, CharacterFrames::kCount - 1);
                const int anchorX = p2x + p2.body.box.w / 2;
                const SDL_Rect target{anchorX + (p2.body.facing > 0 ? -125 : 125 - 282),
                                      p2y + p2.body.box.h - 161,
                                      CharacterFrames::kCellW, CharacterFrames::kCellH};
                SDL_Texture* frameTex = p2.body.facing > 0
                    ? characterFrames.normal[size_t(idx)] : characterFrames.flipped[size_t(idx)];
                SDL_RenderCopy(renderer, frameTex, nullptr, &target);
                // P2 上方标记 "P2",与宠物名牌一致的位置。
                if (hudFont.ready()) {
                    char tag[4] = "P2";
                    hudFont.draw(renderer, tag, p2x + p2.body.box.w / 2 - 8, p2y - 18, p2Color, 12);
                }
            } else {
                fill(renderer, {p2x, p2y, p2.body.box.w, p2.body.box.h}, p2Color);
            }
        }
    }
    // petRoleLoader sits above mainRoleLoader. The pet sprite is a root-timeline
    // picture selected by petrole.dealPic; its feet anchor is the loader point.
    const SourcePet* battlePet = source && source->battlePet().active ? &source->battlePet() : nullptr;
    if (battlePet) {
        const int petX = int(battlePet->x - battlePet->vx * (1.0 - alpha)) - camera;
        const int petY = int(battlePet->y - battlePet->vy * (1.0 - alpha)) - cameraY;
        SDL_Texture* frame = nullptr;
        if (loadPetBattleForm(renderer, petBattle, battlePet->formIndex)) {
            const auto& frames = battlePet->facing < 0
                ? petBattle.formsFlipped[size_t(battlePet->formIndex)]
                : petBattle.forms[size_t(battlePet->formIndex)];
            const int index = battlePet->spriteFrame - 1;
            if (index >= 0 && size_t(index) < frames.size()) { frame = frames[size_t(index)]; }
        }
        if (frame) {
            const SDL_Rect target{petX - kPetBattleOriginX, petY - kPetBattleOriginY,
                                  kPetBattleCellW, kPetBattleCellH};
            SDL_RenderCopy(renderer, frame, nullptr, &target);
        } else {
            fill(renderer, {petX - 15, petY - 70, 30, 70}, {150, 120, 210, 255});
        }
        // petrole adds peticon as a loader child at y=-70; its timeline frame
        // is the pet's own name tag (1..9 in form order).
        loadPetBattleExtras(renderer, petBattle);
        if (battlePet->formIndex >= 0 && size_t(battlePet->formIndex) < petBattle.peticons.size() &&
            petBattle.peticons[size_t(battlePet->formIndex)]) {
            SDL_Texture* peticon = petBattle.peticons[size_t(battlePet->formIndex)];
            const SDL_Rect icon{petX - kPetPeticonW / 2, petY - 70 - kPetPeticonH / 2,
                                kPetPeticonW, kPetPeticonH};
            SDL_RenderCopy(renderer, peticon, nullptr, &icon);
        }
    }
    if (battle.sourceScene()) {
        for (const auto& projectile : battle.sourceScene()->projectiles()) {
            // The projectile advances 10 px per 24 Hz tick (tar orbs 20 px);
            // render it between ticks with the same alpha as the hero.
            const int drawX = projectile.x - int(projectile.vx * (1.0 - alpha));
            const int drawY = projectile.y - int(projectile.vy * (1.0 - alpha));
            if (projectile.skill == 5 || projectile.skill == 6) {
                // boss attack2 projectiles: skill 5 is bigrole1's s1mc (line),
                // skill 6 is bigrole2's s2mc (aimed tarline). Each sprite keeps
                // its own trimmed cells and registration point.
                const BossAssets& boss = bossAssets[projectile.skill == 5 ? 1u : 2u];
                if (!boss.ready || boss.shots.empty()) { continue; }
                const int index = projectile.frame % int(boss.shots.size());
                const SDL_Rect& cell = boss.shotBounds[size_t(index)];
                const int left = projectile.facing < 0 ? -(cell.x + cell.w) : cell.x;
                const SDL_Rect target{drawX + left - camera, drawY + cell.y - cameraY, cell.w, cell.h};
                SDL_Texture* shot = projectile.facing < 0 ? boss.shotsFlipped[size_t(index)] : boss.shots[size_t(index)];
                SDL_RenderCopy(renderer, shot, nullptr, &target);
                continue;
            }
            if (projectile.skill != 0) {
                // lineskill.addSkill: p1mc..p4mc use their own sprite tables and
                // spawn at the pet's loader point plus the recorded offset.
                if (!loadPetBattleProjectile(renderer, petBattle, projectile.skill)) { continue; }
                const auto& frames = projectile.facing < 0
                    ? petBattle.projectilesFlipped[size_t(projectile.skill - 1)]
                    : petBattle.projectiles[size_t(projectile.skill - 1)];
                SDL_Texture* sprite = frames[size_t(projectile.frame % int(frames.size()))];
                const SDL_Rect target{drawX - kPetProjectileOriginX - camera,
                                      drawY - kPetProjectileOriginY - cameraY,
                                      kPetProjectileCellW, kPetProjectileCellH};
                SDL_RenderCopy(renderer, sprite, nullptr, &target);
                continue;
            }
            const bool tar = projectile.kind == 1;
            const bool flipOrb = !tar && projectile.facing < 0;
            SDL_Texture* orb = effects.ready
                ? (flipOrb ? effects.ms1Flipped[projectile.frame % 6] : effects.ms1[projectile.frame % 6])
                : nullptr;
            if (!orb) { continue; }
            const SDL_Rect target{drawX - camera - 60, drawY - cameraY - 25, 120, 50};
            if (tar && projectile.rotation != 0) {
                SDL_RenderCopyEx(renderer, orb, nullptr, &target, double(projectile.rotation), nullptr, SDL_FLIP_NONE);
            } else {
                SDL_RenderCopy(renderer, orb, nullptr, &target);
            }
        }
        // lightLoader sits above the role and item layers. Hero attack lights
        // are children of the role clip; world lights keep their spawn anchor.
        const auto drawLight = [&](const SourceLight& light, int anchorX, int anchorY, int facing) {
            if (!lights.ready || light.kind == SourceLightKind::None) { return; }
            const auto& data = sourceLightFrameData(light.kind);
            if (data.frames <= 0 || !data.map) { return; }
            const int frame = std::clamp(light.frame, 0, data.frames - 1);
            const int unique = data.map[frame] - 1;
            const auto& set = lights.sets[size_t(light.kind)];
            if (unique < 0 || size_t(unique) >= set.frames.size()) { return; }
            const bool flip = facing < 0;
            SDL_Texture* texture = flip ? set.flipped[size_t(unique)] : set.frames[size_t(unique)];
            if (!texture) { return; }
            const int originX = int(std::lround(data.originX));
            const int originY = int(std::lround(data.originY));
            const SDL_Rect target{anchorX - (flip ? data.width - originX : originX), anchorY - originY,
                                  data.width, data.height};
            SDL_RenderCopy(renderer, texture, nullptr, &target);
        };
        drawLight(battle.sourceScene()->heroLight(), p.x + p.w / 2, p.y + p.h,
                  battle.sourceScene()->hero().body.facing);
        // allrole.addSpecialLight attaches to the loader, so it follows the role
        // like the attack light but replaces only itself.
        drawLight(battle.sourceScene()->hero().specialLight, p.x + p.w / 2, p.y + p.h,
                  battle.sourceScene()->hero().body.facing);
        if (battlePet) {
            drawLight(battlePet->specialLight,
                      int(battlePet->x - battlePet->vx * (1.0 - alpha)) - camera,
                      int(battlePet->y - battlePet->vy * (1.0 - alpha)) - cameraY,
                      battlePet->facing);
        }
        for (const auto& enemy : battle.sourceScene()->enemies()) {
            const Rect& box = enemy.actor.body.box;
            drawLight(enemy.actor.specialLight, box.x + box.w / 2 - camera,
                      box.y + box.h - cameraY, enemy.actor.body.facing);
        }
        for (const auto& light : battle.sourceScene()->lights()) {
            drawLight(light, light.x - camera, light.y - cameraY, light.facing);
        }
        // hitShowLoader sits above lightLoader; wordcell draws the damage
        // digits with the first one at scale 1.2 and the rest 20 px apart.
        if (words.ready) {
            for (const auto& word : battle.sourceScene()->hitWords()) {
                const auto& style = words.digits[size_t(word.style)];
                const int baseX = word.x - camera;
                const int baseY = word.y - cameraY;
                int divisor = 1;
                for (int index = 1; index < word.digits; ++index) { divisor *= 10; }
                int rest = word.value;
                for (int index = 0; index < word.digits; ++index) {
                    const int digit = divisor > 0 ? (rest / divisor) % 10 : rest;
                    rest = divisor > 0 ? rest % divisor : 0;
                    divisor = std::max(1, divisor / 10);
                    SDL_Texture* texture = style[size_t(std::clamp(digit, 0, 9))];
                    if (!texture) { continue; }
                    const auto& cell = kSourceWordDigits[int(word.style)][std::clamp(digit, 0, 9)];
                    const bool first = index == 0;
                    const float scale = first ? 1.2f : 1.0f;
                    const float x = float(baseX) + (first ? 0.0f : float(index * 20 + 10));
                    const float y = float(baseY) + (first ? -10.0f : float(word.jitter[size_t(index)]));
                    const SDL_Rect target{int(std::lround(x - cell.originX * scale)),
                                          int(std::lround(y - cell.originY * scale)),
                                          int(std::lround(cell.width * scale)),
                                          int(std::lround(cell.height * scale))};
                    SDL_RenderCopy(renderer, texture, nullptr, &target);
                }
            }
        }
    }
    // The gameplay hit box is collision data, never debug art in the original.
    if (battle.sourceScene() && hud.ready) {
        const int boardX = 10, boardY = 10;
        const int maxHp = std::max(1, battle.playerMaxHp());
        const int level = battle.sourceScene()->growth().level();
        const int experience = battle.sourceScene()->growth().experience();
        const int needed = std::max(1, battle.sourceScene()->growth().experienceNeeded());
        const int maxMp = battle.sourceScene()->maxMp();
        const int mp = battle.sourceScene()->hero().mp;
        const SDL_Rect boardTarget{boardX, boardY, 305, 100};
        SDL_RenderCopy(renderer, hud.stateBoard, nullptr, &boardTarget);
        // stateBoard1 embeds the default male headMC. mainrole.as replaces it
        // with roleImage (+4 for female), drawn scaleX=-1 at local (21, 9).
        if (headIcon >= 0 && headIcon < int(choice.iconsFlipped.size()) && choice.iconsFlipped[headIcon]) {
            const SDL_Rect head{boardX + 21, boardY + 9, 60, 60};
            SDL_RenderCopy(renderer, choice.iconsFlipped[headIcon], nullptr, &head);
        }
        // weaponShow sits above the head at board-local (4, 51): 战 or 法.
        SDL_Texture* careerBadge = hud.careerBadges[battle.mage() ? 1 : 0];
        if (careerBadge) {
            const SDL_Rect badge{boardX + 4, boardY + 51, 37, 33};
            SDL_RenderCopy(renderer, careerBadge, nullptr, &badge);
        }
        const auto drawBar = [&](int index, int value, int maximum, int y) {
            const double ratio = std::clamp(double(value) / double(std::max(1, maximum)), 0.0, 1.0);
            const int width = std::max(0, int(125.0 * ratio));
            if (width > 0) {
                const SDL_Rect target{boardX + 84, boardY + y, width, index == 2 ? 8 : 12};
                SDL_RenderCopy(renderer, hud.bars[index], nullptr, &target);
            }
        };
        drawBar(0, player.hp, maxHp, 18);
        drawBar(1, mp, maxMp, 34);
        drawBar(2, experience, needed, 51);
        const SDL_Rect labelTarget{boardX + 80, boardY + 14, 40, 50};
        SDL_RenderCopy(renderer, hud.labels, nullptr, &labelTarget);
        const auto centered = [&](const std::string& value, int centerX, int y, int pixelHeight, SDL_Color tint) {
            if (hudFont.ready()) {
                const int width = hudFont.textWidth(value.c_str(), pixelHeight);
                hudFont.draw(renderer, value.c_str(), centerX - width / 2 + 1, y + 1, {18, 14, 10, 210}, pixelHeight);
                hudFont.draw(renderer, value.c_str(), centerX - width / 2, y, tint, pixelHeight);
            } else {
                text(renderer, centerX - int(value.size()) * 3, y, value.c_str(), 1, tint);
            }
        };
        char hpText[32], mpText[32], expText[32], levelText[16];
        std::snprintf(hpText, sizeof(hpText), "%d/%d", player.hp, maxHp);
        std::snprintf(mpText, sizeof(mpText), "%d/%d", mp, maxMp);
        std::snprintf(expText, sizeof(expText), "%d/%d", experience, needed);
        std::snprintf(levelText, sizeof(levelText), "%d", level);
        centered(hpText, boardX + 147, boardY + 17, 11, white);
        centered(mpText, boardX + 147, boardY + 33, 11, white);
        centered(expText, boardX + 147, boardY + 50, 10, white);
        centered(levelText, boardX + 38, boardY + 71, 13, white);

        // mainrole.initSkillBoard: no board below level 5, then s1/s2/s3/s4
        // appear at levels 5/7/15/20. Each tier is the original sprite with the
        // locked slot sprites removed.
        const int skillTier = skillBoardTier(level);
        if (skillTier >= 0) {
            SDL_Texture* skillBoard = nullptr;
            const bool mageBoard = battle.mage() && hud.mageSkillBoard;
            if (skillTier < 3) {
                skillBoard = mageBoard ? hud.mageSkillTiers[size_t(skillTier)] : hud.skillTiers[size_t(skillTier)];
            }
            if (!skillBoard) { skillBoard = mageBoard ? hud.mageSkillBoard : hud.skillBoard; }
            if (skillBoard) {
                const SDL_Rect skillTarget{65, 70, 163, 52};
                SDL_RenderCopy(renderer, skillBoard, nullptr, &skillTarget);
            }
        }
        if (comboCount > 1 && comboAlpha > 0.02f) {
            const Uint8 alpha = Uint8(std::clamp(comboAlpha, 0.0f, 1.0f) * 255.0f);
            SDL_SetTextureAlphaMod(hud.combo, alpha);
            const SDL_Rect comboTarget{770, 150, 197, 53};
            SDL_RenderCopy(renderer, hud.combo, nullptr, &comboTarget);
            SDL_SetTextureAlphaMod(hud.combo, 255);
            const std::string value = std::to_string(comboCount);
            for (std::size_t i = 0; i < value.size(); ++i) {
                SDL_Texture* digit = hud.digits[value[i] - '0'];
                if (!digit) { continue; }
                int width = 0, height = 0;
                SDL_QueryTexture(digit, nullptr, nullptr, &width, &height);
                const int centerX = 770 + 60 + int(i) * 30;
                const SDL_Rect target{centerX - width / 2, 105 - height / 2, width, height};
                SDL_SetTextureAlphaMod(digit, alpha);
                SDL_RenderCopy(renderer, digit, nullptr, &target);
                SDL_SetTextureAlphaMod(digit, 255);
            }
        }
        if (villagePreview && (progress.level1Cleared || progressError)) {
            text(renderer, 620, 12, progressError ? "SAVE ERROR" : "LEVEL 1 SAVED", 1, progressError ? SDL_Color{245,100,100,255} : white);
        }
        // petrole.initMySb: petStaBoard1 is a uiLoader child at (-30,500). Its
        // bars scale from the left; the text wards sit over the bar frames.
        if (battlePet) {
            loadPetBattleExtras(renderer, petBattle);
            if (petBattle.board) {
                const SDL_Rect board{kPetBoardX, kPetBoardY, kPetBoardWidth, kPetBoardHeight};
                SDL_RenderCopy(renderer, petBattle.board, nullptr, &board);
            }
            const auto petBar = [&](int index, int value, int maximum) {
                SDL_Texture* bar = petBattle.bars[size_t(index)];
                if (!bar) { return; }
                const double ratio = std::clamp(double(value) / double(std::max(1, maximum)), 0.0, 1.0);
                const int width = std::max(0, int(kPetBarWidth[index] * ratio));
                if (width <= 0) { return; }
                SDL_Rect source{0, 0, width, kPetBarHeight};
                const SDL_Rect target{kPetBoardX + kPetBarX[index], kPetBoardY + kPetBarY[index],
                                      width, kPetBarHeight};
                SDL_RenderCopy(renderer, bar, &source, &target);
            };
            petBar(0, battlePet->hp, battlePet->maxHp);
            petBar(1, battlePet->mp, battlePet->maxMp);
            const int petNeeded = std::max(1, petExpToNextLevel(battlePet->record.level));
            petBar(2, battlePet->record.level >= kPetMaxLevel ? petNeeded : battlePet->record.exp, petNeeded);
            if (battlePet->formIndex >= 0 && size_t(battlePet->formIndex) < petBattle.heads.size() &&
                petBattle.heads[size_t(battlePet->formIndex)]) {
                SDL_Texture* head = petBattle.heads[size_t(battlePet->formIndex)];
                const SDL_Rect target{22 - kPetHeadSize / 2, 550 - kPetHeadSize / 2, kPetHeadSize, kPetHeadSize};
                SDL_RenderCopy(renderer, head, nullptr, &target);
            }
            if (hudFont.ready()) {
                char lvText[16], hpText[32], mpText[32], expText[48];
                std::snprintf(lvText, sizeof(lvText), "%d", battlePet->record.level);
                std::snprintf(hpText, sizeof(hpText), "%d/%d", battlePet->hp, battlePet->maxHp);
                std::snprintf(mpText, sizeof(mpText), "%d/%d", battlePet->mp, battlePet->maxMp);
                if (battlePet->record.level >= kPetMaxLevel) {
                    std::snprintf(expText, sizeof(expText), "MAX");
                } else {
                    std::snprintf(expText, sizeof(expText), "%d/%d", battlePet->record.exp, petNeeded);
                }
                const SDL_Color petText{30, 30, 30, 255};
                hudFont.draw(renderer, lvText, kPetBoardX + kPetLvTextX, kPetBoardY + kPetLvTextY, petText, 10);
                hudFont.draw(renderer, hpText, kPetBoardX + kPetHpTextX, kPetBoardY + kPetHpTextY, petText, 10);
                hudFont.draw(renderer, mpText, kPetBoardX + kPetMpTextX, kPetBoardY + kPetMpTextY, petText, 10);
                hudFont.draw(renderer, expText, kPetBoardX + kPetExpTextX, kPetBoardY + kPetExpTextY, petText, 10);
            }
        }
        // 双人:P2 的顶部状态面板。复用 P1 的 stateBoard 底图,画在右侧
        // (boardX=645),显示 P2 的 HP/等级/经验。P2 是纯战士(无 MP/技能条),
        // 职业徽章固定显示战士。
        if (source && source->coop() && source->hero2().body.hp > 0) {
            const SourceScene* coopScene = source;
            const SourceActor& p2 = coopScene->hero2();
            const HeroGrowth& g2 = coopScene->growth2();
            const int p2X = 645, p2Y = 10;
            const SDL_Rect p2Board{p2X, p2Y, 305, 100};
            SDL_RenderCopy(renderer, hud.stateBoard, nullptr, &p2Board);
            // P2 的职业徽章:战士(索引 0)。
            SDL_Texture* p2Badge = hud.careerBadges[0];
            if (p2Badge) {
                const SDL_Rect badge{p2X + 4, p2Y + 51, 37, 33};
                SDL_RenderCopy(renderer, p2Badge, nullptr, &badge);
            }
            const int p2MaxHp = std::max(1, g2.maxHp());
            const auto p2Bar = [&](int index, int value, int maximum, int y) {
                const double ratio = std::clamp(double(value) / double(std::max(1, maximum)), 0.0, 1.0);
                const int width = std::max(0, int(125.0 * ratio));
                if (width > 0) {
                    const SDL_Rect target{p2X + 84, p2Y + y, width, index == 2 ? 8 : 12};
                    SDL_RenderCopy(renderer, hud.bars[index], nullptr, &target);
                }
            };
            p2Bar(0, p2.body.hp, p2MaxHp, 18);
            p2Bar(2, g2.experience(), std::max(1, g2.experienceNeeded()), 51);
            const SDL_Rect p2Label{p2X + 80, p2Y + 14, 40, 50};
            SDL_RenderCopy(renderer, hud.labels, nullptr, &p2Label);
            if (hudFont.ready()) {
                char p2Hp[32], p2Exp[32], p2Level[16];
                std::snprintf(p2Hp, sizeof(p2Hp), "%d/%d", p2.body.hp, p2MaxHp);
                std::snprintf(p2Exp, sizeof(p2Exp), "%d/%d", g2.experience(),
                              std::max(1, g2.experienceNeeded()));
                std::snprintf(p2Level, sizeof(p2Level), "%d", g2.level());
                const int w1 = hudFont.textWidth(p2Hp, 11);
                hudFont.draw(renderer, p2Hp, p2X + 147 - w1 / 2 + 1, p2Y + 18, {18, 14, 10, 210}, 11);
                hudFont.draw(renderer, p2Hp, p2X + 147 - w1 / 2, p2Y + 17, white, 11);
                const int w2 = hudFont.textWidth(p2Exp, 10);
                hudFont.draw(renderer, p2Exp, p2X + 147 - w2 / 2 + 1, p2Y + 51, {18, 14, 10, 210}, 10);
                hudFont.draw(renderer, p2Exp, p2X + 147 - w2 / 2, p2Y + 50, white, 10);
                const int w3 = hudFont.textWidth(p2Level, 13);
                hudFont.draw(renderer, p2Level, p2X + 38 - w3 / 2 + 1, p2Y + 72, {18, 14, 10, 210}, 13);
                hudFont.draw(renderer, p2Level, p2X + 38 - w3 / 2, p2Y + 71, white, 13);
            }
        }
    } else {
        fill(renderer, {0, 0, 960, 108}, {13,22,34,255});
        text(renderer, 28, 20, "YONGZHE NATIVE", 3, white);
        text(renderer, 28, 52, characterFrames.ready ? "SOURCE CHARACTER PREVIEW   PROTOTYPE RULES" : "ENGINE PROTOTYPE   ORIGINAL ART PENDING", 2, muted);
        fill(renderer, {28, 80, 220, 9}, {45,58,73,255});
        fill(renderer, {28, 80, 220 * player.hp / battle.playerMaxHp(), 9}, blue);
        char status[128];
        std::snprintf(status, sizeof(status), "HP %d   STATE %s   TICK %u", player.hp, stateName(player.state), battle.ticks());
        text(renderer, 280, 80, status, 2, white);
        text(renderer, 28, 558, "AD MOVE  K SPACE JUMP  J ATTACK  P PAUSE  R RESET  ESC EXIT", 2, white);
        text(renderer, 28, 580, "PAD STICK MOVE  A JUMP  X ATTACK  START PAUSE  BACK EXIT", 2, muted);
    }
    // tipShow is a fightMain child, so the "npt"/"stN" banner stays above the HUD.
    if (petTip.active) {
        SDL_Texture* frame = nullptr;
        if (petTip.kind == SourceTipKind::None) {
            loadPetBattleExtras(renderer, petBattle);
            frame = petBattle.tipFrames[size_t(tipBannerPicture(petTip))];
        } else if (loadTipSet(renderer, petBattle, petTip.kind)) {
            frame = petBattle.tipSets[size_t(int(petTip.kind))][size_t(tipBannerPicture(petTip))];
        }
        if (frame) {
            const SDL_Rect target{kPetTipX, kPetTipY, kPetTipWidth, kPetTipHeight};
            SDL_RenderCopy(renderer, frame, nullptr, &target);
        }
    }
    if (villagePreview && village.view() != VillageView::World) {
        if (village.view() == VillageView::Map) {
            // bigmapdealer.initBigMap: map art first, then only the btnN
            // layers whose id is in gameActorDate.mapArray.
            if (ui[2]) { SDL_RenderCopy(renderer, ui[2], nullptr, nullptr); }
            for (std::size_t i = 0; i < mapButtons.size(); ++i) {
                if (hasMapId(unlockedMaps, int(i) + 1) && mapButtons[i]) {
                    const bool isSel = gamepadMode && int(i) + 1 == mapSelectedId;
                    SDL_SetTextureAlphaMod(mapButtons[i], Uint8(isSel ? 255 : mapButtonAlpha(mapButtonState.frame[i])));
                    SDL_RenderCopy(renderer, mapButtons[i], nullptr, nullptr);
                    SDL_SetTextureAlphaMod(mapButtons[i], 255);
                }
            }
            fill(renderer, {100, 488, 760, 75}, {13,22,34,230});
            if (gamepadMode && hudFont.ready()) {
                std::string mapLine = mapSelectedId > 0
                    ? ("已选关卡: 第 " + std::to_string(mapSelectedId) + " 关   十字键/摇杆 选关   A 进入关卡")
                    : "暂无可进入关卡";
                hudFont.draw(renderer, mapLine.c_str(), 116, 498, gold, 14);
                hudFont.draw(renderer, "B 返回村庄   也可直接触屏点击地图关卡图标或点此返回", 116, 526, white, 12);
                fill(renderer, {764, 502, 82, 34}, {48, 72, 98, 240});
                hudFont.draw(renderer, "返回村庄", 775, 511, gold, 13);
            } else {
                text(renderer, 104, 500, "1 UPPER MAP  ENTER LEVEL 1", 2, white);
                if (hasMapId(unlockedMaps, 2)) {
                    text(renderer, 104, 526, "2 LOWER MAP  ENTER LEVEL 2   ESC BACK", 2, muted);
                } else {
                    text(renderer, 104, 526, "CLEAR LEVEL 1 TO UNLOCK THE LOWER MAP   ESC BACK", 2, muted);
                }
            }
        } else if (village.view() == VillageView::Equipment) {
            // The dynamic pet window is drawn by drawPetPanel after the main
            // scene so its markers and preview stay above the HUD.
            SDL_Texture* panel = npcPanels[village.equipmentHelp() ? 2 : 1];
            if (panel) {
                const SDL_Rect destination{150, 150, 671, 390};
                SDL_RenderCopy(renderer, panel, nullptr, &destination);
                text(renderer, 178, 160, "EQUIPMENT", 1, white);
                text(renderer, 177, 214, "WEAPON", 1, white); text(renderer, 242, 214, "ARMOR", 1, white); text(renderer, 305, 214, "GEM", 1, white);
                fill(renderer, {175 + village.equipmentTab() * 64, 232, 54, 2}, blue);
                text(renderer, 474, 326, "0", 1, white);
                if (gamepadMode && hudFont.ready()) {
                    fill(renderer, {160, 508, 650, 24}, {13, 22, 34, 225});
                    hudFont.draw(renderer, "L/R/十字键 切换分页   X 帮助说明   A/B 关闭   支持触屏点击", 172, 513, gold, 12);
                }
            } else {
                fill(renderer, {150, 150, 660, 300}, {13,22,34,245});
                text(renderer, 185, 180, "EQUIPMENT", 3, white);
                text(renderer, 185, 235, "EMPTY INITIAL INVENTORY", 2, muted);
            }
        }
    }
    if (campaign && battle.sourceScene()->cleared() && !battle.sourceScene()->exitReady() && finish[0]) {
        const int frame = std::clamp(battle.sourceScene()->winFrames() - 1, 0, 79);
        const SDL_Rect source{frame % 8 * 500, frame / 8 * 205, 500, 205};
        const SDL_Rect target{262, 98, 500, 205};
        SDL_RenderCopy(renderer, finish[0], &source, &target);
    }
    // fightMain.gameOver(false) replaces this board with overBoard; the dead
    // hero no longer shows a placeholder here.
    if (pause.paused() || (campaign ? battle.sourceScene()->cleared() && !battle.sourceScene()->exitReady() && !finish[0] : !villagePreview && battle.enemy().hp <= 0)) {
        fill(renderer, {255, 232, 450, 108}, {13,22,34,235});
        text(renderer, 280, 248, pause.paused() ? "PAUSED" : "ENEMY CLEARED", 3, white);
        text(renderer, 280, 282, pause.paused() ? (!pause.focused ? "CLICK WINDOW TO CONTINUE" : "P ENTER OR CLICK TO RESUME") :
             campaign && player.hp > 0 ? "GO TO EXIT AFTER THE CELEBRATION" : "R OR PAD Y TO RESET", 2, muted);
        if (pause.paused()) {
            fill(renderer, {280, 306, 200, 26}, {42, 68, 92, 240});
            if (hudFont.ready()) {
                hudFont.draw(renderer, gamepadMode ? "系统设置与存档 (+ / 触屏)" : "系统设置与存档 (TAB / 点击)", 290, 311, gold, 13);
            } else {
                text(renderer, 290, 313, "SETTINGS", 2, gold);
            }
        }
    }
}

std::string equipmentStatLine(const EquipStats& stats) {
    std::ostringstream out;
    const std::array<const char*, 6> names{{"物攻", "魔攻", "物防", "魔防", "生命", "魔法"}};
    for (int i = 0; i < 6; ++i) {
        if (stats.values[size_t(i)] != 0) { out << names[size_t(i)] << '+' << stats.values[size_t(i)] << ' '; }
    }
    return out.str();
}

std::string equipmentLabel(const Equipment& item) {
    const auto* definition = equipmentDefinition(item.id);
    const bool weapon = definition && ((item.id > 100 && item.id < 300) || (item.id > 500 && item.id < 700));
    std::ostringstream out;
    out << (weapon ? "武器" : "装备") << ' ' << item.id << "  Lv" << item.enhance;
    return out.str();
}

const char* materialName(int id) {
    switch (id) {
        case 2001: return "强化石(1-4)";
        case 2002: return "强化石(5-9)";
        case 2003: return "幸运宝石";
        case 2004: return "保护宝石";
        case 2005: return "祝福宝石";
        default: return "材料";
    }
}

void drawBag(SDL_Renderer* renderer, const BagAssets& assets, const BagState& bag,
             const SourceScene& scene, const Font& font, bool gamepadMode) {
    if (!assets.ready) { return; }
    // 双人:背包页按 bag.owner 显示 P1/P2 各自的背包与装备栏。
    const int bagOwner = bag.owner == 1 && scene.coop() ? 1 : 0;
    const auto& inventory = scene.inventory(bagOwner);
    const HeroGrowth& bagGrowth = bagOwner == 1 ? scene.growth2() : scene.growth();
    const SourceActor& bagActor = bagOwner == 1 ? scene.hero2() : scene.hero();
    const auto blit = [&](SDL_Texture* texture, int x, int y, int w, int h) {
        if (!texture) { return; }
        const SDL_Rect target{x, y, w, h};
        SDL_RenderCopy(renderer, texture, nullptr, &target);
    };
    if (bag.mode == 0) {
        const int ox = 172, oy = 100;
        blit(assets.panel, ox, oy, 616, 400);
        // Cover the authoring placeholder name and stat text with the live
        // values, keeping the original panel chrome.
        fill(renderer, {ox + 10, oy + 40, 336, 30}, {13,22,34,232});
        std::ostringstream heroLine;
        heroLine << (bagOwner == 1 ? "P2 " : "") << "Lv" << bagGrowth.level() << "  HP " << bagActor.body.hp << '/'
                 << bagGrowth.maxHp() << "  MP " << bagActor.mp << '/' << bagGrowth.maxMp();
        font.draw(renderer, heroLine.str().c_str(), ox + 16, oy + 46, white, 12);
        font.draw(renderer, gamepadMode
                  ? (bagOwner == 1 ? "B关闭 L/R切页 A装备 X强化 Y换人" : "B关闭 L/R切页 A装备 X强化 Y换人")
                  : (bagOwner == 1 ? "B关闭 TAB切换 ENTER装备 E强化 Q换人" : "B关闭 TAB切换 ENTER装备 E强化 Q换人"),
                  ox + 180, oy + 46, muted, 10);
        fill(renderer, {ox + 12, oy + 238, 336, 128}, {13,22,34,232});
        font.draw(renderer, "已装备", ox + 18, oy + 246, gold, 13);
        int line = 0;
        for (const auto& item : scene.equipment(bagOwner)) {
            SDL_Texture* icon = bagEquipmentIcon(assets, item.id);
            blit(icon, ox + 18, oy + 268 + line * 40, 32, 32);
            font.draw(renderer, equipmentLabel(item).c_str(), ox + 56, oy + 270 + line * 40, white, 12);
            const std::string stats = equipmentStatLine(equipmentStats({item}));
            font.draw(renderer, stats.c_str(), ox + 56, oy + 286 + line * 40, muted, 10);
            ++line;
        }
        if (bag.tab == 0) {
            font.draw(renderer, bagOwner == 1 ? "P2 背包装备" : "背包装备", ox + 372, oy + 42, gold, 13);
            const int first = std::max(0, bag.cursor - 5);
            for (int row = 0; row < 6; ++row) {
                const int index = first + row;
                if (index >= int(inventory.size())) { break; }
                const int y = oy + 70 + row * 40;
                if (index == bag.cursor) { fill(renderer, {ox + 366, y - 4, 232, 38}, {58, 96, 120, 190}); }
                const auto& item = inventory[size_t(index)];
                SDL_Texture* icon = bagEquipmentIcon(assets, item.id);
                blit(icon, ox + 370, y, 32, 32);
                font.draw(renderer, equipmentLabel(item).c_str(), ox + 408, y + 2, white, 12);
                const std::string stats = equipmentStatLine(equipmentStats({item}));
                font.draw(renderer, stats.c_str(), ox + 408, y + 17, muted, 10);
            }
            if (inventory.empty()) { font.draw(renderer, "背包为空", ox + 408, oy + 82, muted, 13); }
        } else {
            font.draw(renderer, "材料 / 宝石", ox + 372, oy + 42, gold, 13);
            int row = 0;
            for (int id : kGemIds) {
                const int y = oy + 70 + row * 42;
                SDL_Texture* icon = bagGemIcon(assets, id);
                blit(icon, ox + 370, y, 32, 32);
                std::ostringstream textValue;
                textValue << materialName(id) << "  x" << scene.materialCount(id);
                font.draw(renderer, textValue.str().c_str(), ox + 408, y + 8, white, 12);
                ++row;
            }
        }
        if (bag.noticeTicks > 0 && !bag.notice.empty()) {
            font.draw(renderer, bag.notice.c_str(), ox + 20, oy + 366, gold, 13);
        }
        return;
    }

    const int ox = 141, oy = 102;
    blit(assets.enhance, ox, oy, 677, 396);
    // The exported panel keeps authoring placeholders; cover the dynamic
    // regions before drawing live item and rate text.
    fill(renderer, {ox + 14, oy + 26, 270, 30}, {13,22,34,255});
    fill(renderer, {ox + 14, oy + 58, 270, 76}, {13,22,34,255});
    fill(renderer, {ox + 292, oy + 24, 362, 320}, {13,22,34,255});
    font.draw(renderer, bagOwner == 1 ? "P2 武器强化" : "武器强化", ox + 22, oy + 30, gold, 14);
    if (bag.cursor < 0 || bag.cursor >= int(inventory.size())) {
        font.draw(renderer, "没有可强化的装备", ox + 22, oy + 64, muted, 13);
        font.draw(renderer, "ESC 返回", ox + 22, oy + 360, white, 12);
        return;
    }
    const auto& item = inventory[size_t(bag.cursor)];
    SDL_Texture* icon = bagEquipmentIcon(assets, item.id);
    blit(icon, ox + 24, oy + 62, 32, 32);
    font.draw(renderer, equipmentLabel(item).c_str(), ox + 64, oy + 64, white, 13);
    const std::string stats = equipmentStatLine(equipmentStats({item}));
    font.draw(renderer, stats.c_str(), ox + 24, oy + 104, muted, 11);

    const int matchingId = equipmentGemKind(item.id);
    const int matching = scene.materialCount(matchingId);
    const int use = std::min(3, matching);
    const EnhanceCheck check = equipmentEnhanceCheck(item, use, false, bag.luck);
    std::ostringstream rate;
    rate << "成功率: " << check.rate << "%   使用强化石: " << use << '/' << matching;
    font.draw(renderer, rate.str().c_str(), ox + 300, oy + 64, check.rate > 0 ? gold : muted, 14);
    std::ostringstream wrong;
    wrong << "对应强化石 #" << matchingId << " x" << matching;
    font.draw(renderer, wrong.str().c_str(), ox + 300, oy + 88, muted, 12);
    font.draw(renderer, "1 幸运宝石(+20%)", ox + 300, oy + 126, bag.luck ? gold : muted, 12);
    font.draw(renderer, "2 祝福宝石(失败保装备)", ox + 300, oy + 150, bag.wish ? gold : muted, 12);
    font.draw(renderer, "3 保护宝石(失败保宝石)", ox + 300, oy + 174, bag.protect ? gold : muted, 12);
    std::ostringstream counts;
    counts << "持有: 幸运x" << scene.materialCount(2003) << "  祝福x" << scene.materialCount(2005)
           << "  保护x" << scene.materialCount(2004);
    font.draw(renderer, counts.str().c_str(), ox + 300, oy + 198, muted, 11);
    font.draw(renderer, gamepadMode ? "X 开始强化   Y 幸运  L 祝福  R 保护   A/B 返回"
                                    : "ENTER 开始强化   ESC 返回   1/2/3 切换宝石",
              ox + 24, oy + 340, white, 12);
    if (bag.noticeTicks > 0 && !bag.notice.empty()) {
        font.draw(renderer, bag.notice.c_str(), ox + 24, oy + 366, gold, 13);
    }
}

/**
 * 将手柄键码格式化为可读名称。
 * @param code 手柄键码（0..14 为按钮，100/101 为 ZL/ZR 扳机）。
 * @return 对应的中文/按键标签。
 */
const char* padCodeLabel(int code) {
    switch (code) {
        case padcode::kButtonA: return "A";
        case padcode::kButtonB: return "B";
        case padcode::kButtonX: return "X";
        case padcode::kButtonY: return "Y";
        case padcode::kButtonBack: return "Select (-)";
        case padcode::kButtonStart: return "Start (+)";
        case padcode::kButtonLeftStick: return "L3 (左摇杆按)";
        case padcode::kButtonRightStick: return "R3 (右摇杆按)";
        case padcode::kButtonLeftShoulder: return "L";
        case padcode::kButtonRightShoulder: return "R";
        case padcode::kButtonDpadUp: return "十字上";
        case padcode::kButtonDpadDown: return "十字下";
        case padcode::kButtonDpadLeft: return "十字左";
        case padcode::kButtonDpadRight: return "十字右";
        case padcode::kTriggerLeft: return "ZL";
        case padcode::kTriggerRight: return "ZR";
        default: return "未绑定";
    }
}

/**
 * 将动作的键盘绑定格式化为可读名称。
 * @param binding 目标绑定。
 * @return 显示文本（含主/副键）。
 */
std::string keyBindingLabel(const ActionBinding& binding) {
    if (binding.key <= 0 && binding.altKey <= 0) { return "未绑定"; }
    auto nameOf = [](int scancode) -> std::string {
        const char* raw = SDL_GetScancodeName(SDL_Scancode(scancode));
        return raw && *raw ? std::string(raw) : ("Key#" + std::to_string(scancode));
    };
    if (binding.key > 0 && binding.altKey > 0) {
        return nameOf(binding.key) + " / " + nameOf(binding.altKey);
    }
    return nameOf(binding.key > 0 ? binding.key : binding.altKey);
}

/**
 * 查询控制器当前是否按下指定手柄键码（支持按钮与 ZL/ZR 模拟扳机）。
 * @param controller 已打开的手柄。
 * @param code 手柄键码。
 * @return 处于按下状态返回 true。
 */
bool isPadBindingActive(SDL_GameController* controller, int code) {
    if (!controller || !isValidPadCode(code)) { return false; }
    if (code == padcode::kTriggerLeft) {
        return SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 16000;
    }
    if (code == padcode::kTriggerRight) {
        return SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 16000;
    }
    return SDL_GameControllerGetButton(controller, SDL_GameControllerButton(code)) != 0;
}

/**
 * 根据当前界面语言返回对应文本（默认简体中文）。
 */
inline const char* trText(AppLanguage lang, const char* zh, const char* en) {
    return lang == AppLanguage::EnUs ? en : zh;
}

/**
 * 返回按键映射动作在当前语言下的显示名称。
 */
inline const char* actionLabel(int index, AppLanguage lang) {
    static constexpr const char* kEnLabels[InputMapping::kActionCount] = {
        "Move Left", "Move Right", "Up / Interact", "Down / Ladder",
        "Jump", "Attack", "Skill", "Quick Skill 1",
        "Quick Skill 2", "Quick Skill 3", "Quick Skill 4",
        "Bag / Enhance", "Pause / Settings", "Reset Scene", "Mute Audio"
    };
    if (lang == AppLanguage::EnUs && index >= 0 && index < InputMapping::kActionCount) {
        return kEnLabels[index];
    }
    if (index >= 0 && index < InputMapping::kActionCount) {
        return actionMetaTable()[size_t(index)].label;
    }
    return "";
}

/**
 * 按键映射设置界面状态（按当前输入设备优先显示手柄或键盘）。
 */
struct KeyMapUiState {
    static constexpr int kPanelX = 90;
    static constexpr int kPanelY = 36;
    static constexpr int kPanelW = 780;
    static constexpr int kPanelH = 528;
    static constexpr int kTabY = kPanelY + 44;
    static constexpr int kTabH = 26;
    static constexpr int kTabPadX = kPanelX + 24;
    static constexpr int kTabKeyX = kPanelX + 204;
    static constexpr int kTabW = 168;
    static constexpr int kRowTop = kPanelY + 78;
    static constexpr int kRowH = 24;
    static constexpr int kValColX = kPanelX + 320;
    static constexpr int kValColW = 416;
    static constexpr int kFooterY = kPanelY + 464;
    static constexpr int kFooterRowReset = InputMapping::kActionCount;
    static constexpr int kFooterRowClose = InputMapping::kActionCount + 1;
    static constexpr int kTotalRows = InputMapping::kActionCount + 2;

    bool open = false;
    int row = 0;
    int column = 1; // 0 = 键盘, 1 = 手柄
    bool showGamepad = true;
    bool capturing = false;
    std::string status;
    bool prevZl = false;
    bool prevZr = false;
};

/**
 * 绘制键盘与手柄自由映射设置面板；默认高亮并仅展示当前激活设备页签。
 * @param renderer 目标渲染器。
 * @param mapping 当前映射表。
 * @param ui 面板交互状态。
 * @param font 界面字体。
 * @param lang 当前语言。
 */
void drawKeyMapOverlay(SDL_Renderer* renderer, const InputMapping& mapping,
                       const KeyMapUiState& ui, const Font& font, AppLanguage lang) {
    if (!ui.open) { return; }
    fill(renderer, {0, 0, kStageWidth, kStageHeight}, {8, 12, 18, 175});
    fill(renderer, {KeyMapUiState::kPanelX, KeyMapUiState::kPanelY, KeyMapUiState::kPanelW, KeyMapUiState::kPanelH},
         {22, 28, 38, 248});
    color(renderer, {168, 124, 62, 255});
    const SDL_Rect border{KeyMapUiState::kPanelX, KeyMapUiState::kPanelY, KeyMapUiState::kPanelW, KeyMapUiState::kPanelH};
    SDL_RenderDrawRect(renderer, &border);

    auto drawText = [&](const char* str, int x, int y, SDL_Color tint, int px) {
        if (font.ready()) { font.draw(renderer, str, x, y, tint, px); }
        else { text(renderer, x, y + 2, str, 1, tint); }
    };

    const char* title = ui.showGamepad
        ? trText(lang, "按键设置 · 手柄键位映射 (Switch / 手柄模式)", "Controls · Gamepad Mapping")
        : trText(lang, "按键设置 · 键盘键位映射 (键盘模式)", "Controls · Keyboard Mapping");
    drawText(title, KeyMapUiState::kPanelX + 24, KeyMapUiState::kPanelY + 12, gold, 17);

    // 顶部设备切换选项卡：允许玩家自由查看或编辑手柄 / 键盘页。
    fill(renderer, {KeyMapUiState::kTabPadX, KeyMapUiState::kTabY, KeyMapUiState::kTabW, KeyMapUiState::kTabH},
         ui.showGamepad ? SDL_Color{68, 102, 138, 245} : SDL_Color{34, 44, 58, 220});
    drawText(trText(lang, "手柄 (Gamepad)", "Gamepad"), KeyMapUiState::kTabPadX + 22, KeyMapUiState::kTabY + 5,
             ui.showGamepad ? gold : muted, 13);

    fill(renderer, {KeyMapUiState::kTabKeyX, KeyMapUiState::kTabY, KeyMapUiState::kTabW, KeyMapUiState::kTabH},
         !ui.showGamepad ? SDL_Color{68, 102, 138, 245} : SDL_Color{34, 44, 58, 220});
    drawText(trText(lang, "键盘 (Keyboard)", "Keyboard"), KeyMapUiState::kTabKeyX + 22, KeyMapUiState::kTabY + 5,
             !ui.showGamepad ? gold : muted, 13);

    drawText(trText(lang, "L/R 或 Tab 切换设备", "L/R or Tab: Switch"),
             KeyMapUiState::kPanelX + 540, KeyMapUiState::kTabY + 6, muted, 12);
    fill(renderer, {KeyMapUiState::kPanelX + 20, KeyMapUiState::kPanelY + 73, KeyMapUiState::kPanelW - 40, 1},
         {78, 98, 122, 255});

    const auto& meta = actionMetaTable();
    const int activeCol = ui.showGamepad ? 1 : 0;
    for (int i = 0; i < InputMapping::kActionCount; ++i) {
        const int y = KeyMapUiState::kRowTop + i * KeyMapUiState::kRowH;
        const bool selectedRow = ui.row == i;
        if (selectedRow) {
            fill(renderer, {KeyMapUiState::kPanelX + 20, y, KeyMapUiState::kPanelW - 40, KeyMapUiState::kRowH - 2},
                 {42, 58, 78, 215});
        }
        const auto& b = mapping.binding(meta[size_t(i)].action);
        drawText(actionLabel(i, lang), KeyMapUiState::kPanelX + 28, y + 4,
                 selectedRow ? white : SDL_Color{200, 212, 224, 255}, 13);

        const bool isCap = selectedRow && ui.capturing;
        fill(renderer, {KeyMapUiState::kValColX, y + 1, KeyMapUiState::kValColW, KeyMapUiState::kRowH - 4},
             isCap ? SDL_Color{132, 86, 28, 240} : selectedRow ? SDL_Color{56, 98, 132, 240} : SDL_Color{32, 42, 54, 220});
        const std::string val = isCap
            ? (activeCol == 0
                   ? trText(lang, "请按下键盘按键 (ESC 取消)", "Press keyboard key (ESC cancels)")
                   : trText(lang, "请按下手柄按键 / ZL / ZR...", "Press gamepad button / ZL / ZR..."))
            : (activeCol == 0 ? keyBindingLabel(b) : std::string(padCodeLabel(b.pad)));
        drawText(val.c_str(), KeyMapUiState::kValColX + 14, y + 4,
                 isCap ? gold : selectedRow ? white : SDL_Color{185, 200, 215, 255}, 12);
    }

    const int btnClearX = KeyMapUiState::kPanelX + 24;
    const int btnResetX = KeyMapUiState::kPanelX + 210;
    const int btnCloseX = KeyMapUiState::kPanelX + 400;
    fill(renderer, {btnClearX, KeyMapUiState::kFooterY, 160, 28}, {52, 44, 48, 235});
    drawText(trText(lang, "清除绑定 (退格/X)", "Clear (Del/X)"), btnClearX + 14, KeyMapUiState::kFooterY + 6, white, 12);

    const bool selReset = ui.row == KeyMapUiState::kFooterRowReset;
    fill(renderer, {btnResetX, KeyMapUiState::kFooterY, 160, 28},
         selReset ? SDL_Color{76, 112, 146, 250} : SDL_Color{40, 56, 72, 235});
    drawText(trText(lang, "恢复默认", "Reset Defaults"), btnResetX + 38, KeyMapUiState::kFooterY + 6, selReset ? gold : white, 13);

    const bool selClose = ui.row == KeyMapUiState::kFooterRowClose;
    fill(renderer, {btnCloseX, KeyMapUiState::kFooterY, 160, 28},
         selClose ? SDL_Color{76, 112, 146, 250} : SDL_Color{40, 56, 72, 235});
    drawText(trText(lang, "保存并返回", "Save & Back"), btnCloseX + 36, KeyMapUiState::kFooterY + 6, selClose ? gold : white, 13);

    if (!ui.status.empty()) {
        drawText(ui.status.c_str(), KeyMapUiState::kPanelX + 580, KeyMapUiState::kFooterY + 6, gold, 12);
    }
    drawText(trText(lang,
                    "上下/摇杆: 选择   A/Enter: 修改   L/R/Tab: 切换手柄/键盘   X/退格: 清除   B/ESC: 返回",
                    "Up/Down: Select   A/Enter: Bind   L/R/Tab: Device   X/Del: Clear   B/ESC: Back"),
             KeyMapUiState::kPanelX + 24, KeyMapUiState::kPanelY + 498, muted, 12);
}

/**
 * 关闭按键映射面板并保存配置。
 */
void closeKeyMapOverlay(const char* saveBase, const InputMapping& mapping,
                        KeyMapUiState& ui, EntryOverlay& entryOverlay) {
    if (saveBase) { saveKeymap(saveBase, mapping); }
    ui = {};
    if (entryOverlay == EntryOverlay::KeyMap) { entryOverlay = EntryOverlay::None; }
}

/**
 * 恢复默认按键映射并持久化保存。
 */
void commitKeyMapReset(const char* saveBase, InputMapping& mapping, KeyMapUiState& ui, AppLanguage lang) {
    mapping.resetDefaults();
    if (saveBase) { saveKeymap(saveBase, mapping); }
    ui.capturing = false;
    ui.status = trText(lang, "已恢复默认", "Defaults restored");
}

/**
 * 清除当前选中单元格的键盘或手柄绑定并保存。
 */
void clearCurrentKeyMapCell(const char* saveBase, InputMapping& mapping, KeyMapUiState& ui, AppLanguage lang) {
    if (ui.row < 0 || ui.row >= InputMapping::kActionCount) { return; }
    const BindAction action = actionMetaTable()[size_t(ui.row)].action;
    if (!ui.showGamepad) { mapping.clearKey(action); }
    else { mapping.clearPad(action); }
    if (saveBase) { saveKeymap(saveBase, mapping); }
    ui.status = trText(lang, "已清除绑定", "Binding cleared");
}

/**
 * 打开按键映射设置面板；按当前活跃输入方式自动切换到手柄或键盘页，并同步扳机状态。
 */
void openKeyMapOverlay(SDL_GameController* controller, KeyMapUiState& ui, bool preferGamepad) {
    ui = {};
    ui.open = true;
    ui.showGamepad = preferGamepad;
    ui.column = preferGamepad ? 1 : 0;
    if (controller) {
        ui.prevZl = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 16000;
        ui.prevZr = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 16000;
    }
}

/**
 * 处理按键映射面板激活或确认当前选中项。
 */
void activateKeyMapSelection(SDL_GameController* controller, const char* saveBase,
                             InputMapping& mapping, KeyMapUiState& ui, EntryOverlay& entryOverlay,
                             AppLanguage lang) {
    ui.column = ui.showGamepad ? 1 : 0;
    if (ui.row < InputMapping::kActionCount) {
        ui.capturing = true;
        ui.status = ui.showGamepad
            ? trText(lang, "等待手柄按键...", "Waiting pad input...")
            : trText(lang, "等待键盘按键...", "Waiting key input...");
        if (controller) {
            ui.prevZl = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 16000;
            ui.prevZr = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 16000;
        }
    } else if (ui.row == KeyMapUiState::kFooterRowReset) {
        commitKeyMapReset(saveBase, mapping, ui, lang);
    } else {
        closeKeyMapOverlay(saveBase, mapping, ui, entryOverlay);
    }
}

/**
 * 处理按键映射面板中的键盘按下事件。
 */
void handleKeyMapKeyDown(int scancode, SDL_GameController* controller, const char* saveBase,
                         InputMapping& mapping, KeyMapUiState& ui, EntryOverlay& entryOverlay,
                         AppLanguage lang) {
    if (ui.capturing) {
        if (scancode == SDL_SCANCODE_ESCAPE) {
            ui.capturing = false;
            ui.status = trText(lang, "已取消", "Cancelled");
            return;
        }
        if (!ui.showGamepad && scancode > 0 && scancode < SDL_NUM_SCANCODES) {
            mapping.bindKey(actionMetaTable()[size_t(ui.row)].action, scancode);
            if (saveBase) { saveKeymap(saveBase, mapping); }
            ui.capturing = false;
            ui.status = trText(lang, "已保存键盘绑定", "Key bound");
        }
        return;
    }
    if (scancode == SDL_SCANCODE_UP || scancode == SDL_SCANCODE_W) {
        ui.row = (ui.row + KeyMapUiState::kTotalRows - 1) % KeyMapUiState::kTotalRows;
    } else if (scancode == SDL_SCANCODE_DOWN || scancode == SDL_SCANCODE_S) {
        ui.row = (ui.row + 1) % KeyMapUiState::kTotalRows;
    } else if (scancode == SDL_SCANCODE_LEFT || scancode == SDL_SCANCODE_A ||
               scancode == SDL_SCANCODE_RIGHT || scancode == SDL_SCANCODE_D ||
               scancode == SDL_SCANCODE_TAB) {
        ui.showGamepad = !ui.showGamepad;
        ui.column = ui.showGamepad ? 1 : 0;
    } else if (scancode == SDL_SCANCODE_BACKSPACE || scancode == SDL_SCANCODE_DELETE) {
        clearCurrentKeyMapCell(saveBase, mapping, ui, lang);
    } else if (scancode == SDL_SCANCODE_RETURN || scancode == SDL_SCANCODE_SPACE) {
        activateKeyMapSelection(controller, saveBase, mapping, ui, entryOverlay, lang);
    } else if (scancode == SDL_SCANCODE_ESCAPE) {
        closeKeyMapOverlay(saveBase, mapping, ui, entryOverlay);
    }
}

/**
 * 处理按键映射面板中的手柄键码事件（含 ZL/ZR 扳机）。
 */
void handleKeyMapPadCode(int code, SDL_GameController* controller, const char* saveBase,
                         InputMapping& mapping, KeyMapUiState& ui, EntryOverlay& entryOverlay,
                         AppLanguage lang) {
    if (ui.capturing) {
        if (!ui.showGamepad && code == SDL_CONTROLLER_BUTTON_B) {
            ui.capturing = false;
            ui.status = trText(lang, "已取消", "Cancelled");
            return;
        }
        if (ui.showGamepad && isValidPadCode(code)) {
            mapping.bindPad(actionMetaTable()[size_t(ui.row)].action, code);
            if (saveBase) { saveKeymap(saveBase, mapping); }
            ui.capturing = false;
            ui.status = trText(lang, "已保存手柄绑定", "Pad bound");
        }
        return;
    }
    if (code == SDL_CONTROLLER_BUTTON_DPAD_UP) {
        ui.row = (ui.row + KeyMapUiState::kTotalRows - 1) % KeyMapUiState::kTotalRows;
    } else if (code == SDL_CONTROLLER_BUTTON_DPAD_DOWN) {
        ui.row = (ui.row + 1) % KeyMapUiState::kTotalRows;
    } else if (code == SDL_CONTROLLER_BUTTON_DPAD_LEFT || code == SDL_CONTROLLER_BUTTON_DPAD_RIGHT ||
               code == SDL_CONTROLLER_BUTTON_LEFTSHOULDER || code == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) {
        ui.showGamepad = !ui.showGamepad;
        ui.column = ui.showGamepad ? 1 : 0;
    } else if (code == SDL_CONTROLLER_BUTTON_X) {
        clearCurrentKeyMapCell(saveBase, mapping, ui, lang);
    } else if (code == SDL_CONTROLLER_BUTTON_A) {
        activateKeyMapSelection(controller, saveBase, mapping, ui, entryOverlay, lang);
    } else if (code == SDL_CONTROLLER_BUTTON_B || code == SDL_CONTROLLER_BUTTON_START ||
               code == SDL_CONTROLLER_BUTTON_BACK) {
        closeKeyMapOverlay(saveBase, mapping, ui, entryOverlay);
    }
}

/**
 * 处理按键映射面板的鼠标与触屏点击。
 */
void handleKeyMapMouseDown(float x, float y, SDL_GameController* controller, const char* saveBase,
                           InputMapping& mapping, KeyMapUiState& ui, EntryOverlay& entryOverlay,
                           AppLanguage lang) {
    if (y >= KeyMapUiState::kTabY && y < KeyMapUiState::kTabY + KeyMapUiState::kTabH) {
        if (x >= KeyMapUiState::kTabPadX && x < KeyMapUiState::kTabPadX + KeyMapUiState::kTabW) {
            ui.showGamepad = true; ui.column = 1; ui.capturing = false; return;
        }
        if (x >= KeyMapUiState::kTabKeyX && x < KeyMapUiState::kTabKeyX + KeyMapUiState::kTabW) {
            ui.showGamepad = false; ui.column = 0; ui.capturing = false; return;
        }
    }
    if (y >= KeyMapUiState::kFooterY && y < KeyMapUiState::kFooterY + 28) {
        const int btnClearX = KeyMapUiState::kPanelX + 24;
        const int btnResetX = KeyMapUiState::kPanelX + 210;
        const int btnCloseX = KeyMapUiState::kPanelX + 400;
        if (x >= btnClearX && x < btnClearX + 160) {
            clearCurrentKeyMapCell(saveBase, mapping, ui, lang);
            return;
        }
        if (x >= btnResetX && x < btnResetX + 160) {
            ui.row = KeyMapUiState::kFooterRowReset;
            commitKeyMapReset(saveBase, mapping, ui, lang);
            return;
        }
        if (x >= btnCloseX && x < btnCloseX + 160) {
            ui.row = KeyMapUiState::kFooterRowClose;
            closeKeyMapOverlay(saveBase, mapping, ui, entryOverlay);
            return;
        }
    }
    if (y >= KeyMapUiState::kRowTop && y < KeyMapUiState::kRowTop + InputMapping::kActionCount * KeyMapUiState::kRowH) {
        const int row = int(y - KeyMapUiState::kRowTop) / KeyMapUiState::kRowH;
        if (x >= KeyMapUiState::kValColX && x < KeyMapUiState::kValColX + KeyMapUiState::kValColW) {
            ui.row = row;
            activateKeyMapSelection(controller, saveBase, mapping, ui, entryOverlay, lang);
            return;
        }
        if (x >= KeyMapUiState::kPanelX + 20 && x < KeyMapUiState::kPanelX + KeyMapUiState::kPanelW - 20) {
            ui.row = row;
            ui.capturing = false;
            return;
        }
    }
    if (!ui.capturing && (x < KeyMapUiState::kPanelX || x >= KeyMapUiState::kPanelX + KeyMapUiState::kPanelW ||
                          y < KeyMapUiState::kPanelY || y >= KeyMapUiState::kPanelY + KeyMapUiState::kPanelH)) {
        closeKeyMapOverlay(saveBase, mapping, ui, entryOverlay);
    }
}

/**
 * + 键呼出的全局系统设置面板状态（支持语言、设备自适应按键、多账号存档、声音与返回主菜单）。
 */
struct SettingsUiState {
    static constexpr int kPanelX = 140;
    static constexpr int kPanelY = 58;
    static constexpr int kPanelW = 680;
    static constexpr int kPanelH = 484;
    static constexpr int kRowTop = kPanelY + 96;
    static constexpr int kRowH = 44;
    static constexpr int kRowX = kPanelX + 26;
    static constexpr int kRowW = kPanelW - 52;

    bool open = false;
    int row = 0;
    bool openedFromPlay = false;
    std::string status;

    static int totalRows(AppScene scene) { return scene == AppScene::Play ? 7 : 5; }
};

/**
 * 绘制系统设置页面（语言默认中文、手柄/键盘自适应提示、多账号 SD 存档入口）。
 */
void drawSettingsOverlay(SDL_Renderer* renderer, const SettingsUiState& ui, const SettingsConfig& settings,
                         const SaveRepository& repo, AppScene scene, bool gamepadMode,
                         bool mutedAudio, const Font& font) {
    if (!ui.open) { return; }
    const AppLanguage lang = settings.language;
    fill(renderer, {0, 0, kStageWidth, kStageHeight}, {8, 12, 18, 175});
    fill(renderer, {SettingsUiState::kPanelX, SettingsUiState::kPanelY,
                    SettingsUiState::kPanelW, SettingsUiState::kPanelH},
         {24, 28, 38, 248});
    color(renderer, {194, 140, 68, 255});
    const SDL_Rect border{SettingsUiState::kPanelX, SettingsUiState::kPanelY,
                          SettingsUiState::kPanelW, SettingsUiState::kPanelH};
    SDL_RenderDrawRect(renderer, &border);

    auto drawText = [&](const char* str, int x, int y, SDL_Color tint, int px) {
        if (font.ready()) { font.draw(renderer, str, x, y, tint, px); }
        else { text(renderer, x, y + 2, str, 1, tint); }
    };

    const char* devName = gamepadMode ? trText(lang, "手柄模式", "Gamepad")
                                      : trText(lang, "键盘模式", "Keyboard");
    const std::string header = std::string(trText(lang, "游戏设置  (+ 呼出)  ·  当前输入: ",
                                                  "Settings (+)  ·  Input: ")) + devName;
    drawText(header.c_str(), SettingsUiState::kPanelX + 26, SettingsUiState::kPanelY + 18, gold, 18);

    const auto& tbl = repo.table();
    const auto* activeAcc = tbl.findAccount(tbl.activeAccountId);
    const auto* activeSlot = tbl.findSlot(tbl.activeAccountId, tbl.activeSlotId);
    const std::string accLine = std::string(trText(lang, "当前账号: ", "Account: ")) +
        (activeAcc ? activeAcc->displayName : tbl.activeAccountId) + " / " +
        (activeSlot ? activeSlot->label : tbl.activeSlotId) + "  [" + repo.activeRelativePath() + "]";
    drawText(accLine.c_str(), SettingsUiState::kPanelX + 26, SettingsUiState::kPanelY + 54,
             SDL_Color{185, 205, 224, 255}, 13);
    fill(renderer, {SettingsUiState::kPanelX + 24, SettingsUiState::kPanelY + 82,
                    SettingsUiState::kPanelW - 48, 1}, {82, 102, 124, 255});

    const int count = SettingsUiState::totalRows(scene);
    for (int i = 0; i < count; ++i) {
        const int y = SettingsUiState::kRowTop + i * SettingsUiState::kRowH;
        const bool selected = ui.row == i;
        fill(renderer, {SettingsUiState::kRowX, y, SettingsUiState::kRowW, SettingsUiState::kRowH - 6},
             selected ? SDL_Color{56, 86, 118, 240} : SDL_Color{34, 42, 54, 225});
        const char* leftLabel = "";
        std::string rightValue;
        if (i == 0) {
            leftLabel = trText(lang, "界面语言 / Language", "Language");
            rightValue = lang == AppLanguage::ZhCn ? "< 简体中文 >" : "< English >";
        } else if (i == 1) {
            leftLabel = gamepadMode ? trText(lang, "手柄按键设置", "Gamepad Controls")
                                    : trText(lang, "键盘按键设置", "Keyboard Controls");
            rightValue = gamepadMode ? trText(lang, "点击/按 A 编辑手柄键位 >", "Edit Gamepad >")
                                     : trText(lang, "点击/按 A 编辑键盘键位 >", "Edit Keyboard >");
        } else if (i == 2) {
            leftLabel = trText(lang, "多账号与存档管理 (SD卡/压缩)", "Accounts & Compressed Saves");
            rightValue = std::to_string(tbl.accounts.size()) +
                         trText(lang, " 账号 · accounts.map >", " accts · Manage >");
        } else if (i == 3) {
            leftLabel = trText(lang, "游戏音效与音乐", "Audio");
            rightValue = mutedAudio ? trText(lang, "< 静音 >", "< Muted >")
                                    : trText(lang, "< 开启 >", "< On >");
        } else if (scene == AppScene::Play && i == 4) {
            leftLabel = trText(lang, "继续当前冒险", "Resume Game");
            rightValue = trText(lang, "返回游戏", "Resume");
        } else if (scene == AppScene::Play && i == 5) {
            leftLabel = trText(lang, "保存并返回主菜单", "Save & Return to Title");
            rightValue = trText(lang, "写入 SD 卡压缩存档", "Save to SD & Exit");
        } else {
            leftLabel = trText(lang, "关闭设置", "Close Settings");
            rightValue = "+ / B / ESC";
        }
        drawText(leftLabel, SettingsUiState::kRowX + 16, y + 10, selected ? white : SDL_Color{210, 220, 232, 255}, 15);
        drawText(rightValue.c_str(), SettingsUiState::kRowX + 350, y + 11, selected ? gold : SDL_Color{164, 186, 208, 255}, 13);
    }

    if (!ui.status.empty()) {
        drawText(ui.status.c_str(), SettingsUiState::kPanelX + 26, SettingsUiState::kPanelY + 422, gold, 13);
    }
    drawText(trText(lang,
                    "十字键/摇杆: 选择   A/Enter/点击: 确认或切换   + / B / ESC: 返回",
                    "D-Pad/Stick: Select   A/Enter/Tap: Apply   + / B / ESC: Close"),
             SettingsUiState::kPanelX + 26, SettingsUiState::kPanelY + 452, muted, 12);
}

/**
 * 多账号与压缩 SD 存档管理面板状态（从设置页进入，读写 accounts.map 与 HRLZ *.hrz）。
 */
struct SaveAccountUiState {
    static constexpr int kPanelX = 70;
    static constexpr int kPanelY = 40;
    static constexpr int kPanelW = 820;
    static constexpr int kPanelH = 520;
    static constexpr int kAccX = kPanelX + 20;
    static constexpr int kAccY = kPanelY + 86;
    static constexpr int kAccW = 280;
    static constexpr int kSlotX = kPanelX + 314;
    static constexpr int kSlotY = kPanelY + 86;
    static constexpr int kSlotW = 486;
    static constexpr int kListH = 310;
    static constexpr int kRowH = 42;
    static constexpr int kBtnY = kPanelY + 422;
    static constexpr int kBtnH = 32;
    static constexpr int kBtnCount = 6;

    bool open = false;
    int pane = 1;      // 0=账号列表, 1=存档槽位列表, 2=底部操作栏
    int accCursor = 0;
    int slotCursor = 0;
    int btnCursor = 0;
    std::string status;
};

inline SDL_Rect saveAccButtonRect(int idx) {
    static constexpr int kGap = 8;
    const int totalW = SaveAccountUiState::kPanelW - 40;
    const int btnW = (totalW - kGap * (SaveAccountUiState::kBtnCount - 1)) / SaveAccountUiState::kBtnCount;
    return {SaveAccountUiState::kPanelX + 20 + idx * (btnW + kGap), SaveAccountUiState::kBtnY, btnW, SaveAccountUiState::kBtnH};
}

/**
 * 绘制多账号与压缩存档管理器界面（含 SD 卡目录、映射表路径、HRLZ 压缩率对比）。
 */
void drawSaveAccountOverlay(SDL_Renderer* renderer, SaveAccountUiState& ui, const SaveRepository& repo,
                            AppLanguage lang, bool canSaveLive, const Font& font) {
    if (!ui.open) { return; }
    const auto& tbl = repo.table();
    if (!tbl.accounts.empty()) {
        ui.accCursor = std::clamp(ui.accCursor, 0, int(tbl.accounts.size()) - 1);
        const auto& acc = tbl.accounts[size_t(ui.accCursor)];
        if (!acc.slots.empty()) {
            ui.slotCursor = std::clamp(ui.slotCursor, 0, int(acc.slots.size()) - 1);
        } else {
            ui.slotCursor = 0;
        }
    }

    fill(renderer, {0, 0, kStageWidth, kStageHeight}, {6, 10, 16, 185});
    fill(renderer, {SaveAccountUiState::kPanelX, SaveAccountUiState::kPanelY,
                    SaveAccountUiState::kPanelW, SaveAccountUiState::kPanelH},
         {20, 26, 36, 250});
    color(renderer, {194, 140, 68, 255});
    const SDL_Rect border{SaveAccountUiState::kPanelX, SaveAccountUiState::kPanelY,
                          SaveAccountUiState::kPanelW, SaveAccountUiState::kPanelH};
    SDL_RenderDrawRect(renderer, &border);

    auto drawText = [&](const char* str, int x, int y, SDL_Color tint, int px) {
        if (font.ready()) { font.draw(renderer, str, x, y, tint, px); }
        else { text(renderer, x, y + 2, str, 1, tint); }
    };

    drawText(trText(lang, "多账号存档管理 (SD卡目录 · accounts.map 映射表 · HRLZ 压缩)",
                    "Multi-Account Saves (SD Dir · accounts.map · HRLZ Compressed)"),
             SaveAccountUiState::kPanelX + 20, SaveAccountUiState::kPanelY + 14, gold, 16);

    const std::string pathBanner = std::string(trText(lang, "存档根目录: ", "Save Root: ")) +
        (repo.rootDir().empty() ? trText(lang, "(未挂载存档路径)", "(No save root)") : repo.rootDir() + "/accounts.map");
    drawText(pathBanner.c_str(), SaveAccountUiState::kPanelX + 20, SaveAccountUiState::kPanelY + 44,
             SDL_Color{168, 198, 224, 255}, 12);

    // 左侧：账号映射列表
    fill(renderer, {SaveAccountUiState::kAccX, SaveAccountUiState::kAccY,
                    SaveAccountUiState::kAccW, SaveAccountUiState::kListH},
         {14, 20, 28, 235});
    drawText(trText(lang, "账号目录映射", "Accounts"), SaveAccountUiState::kAccX + 10, SaveAccountUiState::kAccY - 20,
             ui.pane == 0 ? gold : muted, 13);

    const int visibleRows = SaveAccountUiState::kListH / SaveAccountUiState::kRowH;
    const int accFirst = std::max(0, ui.accCursor - visibleRows + 1);
    for (int i = accFirst; i < int(tbl.accounts.size()) && i < accFirst + visibleRows; ++i) {
        const auto& acc = tbl.accounts[size_t(i)];
        const int y = SaveAccountUiState::kAccY + 6 + (i - accFirst) * SaveAccountUiState::kRowH;
        const bool sel = (i == ui.accCursor);
        const bool active = (acc.accountId == tbl.activeAccountId);
        fill(renderer, {SaveAccountUiState::kAccX + 6, y, SaveAccountUiState::kAccW - 12, SaveAccountUiState::kRowH - 6},
             sel && ui.pane == 0 ? SDL_Color{62, 102, 140, 240}
                                 : sel ? SDL_Color{40, 62, 86, 225} : SDL_Color{24, 32, 42, 220});
        const std::string rowTitle = std::string(active ? "[*] " : "") + acc.displayName;
        const std::string rowSub = acc.dirName + "  (" + std::to_string(acc.slots.size()) +
                                   trText(lang, " 存档)", " slots)");
        drawText(rowTitle.c_str(), SaveAccountUiState::kAccX + 12, y + 3, active ? gold : white, 13);
        drawText(rowSub.c_str(), SaveAccountUiState::kAccX + 12, y + 20, muted, 11);
    }

    // 右侧：当前选中账号的压缩存档槽位
    fill(renderer, {SaveAccountUiState::kSlotX, SaveAccountUiState::kSlotY,
                    SaveAccountUiState::kSlotW, SaveAccountUiState::kListH},
         {14, 20, 28, 235});
    drawText(trText(lang, "账号存档槽位 (HRLZ 压缩文件映射)", "Account Save Slots (HRLZ)"),
             SaveAccountUiState::kSlotX + 10, SaveAccountUiState::kSlotY - 20,
             ui.pane == 1 ? gold : muted, 13);

    if (!tbl.accounts.empty()) {
        const auto& acc = tbl.accounts[size_t(ui.accCursor)];
        const int slotFirst = std::max(0, ui.slotCursor - visibleRows + 1);
        for (int i = slotFirst; i < int(acc.slots.size()) && i < slotFirst + visibleRows; ++i) {
            const auto& slot = acc.slots[size_t(i)];
            const int y = SaveAccountUiState::kSlotY + 6 + (i - slotFirst) * SaveAccountUiState::kRowH;
            const bool sel = (i == ui.slotCursor);
            const bool active = (acc.accountId == tbl.activeAccountId && slot.slotId == tbl.activeSlotId);
            fill(renderer, {SaveAccountUiState::kSlotX + 6, y, SaveAccountUiState::kSlotW - 12, SaveAccountUiState::kRowH - 6},
                 sel && ui.pane == 1 ? SDL_Color{62, 102, 140, 240}
                                     : sel ? SDL_Color{40, 62, 86, 225} : SDL_Color{24, 32, 42, 220});
            const std::string headLine = std::string(active ? "[当前] " : "") + slot.label + "  ->  " + slot.relPath;
            std::ostringstream detail;
            if (slot.hasData) {
                detail << (slot.mage ? trText(lang, "法师", "Mage") : trText(lang, "战士", "Warrior"))
                       << " Lv" << slot.level
                       << (slot.cleared ? trText(lang, " [通关]", " [Cleared]") : "")
                       << " | " << (slot.codec == SaveCodec::Lzss ? "HRLZ" : "RAW")
                       << ' ' << slot.rawBytes << "B->" << slot.packedBytes << "B (" << slot.ratioPercent() << "%)";
            } else {
                detail << trText(lang, "空存档槽位 (切换后可新建角色)", "Empty Slot (Ready for New Game)");
            }
            drawText(headLine.c_str(), SaveAccountUiState::kSlotX + 12, y + 3, active ? gold : white, 13);
            drawText(detail.str().c_str(), SaveAccountUiState::kSlotX + 12, y + 20,
                     slot.hasData ? SDL_Color{156, 212, 168, 255} : muted, 11);
        }
    }

    const std::array<const char*, SaveAccountUiState::kBtnCount> btnLabels = {{
        trText(lang, "切换 / 读取", "Load / Switch"),
        trText(lang, "压缩保存至此", "Save Here"),
        trText(lang, "+ 新建账号", "+ Account"),
        trText(lang, "+ 新建槽位", "+ Slot"),
        trText(lang, "改名 (Y)", "Rename (Y)"),
        trText(lang, "删除 / 返回", "Delete")
    }};
    for (int i = 0; i < SaveAccountUiState::kBtnCount; ++i) {
        const SDL_Rect r = saveAccButtonRect(i);
        const bool sel = (ui.pane == 2 && ui.btnCursor == i);
        const bool dim = (i == 1 && !canSaveLive);
        fill(renderer, {r.x, r.y, r.w, r.h}, sel ? SDL_Color{76, 114, 152, 250}
                              : dim ? SDL_Color{32, 36, 44, 210} : SDL_Color{42, 58, 76, 235});
        drawText(btnLabels[size_t(i)], r.x + 12, r.y + 8, dim ? muted : sel ? gold : white, 12);
    }

    if (!ui.status.empty()) {
        drawText(ui.status.c_str(), SaveAccountUiState::kPanelX + 20, SaveAccountUiState::kPanelY + 464, gold, 13);
    }
    drawText(trText(lang,
                    "L/R 或 左右: 切换账号/槽位/按钮区   A/Enter: 确认   X: 快速保存   Y: 账号改名   B/ESC: 返回设置",
                    "L/R/LR: Focus   A/Enter: Action   X: Quick Save   Y: Rename   B/ESC: Back"),
             SaveAccountUiState::kPanelX + 20, SaveAccountUiState::kPanelY + 492, muted, 12);
}

/**
 * 将触摸屏归一化坐标转换为舞台逻辑坐标（960x600）。
 * @param renderer 目标渲染器。
 * @param window 目标窗口，可为空。
 * @param nx 归一化横坐标 [0, 1]。
 * @param ny 归一化纵坐标 [0, 1]。
 * @param lx 输出逻辑横坐标。
 * @param ly 输出逻辑纵坐标。
 */
void fingerToLogical(SDL_Renderer* renderer, SDL_Window* window, float nx, float ny, float& lx, float& ly) {
    int ww = kStageWidth, wh = kStageHeight;
    if (window) { SDL_GetWindowSize(window, &ww, &wh); }
    SDL_RenderWindowToLogical(renderer, int(nx * float(ww)), int(ny * float(wh)), &lx, &ly);
}

/**
 * 左摇杆菜单步进器：仅在菜单或面板打开时把摇杆推杆转为方向边沿。
 */
struct PadStickNav {
    int lastX = 0;
    int lastY = 0;
    void poll(SDL_GameController* controller, int& stepX, int& stepY) {
        stepX = 0;
        stepY = 0;
        if (!controller) { lastX = lastY = 0; return; }
        const int ax = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_LEFTX);
        const int ay = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_LEFTY);
        const int dx = ax > 18000 ? 1 : ax < -18000 ? -1 : 0;
        const int dy = ay > 18000 ? 1 : ay < -18000 ? -1 : 0;
        if (dx != 0 && dx != lastX) { stepX = dx; }
        if (dy != 0 && dy != lastY) { stepY = dy; }
        lastX = dx;
        lastY = dy;
    }
    void reset() { lastX = lastY = 0; }
};

struct Input {
    bool jump = false, attack = false, left = false, right = false;
    bool fast1 = false, fast2 = false, fast3 = false, fast4 = false;
    bool prevZl = false, prevZr = false;
    void clear() { jump = attack = left = right = fast1 = fast2 = fast3 = fast4 = false; }
    // 双人 P2 输入:直接用键盘第二套键(方向键 + 数字键盘)或第二手柄。
    // 与 P1 的 consume 分开,避免共享边缘触发。P2 完全由自身键盘键(方向键等)
    // 和 controller2 驱动,不混入 P1 的边缘状态。
    InputFrame consumeCoop(SDL_GameController* controller2, const InputMapping& mapping) {
        const auto* keys = SDL_GetKeyboardState(nullptr);
        InputFrame frame;
        frame.left = keyHeld(keys, mapping, BindAction::MoveLeft);
        frame.right = keyHeld(keys, mapping, BindAction::MoveRight);
        frame.jumpPressed = jump;
        frame.jumpHeld = keyHeld(keys, mapping, BindAction::Jump);
        frame.attackPressed = attack;
        frame.attackHeld = keyHeld(keys, mapping, BindAction::Attack);
        frame.up = keyHeld(keys, mapping, BindAction::Up);
        frame.down = keyHeld(keys, mapping, BindAction::Down);
        frame.skillHeld = keyHeld(keys, mapping, BindAction::Skill);
        frame.fast1 = keyHeld(keys, mapping, BindAction::Fast1);
        frame.fast2 = keyHeld(keys, mapping, BindAction::Fast2);
        frame.fast3 = keyHeld(keys, mapping, BindAction::Fast3);
        frame.fast4 = keyHeld(keys, mapping, BindAction::Fast4);
        if (controller2) {
            const int axis = SDL_GameControllerGetAxis(controller2, SDL_CONTROLLER_AXIS_LEFTX);
            const int axisY = SDL_GameControllerGetAxis(controller2, SDL_CONTROLLER_AXIS_LEFTY);
            frame.left |= axis < -10000 || isPadBindingActive(controller2, mapping.binding(BindAction::MoveLeft).pad);
            frame.right |= axis > 10000 || isPadBindingActive(controller2, mapping.binding(BindAction::MoveRight).pad);
            frame.up |= axisY < -10000 || isPadBindingActive(controller2, mapping.binding(BindAction::Up).pad);
            frame.down |= axisY > 10000 || isPadBindingActive(controller2, mapping.binding(BindAction::Down).pad);
            // P2 手柄:跳跃/攻击等边级直接从当前按键状态读取(双人下按一次触发,
            // 与 P1 的事件边级行为一致——24Hz 逻辑 tick 内按住不会重复)。
            frame.jumpHeld |= isPadBindingActive(controller2, mapping.binding(BindAction::Jump).pad);
            frame.attackHeld |= isPadBindingActive(controller2, mapping.binding(BindAction::Attack).pad);
            frame.skillHeld |= isPadBindingActive(controller2, mapping.binding(BindAction::Skill).pad);
            frame.fast1 |= isPadBindingActive(controller2, mapping.binding(BindAction::Fast1).pad);
            frame.fast2 |= isPadBindingActive(controller2, mapping.binding(BindAction::Fast2).pad);
            frame.fast3 |= isPadBindingActive(controller2, mapping.binding(BindAction::Fast3).pad);
            frame.fast4 |= isPadBindingActive(controller2, mapping.binding(BindAction::Fast4).pad);
        }
        clear(); // P2 的边缘触发也在此清空
        return frame;
    }
    static bool keyHeld(const Uint8* keys, const InputMapping& mapping, BindAction action) {
        const auto& b = mapping.binding(action);
        return (b.key > 0 && b.key < SDL_NUM_SCANCODES && keys[b.key]) ||
               (b.altKey > 0 && b.altKey < SDL_NUM_SCANCODES && keys[b.altKey]);
    }
    InputFrame consume(SDL_GameController* controller, const InputMapping& mapping) {
        const auto* keys = SDL_GetKeyboardState(nullptr);
        const auto keyHeld = [keys, &mapping](BindAction action) -> bool {
            const auto& b = mapping.binding(action);
            return (b.key > 0 && b.key < SDL_NUM_SCANCODES && keys[b.key]) ||
                   (b.altKey > 0 && b.altKey < SDL_NUM_SCANCODES && keys[b.altKey]);
        };
        InputFrame frame{bool(left || keyHeld(BindAction::MoveLeft)),
                         bool(right || keyHeld(BindAction::MoveRight)), jump, attack};
        frame.jumpHeld = keyHeld(BindAction::Jump);
        frame.attackHeld = keyHeld(BindAction::Attack);
        frame.up = keyHeld(BindAction::Up);
        frame.down = keyHeld(BindAction::Down);
        frame.skillHeld = keyHeld(BindAction::Skill);
        frame.fast1 = fast1 || keyHeld(BindAction::Fast1);
        frame.fast2 = fast2 || keyHeld(BindAction::Fast2);
        frame.fast3 = fast3 || keyHeld(BindAction::Fast3);
        frame.fast4 = fast4 || keyHeld(BindAction::Fast4);
        if (controller) {
            const int axis = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_LEFTX);
            const int axisY = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_LEFTY);
            frame.left |= axis < -10000 || isPadBindingActive(controller, mapping.binding(BindAction::MoveLeft).pad);
            frame.right |= axis > 10000 || isPadBindingActive(controller, mapping.binding(BindAction::MoveRight).pad);
            frame.up |= axisY < -10000 || isPadBindingActive(controller, mapping.binding(BindAction::Up).pad);
            frame.down |= axisY > 10000 || isPadBindingActive(controller, mapping.binding(BindAction::Down).pad);
            frame.jumpHeld |= isPadBindingActive(controller, mapping.binding(BindAction::Jump).pad);
            frame.attackHeld |= isPadBindingActive(controller, mapping.binding(BindAction::Attack).pad);
            frame.skillHeld |= isPadBindingActive(controller, mapping.binding(BindAction::Skill).pad);
            frame.fast1 |= isPadBindingActive(controller, mapping.binding(BindAction::Fast1).pad);
            frame.fast2 |= isPadBindingActive(controller, mapping.binding(BindAction::Fast2).pad);
            frame.fast3 |= isPadBindingActive(controller, mapping.binding(BindAction::Fast3).pad);
            frame.fast4 |= isPadBindingActive(controller, mapping.binding(BindAction::Fast4).pad);
        }
        clear(); // edges survive render frames until the first logic tick consumes them
        return frame;
    }
};

bool capture(SDL_Renderer* renderer, const char* path) {
    int w = 0, h = 0;
    if (SDL_GetRendererOutputSize(renderer, &w, &h) != 0) { return false; }
    SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!surface) { return false; }
    const bool ok = SDL_RenderReadPixels(renderer, nullptr, surface->format->format, surface->pixels, surface->pitch) == 0 &&
                    SDL_SaveBMP(surface, path) == 0;
    SDL_FreeSurface(surface);
    return ok;
}

struct Timing { double update, submit, present; };
void report(const std::vector<Timing>& samples) {
    if (samples.empty()) { return; }
    for (int field = 0; field < 3; ++field) {
        std::vector<double> times;
        for (const auto& t : samples) { times.push_back(field == 0 ? t.update : field == 1 ? t.submit : t.present); }
        std::sort(times.begin(), times.end());
        std::printf("%s_ms p50=%.3f p95=%.3f p99=%.3f\n", field == 0 ? "cpu_update" : field == 1 ? "cpu_submit" : "present_wait",
                    times[(times.size()-1)*50/100], times[(times.size()-1)*95/100], times[(times.size()-1)*99/100]);
    }
}

} // namespace

int main(int argc, char** argv) {
#ifdef __SWITCH__
    // 安装版不带内嵌素材：资源由 --resource-pack 指向
    // sdmc:/switch/hero-road/resources.bin。sdmc 不可写时继续运行，
    // 只放弃存档，避免一启动就退出。
    if (!host::initialize()) { std::fprintf(stderr, "Switch storage init failed; continuing without saves\n"); }
    const char* defaultArguments[] = {
        "hero-road", "--campaign",
        "--level", "romfs:/hero-road/village.yzlevel",
        "--background", "romfs:/hero-road/village-background/near.bmp",
        "--far-background", "romfs:/hero-road/far-background/far.bmp",
        "--character-sheet", "romfs:/hero-road/warrior/character-sheet.bmp",
        "--enemy-sheet", "romfs:/hero-road/enemies/l1/sheet.bmp",
        "--enemy2-sheet", "romfs:/hero-road/enemies/l2/sheet.bmp",
        "--enemy3-sheet", "romfs:/hero-road/enemies/l3/sheet.bmp",
        "--enemies-dir", "romfs:/hero-road/enemies",
        "--levels-dir", "romfs:/hero-road/levels",
        "--village-ui", "romfs:/hero-road/ui-symbols",
        "--npc-panels", "romfs:/hero-road/npc-panels",
        "--pets-dir", "romfs:/hero-road/pets",
        "--pet-battle-dir", "romfs:/hero-road/pets-battle",
        "--finish-art", "romfs:/hero-road/finish",
        "--sound-dir", "romfs:/hero-road/audio",
        "--hud-ui", "romfs:/hero-road/hud",
        "--skill-effects-dir", "romfs:/hero-road/skill-effects",
        "--lights-dir", "romfs:/hero-road/lights",
        "--word-dir", "romfs:/hero-road/words",
        "--bag-dir", "romfs:/hero-road/bag",
        "--items-dir", "romfs:/hero-road/items",
        "--overboard-dir", "romfs:/hero-road/overboard",
        "--font", "romfs:/fonts/ui.ttf",
        "--save-base", "sdmc:/switch/hero-road/save/progress",
        "--return-level", "romfs:/hero-road/village.yzlevel",
        "--return-background", "romfs:/hero-road/village-background/near.bmp",
        "--next-level", "romfs:/hero-road/level1.yzlevel",
        "--next-background", "romfs:/hero-road/background/near.bmp",
        "--level2", "romfs:/hero-road/level2.yzlevel",
        "--background2", "romfs:/hero-road/background2/near.bmp",
        "--far-background2", "romfs:/hero-road/far-background2/far.bmp",
        "--boss-dir", "romfs:/hero-road/boss",
        "--entry-ui", "romfs:/hero-road/entry",
        "--role-ui", "romfs:/hero-road/role-screen",
        "--roles-dir", "romfs:/hero-road/roles",
        // 安装版启动器不内嵌约 650 MB 素材：资源包放在
        // sdmc:/switch/hero-road/resources.bin，由 package-hero-road.ps1 生成。
        "--resource-pack", "sdmc:/switch/hero-road/resources.bin"
    };
    std::vector<char*> switchArguments;
    if (argc <= 1) {
        for (const char* argument : defaultArguments) { switchArguments.push_back(const_cast<char*>(argument)); }
        argc = static_cast<int>(switchArguments.size());
        switchArguments.push_back(nullptr);
        argv = switchArguments.data();
    }
#else
    // PC 无参启动：在常见位置自动探测游戏资源包（dist/resources.bin）。
    // 探测到 -> 注入与 Switch 安装版相同的默认资源参数（romfs:/hero-road/...
    // 路径会被资源包按后缀匹配命中），玩家双击即进入正式主菜单；
    // 找不到资源包 -> 保持纯引擎原型模式（矩形占位场景），供开发调试使用。
    std::string pcResourcePack;
    const char* packCandidates[] = {"dist/resources.bin", "../dist/resources.bin", "resources.bin"};
    for (const char* candidate : packCandidates) {
        std::FILE* probe = std::fopen(candidate, "rb");
        if (probe) { std::fclose(probe); pcResourcePack = candidate; break; }
    }
    // 以下参数与 Switch 安装版逐项一致（缺 --save-base：PC 上没有 sdmc
    // 存档体系，也不想要存档副作用）。
    const char* pcDefaultArguments[] = {
        "hero-road", "--campaign",
        "--level", "romfs:/hero-road/village.yzlevel",
        "--background", "romfs:/hero-road/village-background/near.bmp",
        "--far-background", "romfs:/hero-road/far-background/far.bmp",
        "--character-sheet", "romfs:/hero-road/warrior/character-sheet.bmp",
        "--enemy-sheet", "romfs:/hero-road/enemies/l1/sheet.bmp",
        "--enemy2-sheet", "romfs:/hero-road/enemies/l2/sheet.bmp",
        "--enemy3-sheet", "romfs:/hero-road/enemies/l3/sheet.bmp",
        "--enemies-dir", "romfs:/hero-road/enemies",
        "--levels-dir", "romfs:/hero-road/levels",
        "--village-ui", "romfs:/hero-road/ui-symbols",
        "--npc-panels", "romfs:/hero-road/npc-panels",
        "--pets-dir", "romfs:/hero-road/pets",
        "--pet-battle-dir", "romfs:/hero-road/pets-battle",
        "--finish-art", "romfs:/hero-road/finish",
        "--sound-dir", "romfs:/hero-road/audio",
        "--hud-ui", "romfs:/hero-road/hud",
        "--skill-effects-dir", "romfs:/hero-road/skill-effects",
        "--lights-dir", "romfs:/hero-road/lights",
        "--word-dir", "romfs:/hero-road/words",
        "--bag-dir", "romfs:/hero-road/bag",
        "--items-dir", "romfs:/hero-road/items",
        "--overboard-dir", "romfs:/hero-road/overboard",
        "--font", "romfs:/fonts/ui.ttf",
        "--return-level", "romfs:/hero-road/village.yzlevel",
        "--return-background", "romfs:/hero-road/village-background/near.bmp",
        "--next-level", "romfs:/hero-road/level1.yzlevel",
        "--next-background", "romfs:/hero-road/background/near.bmp",
        "--level2", "romfs:/hero-road/level2.yzlevel",
        "--background2", "romfs:/hero-road/background2/near.bmp",
        "--far-background2", "romfs:/hero-road/far-background2/far.bmp",
        "--boss-dir", "romfs:/hero-road/boss",
        "--entry-ui", "romfs:/hero-road/entry",
        "--role-ui", "romfs:/hero-road/role-screen",
        "--roles-dir", "romfs:/hero-road/roles",
        "--resource-pack", nullptr // 占位:下面用探测到的路径填
    };
    // 只有"没有用户显式指定资源/玩法参数"时才注入默认参数。冒烟参数
    // (--smoke-frames/--smoke-ticks/--capture 等)不影响资源装配,保留并
    // 追加到默认参数后面,让无头验收也能走进菜单。
    const bool hasUserSetup = [&]() {
        for (int i = 1; i < argc; ++i) {
            if (argv[i][0] != '-') { continue; } // 参数值,跳过
            const bool debugOnly =
                std::strcmp(argv[i], "--smoke-frames") == 0 ||
                std::strcmp(argv[i], "--smoke-ticks") == 0 ||
                std::strcmp(argv[i], "--capture") == 0 ||
                std::strcmp(argv[i], "--capture-win") == 0 ||
                std::strcmp(argv[i], "--replay") == 0 ||
                std::strcmp(argv[i], "--smoke-entry") == 0 ||
                std::strcmp(argv[i], "--smoke-netmenu") == 0 ||
                std::strcmp(argv[i], "--smoke-lanmenu") == 0 ||
                std::strcmp(argv[i], "--smoke-continue") == 0 ||
                std::strcmp(argv[i], "--smoke-help") == 0 ||
                std::strcmp(argv[i], "--smoke-maker") == 0 ||
                std::strcmp(argv[i], "--smoke-flow") == 0 ||
                std::strcmp(argv[i], "--smoke-flow2") == 0 ||
                std::strcmp(argv[i], "--smoke-lanmenu") == 0 ||
                std::strcmp(argv[i], "--lan-host") == 0 ||
                std::strcmp(argv[i], "--lan-client") == 0;
            if (!debugOnly) { return true; }
        }
        return false;
    }();
    std::vector<char*> pcArguments;
    if (!pcResourcePack.empty() && !hasUserSetup) {
        const int pcDefaultCount = int(sizeof(pcDefaultArguments) / sizeof(pcDefaultArguments[0]));
        for (int i = 0; i < pcDefaultCount; ++i) {
            const char* argument = pcDefaultArguments[i];
            if (argument == nullptr) { pcArguments.push_back(const_cast<char*>(pcResourcePack.c_str())); }
            else { pcArguments.push_back(const_cast<char*>(argument)); }
        }
        // 保留用户给的冒烟参数(--smoke-frames 等),使无头验收能正常收尾。
        for (int i = 1; i < argc; ++i) { pcArguments.push_back(argv[i]); }
        argc = static_cast<int>(pcArguments.size());
        pcArguments.push_back(nullptr);
        argv = pcArguments.data();
        std::fprintf(stderr, "pc_noargs_resource_pack=%s\n", pcResourcePack.c_str());
    }
#endif
    int smokeFrames = 0;
    // 联机无头自测:按仿真 tick 数而非显示帧数结束,便于两端在同一 tick 上
    // 对比哈希(联机时仿真 tick 会因握手/载入而滞后于显示帧)。
    int smokeTicks = 0;
    bool smokeEntry = false;
    // --smoke-netmenu walks 主菜单 -> 双人 -> 互联网子菜单,停在 NetMenu 页。
    // 联机子菜单是文本行布局(不是原版木牌按钮),用它做截图/冒烟验收。
    bool smokeNetMenu = false;
    // --smoke-lanmenu:与 --lan-host 一起用时,主机不直接进关卡,而是从主菜单
    // 走"双人 -> 局域网 -> 创建房间",停在房间等待页(LanRoom)等客机加入,
    // 验证"开局先选房间等待连接"的完整菜单路径。
    bool smokeLanMenu = false;
    // --smoke-continue drives menu1 -> menu3 (Continue) and restores the save.
    bool smokeContinue = false;
    bool smokeFlow = false;
    // --smoke-flow2 runs the same scripted entry -> village -> map flow but
    // clicks the lower map so the level-two campaign and b1 wave are exercised.
    bool smokeFlow2 = false;
    // --smoke-map-unimplemented first clicks btn13 (a still-unported map) and
    // then btn2, so one flow asserts both the unimplemented notice and level 2.
    bool smokeMapUnimplemented = false;
    int smokeHelp = 0;
    bool smokeMaker = false;
    const char* capturePath = nullptr;
    const char* captureWinPath = nullptr;
    const char* recordPath = nullptr;
    const char* replayPath = nullptr;
    const char* characterPath = nullptr;
    const char* enemyPath = nullptr;
    const char* enemy2Path = nullptr;
    const char* enemy3Path = nullptr;
    bool campaign = false, magePreview = false, femalePreview = false;
    int headIconPreview = -1, appearancePreview = 1;
    int experiencePreview = 0, smokeSkill = 0, smokeBag = 0;
    // --unlock-map seeds gameActorDate.mapArray for previews and smoke flows
    // that need a later map without clearing the level before it.
    std::vector<int> debugUnlockMaps;
    // --smoke-exp grants experience after the tick so checkNewSkill banners can
    // be captured; applying it before the tick would be cleared by events_.
    int smokeExperience = 0;
    bool smokeExperienceApplied = false;
    const char* smokeItemName = nullptr;
    SourceItemKind smokeItemKind = SourceItemKind::HealthSmall;
    int smokeItemId = 0;
    bool spawnSmokeItem = false;
    bool smokeDefeat = false, defeatApplied = false, defeatKeySent = false, defeatTriggered = false;
    bool smokePetBattle = false;
    // fightMain gameDate.specialEn: 1..3 spawn specialrole1/2/3 beside the hero
    // for the pet-acquisition capture.
    int specialPetSmoke = 0;
    bool specialPetSpawned = false;
    bool bossSpawned = false;
    int defeatFinishedFrame = -1;
    bool fillMpPreview = false;
    const char* levelPath = nullptr;
    const char* backgroundPath = nullptr;
    const char* farBackgroundPath = nullptr;
    const char* level2Path = nullptr;
    const char* background2Path = nullptr;
    const char* farBackground2Path = nullptr;
    // --levels-dir <dir>: <id>/level.yzlevel + near.bmp + far.bmp for every
    // ported level (1, 2, 3, 11, 12); --enemies-dir supplies lN/sheet.bmp.
    const char* levelsDirPath = nullptr;
    const char* enemiesDirPath = nullptr;
    // --enter-level N starts the campaign on one ported level so its waves,
    // boss and door can be captured without walking the village and map.
    int enterLevelPreview = 0;
    const char* bossDirPath = nullptr;
    bool smokeBoss = false;
    // --smoke-kill-boss applies lethal damage through damageEnemy once gameDate
    // spawns b1, so the scripted flow can verify clear, door and return.
    bool smokeKillBoss = false;
    bool bossKilled = false;
    const char* inputLogPath = nullptr;
    const char* uiPath = nullptr;
    const char* npcPanelPath = nullptr;
    const char* finishPath = nullptr;
    const char* saveBase = nullptr;
    const char* soundPath = nullptr;
    const char* rolesPath = nullptr;
    const char* roleUiPath = nullptr;
    const char* nextLevelPath = nullptr;
    const char* nextBackgroundPath = nullptr;
    const char* returnLevelPath = nullptr;
    const char* returnBackgroundPath = nullptr;
    const char* entryUiPath = nullptr;
    const char* hudPath = nullptr;
    const char* skillEffectPath = nullptr;
    const char* lightPath = nullptr;
    const char* wordPath = nullptr;
    const char* bagPath = nullptr;
    const char* itemPath = nullptr;
    const char* overBoardPath = nullptr;
    const char* petsPath = nullptr;
    const char* petBattlePath = nullptr;
    const char* fontPath = nullptr;
    // 外部资源包路径（如 sdmc:/switch/hero-road/resources.bin）。为空时保持
    // 历史上按目录读取素材的行为，桌面端调试与旧的冒烟测试不受影响。
    const char* packPath = nullptr;
    // 联机调试:--lan-host PORT / --lan-client HOST PORT。进入 Play 后立即
    // 按此模式建立会话(跳过菜单),共用同一套 LAN 逻辑。
    int lanDebugMode = 0;
    std::uint16_t lanDebugPort = 24024;
    const char* lanDebugHost = nullptr;
    // 互联网调试:信令/中继服务器地址(缺省端口 24025)。
    // 允许 "--net-host SERVER:PORT" 这种写法,因此主机名需要一份自己的存储。
    const char* lanDebugRelayServer = nullptr;
    std::string lanDebugRelayServerBuf; // 剥离 ":PORT" 后的主机名
    std::uint16_t lanDebugRelayPort = 24025;
    const char* lanDebugRoomCode = nullptr;
    bool smokePet = false;
    std::vector<Pet> petGrants;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--smoke-frames") == 0 && i + 1 < argc) {
            char* end = nullptr;
            const long value = std::strtol(argv[++i], &end, 10);
            if (*end || value < 1 || value > 1000000) { std::fprintf(stderr, "Invalid smoke frame count\n"); return 2; }
            smokeFrames = int(value);
        } else if (std::strcmp(argv[i], "--smoke-ticks") == 0 && i + 1 < argc) {
            char* end = nullptr;
            const long value = std::strtol(argv[++i], &end, 10);
            if (*end || value < 1 || value > 1000000) { std::fprintf(stderr, "Invalid smoke tick count\n"); return 2; }
            smokeTicks = int(value);
        } else if (std::strcmp(argv[i], "--capture") == 0 && i + 1 < argc) { capturePath = argv[++i]; }
        else if (std::strcmp(argv[i], "--capture-win") == 0 && i + 1 < argc) { captureWinPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--record") == 0 && i + 1 < argc) { recordPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--replay") == 0 && i + 1 < argc) { replayPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--character-sheet") == 0 && i + 1 < argc) { characterPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--enemy-sheet") == 0 && i + 1 < argc) { enemyPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--enemy2-sheet") == 0 && i + 1 < argc) { enemy2Path = argv[++i]; }
        else if (std::strcmp(argv[i], "--enemy3-sheet") == 0 && i + 1 < argc) { enemy3Path = argv[++i]; }
        else if (std::strcmp(argv[i], "--campaign") == 0) { campaign = true; }
        else if (std::strcmp(argv[i], "--mage") == 0) { magePreview = true; }
        else if (std::strcmp(argv[i], "--female") == 0) { femalePreview = true; }
        else if (std::strcmp(argv[i], "--appearance") == 0 && i + 1 < argc) {
            appearancePreview = std::atoi(argv[++i]);
            if (appearancePreview < 1 || appearancePreview > 4) { std::fprintf(stderr, "Invalid appearance\n"); return 2; }
        }
        else if (std::strcmp(argv[i], "--head-icon") == 0 && i + 1 < argc) {
            headIconPreview = std::atoi(argv[++i]);
            if (headIconPreview < -1 || headIconPreview > 7) { std::fprintf(stderr, "Invalid head icon index\n"); return 2; }
        }
        else if (std::strcmp(argv[i], "--level") == 0 && i + 1 < argc) { levelPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--background") == 0 && i + 1 < argc) { backgroundPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--far-background") == 0 && i + 1 < argc) { farBackgroundPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--level2") == 0 && i + 1 < argc) { level2Path = argv[++i]; }
        else if (std::strcmp(argv[i], "--background2") == 0 && i + 1 < argc) { background2Path = argv[++i]; }
        else if (std::strcmp(argv[i], "--far-background2") == 0 && i + 1 < argc) { farBackground2Path = argv[++i]; }
        else if (std::strcmp(argv[i], "--boss-dir") == 0 && i + 1 < argc) { bossDirPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--levels-dir") == 0 && i + 1 < argc) { levelsDirPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--enemies-dir") == 0 && i + 1 < argc) { enemiesDirPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--enter-level") == 0 && i + 1 < argc) {
            enterLevelPreview = std::atoi(argv[++i]);
            if (enterLevelPreview < 1 || enterLevelPreview > 13) { std::fprintf(stderr, "Invalid enter level\n"); return 2; }
            if (!levelImplemented(enterLevelPreview)) { std::fprintf(stderr, "That level is not ported yet\n"); return 2; }
        }
        else if (std::strcmp(argv[i], "--input-log") == 0 && i + 1 < argc) { inputLogPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--village-ui") == 0 && i + 1 < argc) { uiPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--npc-panels") == 0 && i + 1 < argc) { npcPanelPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--finish-art") == 0 && i + 1 < argc) { finishPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--save-base") == 0 && i + 1 < argc) { saveBase = argv[++i]; }
        else if (std::strcmp(argv[i], "--sound-dir") == 0 && i + 1 < argc) { soundPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--roles-dir") == 0 && i + 1 < argc) { rolesPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--role-ui") == 0 && i + 1 < argc) { roleUiPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--next-level") == 0 && i + 1 < argc) { nextLevelPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--next-background") == 0 && i + 1 < argc) { nextBackgroundPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--return-level") == 0 && i + 1 < argc) { returnLevelPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--return-background") == 0 && i + 1 < argc) { returnBackgroundPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--entry-ui") == 0 && i + 1 < argc) { entryUiPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--hud-ui") == 0 && i + 1 < argc) { hudPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--skill-effects-dir") == 0 && i + 1 < argc) { skillEffectPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--lights-dir") == 0 && i + 1 < argc) { lightPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--word-dir") == 0 && i + 1 < argc) { wordPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--bag-dir") == 0 && i + 1 < argc) { bagPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--items-dir") == 0 && i + 1 < argc) { itemPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--overboard-dir") == 0 && i + 1 < argc) { overBoardPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--pets-dir") == 0 && i + 1 < argc) { petsPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--pet-battle-dir") == 0 && i + 1 < argc) { petBattlePath = argv[++i]; }
        else if (std::strcmp(argv[i], "--pet") == 0 && i + 1 < argc) {
            // Debug/test grant: the original only hands pets out through
            // specialrole checkNewPet, which the source slice does not spawn
            // yet. ID[:LEVEL[:EXP]] mirrors the saved pet record.
            const char* spec = argv[++i];
            const char* cursor = spec;
            const auto number = [](const char*& text, long& value) {
                char* end = nullptr;
                value = std::strtol(text, &end, 10);
                if (end == text) { return false; }
                text = end;
                return true;
            };
            long id = 0, level = 1, exp = 0;
            bool valid = number(cursor, id) && findPetForm(int(id)) != nullptr;
            if (valid && *cursor == ':') { ++cursor; valid = number(cursor, level); }
            if (valid && *cursor == ':') { ++cursor; valid = number(cursor, exp); }
            valid = valid && *cursor == '\0' && level >= 1 && level <= kPetMaxLevel && exp >= 0;
            if (!valid) { std::fprintf(stderr, "Invalid pet grant: %s\n", spec); return 2; }
            petGrants.push_back(Pet{int(id), int(level), int(exp)});
        }
        else if (std::strcmp(argv[i], "--font") == 0 && i + 1 < argc) { fontPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--resource-pack") == 0 && i + 1 < argc) { packPath = argv[++i]; }
        else if (std::strcmp(argv[i], "--smoke-entry") == 0) { smokeEntry = true; }
        else if (std::strcmp(argv[i], "--smoke-netmenu") == 0) { smokeNetMenu = true; }
        else if (std::strcmp(argv[i], "--smoke-lanmenu") == 0) { smokeLanMenu = true; }
        else if (std::strcmp(argv[i], "--smoke-continue") == 0) { smokeContinue = true; }
        else if (std::strcmp(argv[i], "--smoke-help") == 0 && i + 1 < argc) {
            smokeHelp = std::atoi(argv[++i]);
            if (smokeHelp < 1 || smokeHelp > HelpBrowser::kPages) { std::fprintf(stderr, "Invalid smoke help page\n"); return 2; }
        }
        else if (std::strcmp(argv[i], "--smoke-maker") == 0) { smokeMaker = true; }
        else if (std::strcmp(argv[i], "--smoke-flow") == 0) { smokeFlow = true; }
        else if (std::strcmp(argv[i], "--smoke-flow2") == 0) { smokeFlow = true; smokeFlow2 = true; }
        else if (std::strcmp(argv[i], "--smoke-map-unimplemented") == 0) { smokeMapUnimplemented = true; }
        else if (std::strcmp(argv[i], "--experience") == 0 && i + 1 < argc) {
            char* end = nullptr;
            const long value = std::strtol(argv[++i], &end, 10);
            if (*end || value < 0 || value > 10000000) { std::fprintf(stderr, "Invalid experience\n"); return 2; }
            experiencePreview = int(value);
        }
        else if (std::strcmp(argv[i], "--smoke-exp") == 0 && i + 1 < argc) {
            char* end = nullptr;
            const long value = std::strtol(argv[++i], &end, 10);
            if (*end || value <= 0 || value > 10000000) { std::fprintf(stderr, "Invalid smoke experience\n"); return 2; }
            smokeExperience = int(value);
        }
        else if (std::strcmp(argv[i], "--fill-mp") == 0) { fillMpPreview = true; }
        else if (std::strcmp(argv[i], "--unlock-map") == 0 && i + 1 < argc) {
            char* end = nullptr;
            const long value = std::strtol(argv[++i], &end, 10);
            if (*end || value < 1 || value > 13) { std::fprintf(stderr, "Invalid map id for --unlock-map\n"); return 2; }
            debugUnlockMaps.push_back(int(value));
        }
        else if (std::strcmp(argv[i], "--smoke-skill") == 0 && i + 1 < argc) {
            smokeSkill = std::atoi(argv[++i]);
            if (smokeSkill < 1 || smokeSkill > 4) { std::fprintf(stderr, "Invalid smoke skill slot\n"); return 2; }
        }
        else if (std::strcmp(argv[i], "--smoke-bag") == 0 && i + 1 < argc) {
            smokeBag = std::atoi(argv[++i]);
            if (smokeBag < 1 || smokeBag > 2) { std::fprintf(stderr, "Invalid smoke bag mode\n"); return 2; }
        }
        else if (std::strcmp(argv[i], "--smoke-item") == 0 && i + 1 < argc) { smokeItemName = argv[++i]; }
        else if (std::strcmp(argv[i], "--smoke-defeat") == 0) { smokeDefeat = true; }
        else if (std::strcmp(argv[i], "--smoke-boss") == 0) { smokeBoss = true; }
        else if (std::strcmp(argv[i], "--smoke-kill-boss") == 0) { smokeKillBoss = true; }
        else if (std::strcmp(argv[i], "--smoke-pet") == 0) { smokePet = true; }
        else if (std::strcmp(argv[i], "--smoke-pet-battle") == 0) { smokePetBattle = true; }
        else if (std::strcmp(argv[i], "--smoke-special-pet") == 0 && i + 1 < argc) {
            specialPetSmoke = std::atoi(argv[++i]);
            if (specialPetSmoke < 1 || specialPetSmoke > 3) { std::fprintf(stderr, "Invalid special pet family\n"); return 2; }
        }
        // 联机调试入口:不开菜单直接进模式(仍需 entry-ui 资源;用于桌面自测)。
        else if (std::strcmp(argv[i], "--lan-host") == 0 && i + 1 < argc) {
            lanDebugMode = 1; lanDebugPort = std::uint16_t(std::atoi(argv[++i]));
        }
        else if (std::strcmp(argv[i], "--lan-client") == 0 && i + 2 < argc) {
            lanDebugMode = 2;
            lanDebugHost = argv[++i];
            lanDebugPort = std::uint16_t(std::atoi(argv[++i]));
        }
        // 互联网调试:--net-host SERVER:PORT / --net-client SERVER:PORT CODE。
        // 跳过菜单,直接向信令服务器登记/按房间码加入(用于桌面端联调)。
        else if (std::strcmp(argv[i], "--net-host") == 0 && i + 1 < argc) {
            lanDebugMode = 3;
            // SERVER 或 SERVER:PORT;缺省端口 24025。
            lanDebugRelayPort = 24025;
            const std::string spec = argv[++i];
            const std::size_t colon = spec.rfind(':');
            if (colon != std::string::npos) {
                const long port = std::strtol(spec.c_str() + colon + 1, nullptr, 10);
                if (port < 1 || port > 65535) { std::fprintf(stderr, "Invalid relay port\n"); return 2; }
                lanDebugRelayPort = std::uint16_t(port);
                lanDebugRelayServerBuf = spec.substr(0, colon);
                lanDebugRelayServer = lanDebugRelayServerBuf.c_str();
            } else {
                lanDebugRelayServer = argv[i];
            }
        }
        else if (std::strcmp(argv[i], "--net-client") == 0 && i + 2 < argc) {
            lanDebugMode = 4;
            lanDebugRelayPort = 24025;
            const std::string spec = argv[++i];
            const std::size_t colon = spec.rfind(':');
            if (colon != std::string::npos) {
                const long port = std::strtol(spec.c_str() + colon + 1, nullptr, 10);
                if (port < 1 || port > 65535) { std::fprintf(stderr, "Invalid relay port\n"); return 2; }
                lanDebugRelayPort = std::uint16_t(port);
                lanDebugRelayServerBuf = spec.substr(0, colon);
                lanDebugRelayServer = lanDebugRelayServerBuf.c_str();
            } else {
                lanDebugRelayServer = argv[i];
            }
            lanDebugRoomCode = argv[++i];
        }
        else { std::fprintf(stderr, "Usage: hero-road [--smoke-frames N] [--smoke-ticks N] [--capture output.bmp] [--record input.txt | --replay input.txt] [--character-sheet sheet.bmp] [--entry-ui dir] [--role-ui dir] [--hud-ui dir] [--skill-effects-dir dir] [--lights-dir dir] [--word-dir dir] [--items-dir dir] [--overboard-dir dir] [--pets-dir dir] [--pet-battle-dir dir] [--pet ID[:LEVEL[:EXP]]] [--smoke-pet] [--smoke-pet-battle] [--smoke-special-pet 1-3] [--smoke-exp N] [--unlock-map 1-13] [--font font.ttf] [--level level.yzlevel] [--background near.bmp] [--smoke-help 1-3 | --smoke-maker | --smoke-netmenu] [--lan-host PORT | --lan-client HOST PORT]\n"); return 2; }
    }
    if ((recordPath && replayPath) || (capturePath && !smokeFrames) || (backgroundPath && !levelPath) ||
        (background2Path && !level2Path) ||
        (farBackground2Path && !level2Path) ||
        (smokeBoss && (!smokeFrames || (!levelPath && !enterLevelPreview) || !campaign)) ||
        (smokeKillBoss && (!smokeFrames || !campaign)) ||
        (enterLevelPreview && (!levelsDirPath || levelPath || backgroundPath)) ||
        ((smokeEntry || smokeNetMenu) && (!smokeFrames || !entryUiPath)) ||
        (smokeContinue && (!smokeFrames || !entryUiPath || !rolesPath || !saveBase)) || (smokeFlow && (!smokeFrames || !entryUiPath || !nextLevelPath || !nextBackgroundPath)) ||
        (smokeFlow2 && (!level2Path || !background2Path)) ||
        ((smokeHelp || smokeMaker) && (!smokeFrames || !entryUiPath)) ||
        (smokeSkill && !smokeFrames) || (smokeDefeat && (!smokeFrames || !levelPath)) ||
        (smokePet && (!smokeFrames || !levelPath)) ||
        (smokePetBattle && (!smokeFrames || !levelPath)) ||
        (specialPetSmoke && (!smokeFrames || !levelPath)) ||
        (captureWinPath && !smokeFlow)) {
        std::fprintf(stderr, "Record/replay are exclusive; capture requires smoke-frames\n"); return 2;
    }
    Battle battle;
    battle.setMage(magePreview);
    Progress progress;
    bool progressError = saveBase && !loadProgress(saveBase, progress);
    if (progressError) { std::fprintf(stderr, "Cannot read progress slots; refusing to overwrite them\n"); }
    SaveGame playerSave;
    bool playerSaveError = saveBase && !loadSaveGame(saveBase, playerSave);
    if (playerSaveError) { std::fprintf(stderr, "Cannot read player save slots; refusing to overwrite them\n"); }
    InputMapping keymap;
    if (saveBase) { loadKeymap(saveBase, keymap); }
    SettingsConfig settings;
    if (saveBase) { loadSettings(saveBase, settings); }
    // gameActorDate.mapArray: a save written before map unlocking has none, so
    // rebuild the two implemented maps from its cleared flag.
    std::vector<int> unlockedMaps = playerSave.maps.empty() ? defaultMaps(playerSave.level1Cleared) : playerSave.maps;
    for (int id : debugUnlockMaps) { if (!hasMapId(unlockedMaps, id)) { unlockedMaps.push_back(id); } }
    // LAN 客机房间列表为空时绘制用占位。
    const std::vector<std::pair<NetAddress, LanAdvertiseInfo>> emptyLanRooms;

    host::log("开始加载资源包");
    // 资源包在 SDL 初始化之前打开：随后的所有贴图、音频、关卡和字体都先
    // 查包内索引，找不到时才回退到文件系统。目录 CRC 错误会记录错误，
    // 但不再直接退出：真机闪退是最难排查的失败方式，必须留下可见提示。
    std::string packStartupError;
    if (packPath) {
        std::string packError;
        if (!ResourceStore::instance().openPack(packPath, packError)) {
            std::fprintf(stderr, "Resource pack: %s\n", packError.c_str());
            host::log(("资源包打开失败：" + packError).c_str());
            packStartupError = "找不到或无法读取资源包：\n" + std::string(packPath) +
                               "\n\n请把 resources.bin 放到 SD 卡的\nswitch/hero-road/ 目录下。\n\n详细原因见 boot.log。";
        } else {
            host::log("资源包校验通过");
            std::printf("resource_pack=%s entries=%zu payload=%llu header_crc=%08x\n", packPath,
                        ResourceStore::instance().pack().entryCount(),
                        static_cast<unsigned long long>(ResourceStore::instance().pack().payloadBytes()),
                        ResourceStore::instance().pack().headerCrc());
        }
    }
    if (levelPath) {
        std::string levelText;
        if (!readTextResource(levelPath, levelText)) {
            std::fprintf(stderr, "Level load: cannot read %s\n", levelPath);
            return 2;
        }
        std::istringstream stream(levelText);
        SourceLevel level;
        std::string error;
        if (!level.read(stream, error)) { std::fprintf(stderr, "Level load: %s\n", error.c_str()); return 2; }
        battle.useSourceLevel(level, campaign);
        if (experiencePreview > 0) { battle.applySourceExperience(experiencePreview); }
        if (fillMpPreview) { battle.fillSourceMp(); }
        if (smokeItemName) {
            if (!parseSmokeItem(smokeItemName, smokeItemKind, smokeItemId)) {
                std::fprintf(stderr, "Unknown smoke item: %s\n", smokeItemName); return 2;
            }
            // Spawn after the hero has settled on the floor so the icon is not
            // behind the top-left state board in the preview capture.
            spawnSmokeItem = true;
        }
        if (campaign && (recordPath || replayPath)) { std::fprintf(stderr, "Campaign replay is not yet implemented\n"); return 2; }
        if (level.id() == 0 && (recordPath || replayPath)) {
            std::fprintf(stderr, "Village interactions are not yet included in replay state\n"); return 2;
        }
    }
    std::string previewLevelPath, previewBackgroundPath, previewFarPath;
    if (enterLevelPreview && levelsDirPath) {
        const std::string dir = std::string(levelsDirPath) + "/" + std::to_string(enterLevelPreview);
        previewLevelPath = dir + "/level.yzlevel";
        previewBackgroundPath = dir + "/near.bmp";
        previewFarPath = dir + "/far.bmp";
        std::string levelText;
        if (!readTextResource(previewLevelPath, levelText)) {
            std::fprintf(stderr, "Level set load: cannot read %s\n", previewLevelPath.c_str());
            return 2;
        }
        std::istringstream stream(levelText);
        SourceLevel level;
        std::string error;
        if (!level.read(stream, error) || level.id() != enterLevelPreview) {
            std::fprintf(stderr, "Level set load: %s\n", error.c_str()); return 2;
        }
        battle.useSourceLevel(level, true);
        if (experiencePreview > 0) { battle.applySourceExperience(experiencePreview); }
        if (fillMpPreview) { battle.fillSourceMp(); }
        if (recordPath || replayPath) {
            std::fprintf(stderr, "Campaign replay is not yet implemented\n"); return 2;
        }
    }
    FILE* replay = replayPath ? std::fopen(replayPath, "r") : nullptr;
    FILE* record = recordPath ? std::fopen(recordPath, "w") : nullptr;
    if ((replayPath && !replay) || (recordPath && !record)) {
        std::perror("input recording");
        if (replay) { std::fclose(replay); } if (record) { std::fclose(record); }
        return 2;
    }
    if (record) { std::fprintf(record, "YONGZHE_INPUT_V4_24HZ\n%016llx\n", static_cast<unsigned long long>(battle.stateHash())); }
    bool replayV2 = false, replayV3 = false;
    if (replay) {
        char header[80]{};
        unsigned long long identity = 0;
        if (!std::fgets(header, sizeof(header), replay)) { std::fprintf(stderr, "Missing replay header\n"); std::fclose(replay); return 2; }
        replayV2 = std::strcmp(header, "YONGZHE_INPUT_V2_24HZ\n") == 0;
        replayV3 = std::strcmp(header, "YONGZHE_INPUT_V3_24HZ\n") == 0;
        if ((!replayV2 && !replayV3 && std::strcmp(header, "YONGZHE_INPUT_V4_24HZ\n") != 0) ||
            std::fscanf(replay, "%llx", &identity) != 1 || identity != battle.stateHash()) {
            std::fprintf(stderr, "Replay version, cadence or initial scenario identity does not match\n"); std::fclose(replay); return 2;
        }
    }
    if (!host::initialize()) { std::fprintf(stderr, "Platform init failed\n"); return 1; }
    // 初始化多账号 SD 卡压缩存档仓库与映射表（accounts.map），并迁移旧单槽位存档。
    SaveRepository saveRepo(SaveRepository::rootDirForSaveBase(saveBase),
                            host::ensureDirTree, host::commitStorage);
    if (!saveRepo.rootDir().empty() && saveRepo.initialize(saveBase)) {
        SaveGame activeLoaded;
        const SaveRead activeRead = saveRepo.loadActive(activeLoaded);
        if (activeRead == SaveRead::Valid) {
            playerSave = std::move(activeLoaded);
            playerSaveError = false;
        } else if (activeRead == SaveRead::Invalid) {
            playerSaveError = true;
        } else if (saveRepo.table().accounts.size() > 1 ||
                   saveRepo.table().activeSlotId != "slot_01") {
            playerSave = {};
            playerSaveError = false;
        }
        unlockedMaps = playerSave.maps.empty() ? defaultMaps(playerSave.level1Cleared) : playerSave.maps;
        for (int id : debugUnlockMaps) { if (!hasMapId(unlockedMaps, id)) { unlockedMaps.push_back(id); } }
    }
    host::log("初始化 SDL 视频与手柄");
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) != 0) {
        std::fprintf(stderr, "SDL init: %s\n", SDL_GetError()); host::log("SDL 初始化失败"); ResourceStore::instance().closePack(); host::shutdown(); return 1;
    }
#ifdef __SWITCH__
    // devkitPro SDL2 内置将 Switch 手柄按 Xbox 位置映射（a:b1,b:b0），导致按物理 A 会触发
    // SDL_CONTROLLER_BUTTON_B。此处显式覆盖为 Switch 原生键位标签，保证 A 确认 / B 返回。
    SDL_GameControllerAddMapping(
        "000038f853776974636820436f6e7400,Switch Controller,"
        "a:b0,b:b1,back:b11,dpdown:b15,dpleft:b12,dpright:b14,dpup:b13,"
        "leftshoulder:b6,leftstick:b4,lefttrigger:b8,leftx:a0,lefty:a1,"
        "rightshoulder:b7,rightstick:b5,righttrigger:b9,rightx:a2,righty:a3,"
        "start:b10,x:b2,y:b3,");
#endif
    SDL_Window* window = SDL_CreateWindow("Hero Road - engine prototype", SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED, 960, 600, smokeFrames ? SDL_WINDOW_HIDDEN : SDL_WINDOW_RESIZABLE);
    host::log("窗口已创建，初始化渲染器");
    // This game has no text fields. SDL2 enables text input by default on desktop;
    // leaving IME active can consume letter key down/up events as composition.
    SDL_StopTextInput();
    SDL_Renderer* renderer = window ? SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC) : nullptr;
    if (window && !renderer) { renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE); }
    if (!renderer) {
        std::fprintf(stderr, "SDL window/renderer: %s\n", SDL_GetError());
        host::log("窗口或渲染器创建失败");
        if (window) { SDL_DestroyWindow(window); } SDL_Quit(); host::shutdown(); return 1;
    }
    host::log("窗口与渲染器就绪，开始加载界面素材");
    SDL_RenderSetLogicalSize(renderer, kStageWidth, kStageHeight);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    CharacterFrames characterFrames;
    if (characterPath && !loadCharacterFrames(renderer, characterPath, characterFrames)) {
        std::fprintf(stderr, "Character sheet must be the exported 1128x2519 BMP: %s\n", SDL_GetError());
        SDL_DestroyRenderer(renderer); SDL_DestroyWindow(window); SDL_Quit(); host::shutdown(); return 2;
    }
    SDL_Texture* background = nullptr;
    SDL_Texture* farBackground = nullptr;
    const std::string initialFarPath = !previewFarPath.empty() ? previewFarPath
        : std::string(farBackgroundPath ? farBackgroundPath : "");
    if (!initialFarPath.empty()) {
        SDL_Surface* image = loadBmpResource(initialFarPath.c_str());
        if (image && image->w == 1860 && image->h == 660) { farBackground = SDL_CreateTextureFromSurface(renderer, image); }
        if (image) { SDL_FreeSurface(image); }
        if (!farBackground) { std::fprintf(stderr, "Unable to load far background: %s\n", SDL_GetError()); }
    }
    // One 4x5 sheet per littlerole id, indexed by enemy type (1..15). The
    // original loads the clip from monster/lNmc.swf, so every ported level can
    // reuse the same sheets.
    std::array<SDL_Texture*, 16> enemySheets{};
    std::array<SDL_Texture*, 16> enemySheetsFlipped{};
    const auto loadEnemySheet = [&](int kind, const char* path) {
        if (!path || kind < 1 || kind > 15 || enemySheets[std::size_t(kind)]) { return; }
        SDL_Surface* sheet = loadBmpResource(path);
        if (sheet && sheet->w == 320 * 4 && sheet->h == 240 * 5) {
            SDL_Texture* normalTex = SDL_CreateTextureFromSurface(renderer, sheet);
            SDL_Surface* flippedSurface = createCellFlippedSurface(sheet, 320, 240);
            SDL_Texture* flippedTex = flippedSurface ? SDL_CreateTextureFromSurface(renderer, flippedSurface) : nullptr;
            if (flippedSurface) { SDL_FreeSurface(flippedSurface); }
            if (normalTex && flippedTex) {
                SDL_SetTextureBlendMode(normalTex, SDL_BLENDMODE_BLEND);
                SDL_SetTextureBlendMode(flippedTex, SDL_BLENDMODE_BLEND);
                enemySheets[std::size_t(kind)] = normalTex;
                enemySheetsFlipped[std::size_t(kind)] = flippedTex;
            } else {
                releaseTexture(normalTex);
                releaseTexture(flippedTex);
            }
        }
        if (sheet) { SDL_FreeSurface(sheet); }
        if (!enemySheets[std::size_t(kind)]) {
            std::fprintf(stderr, "Unable to load enemy sheet (l%d): %s\n", kind, path);
        }
    };
    if (enemiesDirPath) {
        for (int kind = 1; kind <= 15; ++kind) {
            char sheetPath[96];
            std::snprintf(sheetPath, sizeof(sheetPath), "%s/l%d/sheet.bmp", enemiesDirPath, kind);
            if (resourceExists(sheetPath)) { loadEnemySheet(kind, sheetPath); }
        }
    }
    const std::array<const char*, 3> enemyPaths{{enemyPath, enemy2Path, enemy3Path}};
    for (std::size_t i = 0; i < enemyPaths.size(); ++i) { loadEnemySheet(int(i) + 1, enemyPaths[i]); }
    // bossAssets[bN] holds bigroleN's pictures and its attack2 projectile.
    std::array<BossAssets, kBossIndexMax> bossAssets{};
    BossBoardAssets bossBoard;
    if (bossDirPath && !loadBossAssets(renderer, bossDirPath, bossAssets, bossBoard)) {
        std::fprintf(stderr, "Boss art is incomplete; the boss will use a placeholder\n");
    }
    const std::string initialBackgroundPath = !previewBackgroundPath.empty() ? previewBackgroundPath
        : std::string(backgroundPath ? backgroundPath : "");
    if (!initialBackgroundPath.empty()) {
        SDL_Surface* image = loadBmpResource(initialBackgroundPath.c_str());
        if (image && image->w == battle.worldWidth() && image->h == battle.worldHeight()) {
            background = SDL_CreateTextureFromSurface(renderer, image);
        }
        if (image) { SDL_FreeSurface(image); }
        if (!background) {
            std::fprintf(stderr, "Background dimensions must match the loaded level: %s\n", SDL_GetError());
            destroyCharacterFrames(characterFrames);
            for (auto*& texture : enemySheets) { releaseTexture(texture); }
            for (auto*& texture : enemySheetsFlipped) { releaseTexture(texture); }
            SDL_DestroyRenderer(renderer); SDL_DestroyWindow(window); SDL_Quit(); host::shutdown(); return 2;
        }
        SDL_SetTextureBlendMode(background, SDL_BLENDMODE_BLEND);
    }
    GameAudio audio;
    Font uiFont;
    if (fontPath && !uiFont.load(fontPath)) {
        std::fprintf(stderr, "Unable to load font: %s\n", fontPath);
    }
    std::array<SDL_Texture*, 2> roleUi{};
    std::array<SDL_Texture*, 16> rolePreviews{};
    RoleChoiceAssets roleChoice;
    if (roleUiPath) {
        const std::array<const char*, 2> names{{"role-screen.bmp", "role-previews.bmp"}};
        for (std::size_t i = 0; i < names.size(); ++i) {
            const std::string file = std::string(roleUiPath) + "/" + names[i];
            SDL_Surface* image = loadBmpResource(file.c_str());
            if (image) { roleUi[i] = SDL_CreateTextureFromSurface(renderer, image); SDL_FreeSurface(image); }
            if (roleUi[i]) { SDL_SetTextureBlendMode(roleUi[i], SDL_BLENDMODE_BLEND); }
            else { std::fprintf(stderr, "Unable to load role selection art %s: %s\n", file.c_str(), SDL_GetError()); }
        }
        const std::array<std::array<SDL_Point, 4>, 4> sizes{{
            {{{300, 510}, {300, 510}, {300, 510}, {300, 510}}},
            {{{340, 400}, {340, 400}, {340, 400}, {340, 400}}},
            {{{370, 390}, {370, 390}, {370, 390}, {370, 390}}},
            {{{320, 390}, {320, 390}, {320, 390}, {320, 390}}},
        }};
        for (int group = 0; group < 4; ++group) {
            for (int frame = 0; frame < 4; ++frame) {
                const std::string file = std::string(roleUiPath) + "/" + kPreviewFiles[group] + std::to_string(frame + 1) + ".bmp";
                rolePreviews[group * 4 + frame] = loadEntryTexture(renderer, file, sizes[group][frame].x, sizes[group][frame].y);
            }
        }
        if (!loadRoleChoiceAssets(renderer, roleUiPath, roleChoice)) {
            std::fprintf(stderr, "Role choice icons are incomplete; rebuild the source slice\n");
        }
    }
    HudAssets hud;
    if (hudPath && !loadHudAssets(renderer, hudPath, hud)) {
        std::fprintf(stderr, "Combat HUD art is incomplete: %s\n", hudPath);
        SDL_DestroyRenderer(renderer); SDL_DestroyWindow(window); SDL_Quit(); host::shutdown(); return 2;
    }
    SkillEffectAssets skillEffects;
    if (skillEffectPath && !loadSkillEffectAssets(renderer, skillEffectPath, skillEffects)) {
        std::fprintf(stderr, "Mage projectile frames are incomplete: %s\n", skillEffectPath);
    }
    LightAssets lightAssets;
    if (lightPath && !loadLightAssets(renderer, lightPath, lightAssets)) {
        std::fprintf(stderr, "Light effect frames are incomplete: %s\n", lightPath);
    }
    WordAssets wordAssets;
    if (wordPath && !loadWordAssets(renderer, wordPath, wordAssets)) {
        std::fprintf(stderr, "Damage number art is incomplete: %s\n", wordPath);
    }
    BagAssets bagAssets;
    if (bagPath && !loadBagAssets(renderer, bagPath, bagAssets)) {
        std::fprintf(stderr, "Bag UI art is incomplete: %s\n", bagPath);
    }
    ItemAssets itemAssets;
    if (itemPath && !loadItemAssets(renderer, itemPath, itemAssets)) {
        std::fprintf(stderr, "Dropped-item art is incomplete: %s\n", itemPath);
    }
    OverBoardAssets overBoard;
    if (overBoardPath && !loadOverBoardAssets(renderer, overBoardPath, overBoard)) {
        std::fprintf(stderr, "Defeat board art is incomplete: %s\n", overBoardPath);
    }
    EntryAssets entryAssets;
    if (entryUiPath && !loadEntryAssets(renderer, entryUiPath, entryAssets)) {
        SDL_DestroyRenderer(renderer); SDL_DestroyWindow(window); SDL_Quit(); host::shutdown(); return 2;
    }
    std::array<SDL_Texture*, 3> ui{};
    MapButtonAssets mapButtons;
    MapButtonState mapButtonState;
    std::array<SDL_Texture*, 2> finish{};
    if (finishPath) {
        const std::array<const char*, 2> names{{"win.bmp", "door.bmp"}};
        for (std::size_t i = 0; i < names.size(); ++i) {
            const std::string file = std::string(finishPath) + "/" + names[i];
            SDL_Surface* image = loadBmpResource(file.c_str());
            if (image && ((i == 0 && image->w == 4000 && image->h == 2050) || (i == 1 && image->w == 408 && image->h == 1080))) { finish[i] = SDL_CreateTextureFromSurface(renderer, image); }
            if (image) { SDL_FreeSurface(image); }
            if (finish[i]) { SDL_SetTextureBlendMode(finish[i], SDL_BLENDMODE_BLEND); }
            else { std::fprintf(stderr, "Unable to load finish animation %s: %s\n", file.c_str(), SDL_GetError()); }
        }
    }
    std::array<SDL_Texture*, 3> npcPanels{};
    if (npcPanelPath) {
        const std::array<const char*, 3> names{{"pet.bmp", "equipment.bmp", "equipment-help.bmp"}};
        for (std::size_t i = 0; i < names.size(); ++i) {
            const std::string file = std::string(npcPanelPath) + "/" + names[i];
            SDL_Surface* image = loadBmpResource(file.c_str());
            if (image) { npcPanels[i] = SDL_CreateTextureFromSurface(renderer, image); SDL_FreeSurface(image); }
            if (npcPanels[i]) { SDL_SetTextureBlendMode(npcPanels[i], SDL_BLENDMODE_BLEND); }
            else { std::fprintf(stderr, "Unable to load NPC panel %s: %s\n", file.c_str(), SDL_GetError()); }
        }
    }
    PetAssets petAssets;
    if (petsPath && !loadPetAssets(renderer, petsPath, petAssets)) {
        std::fprintf(stderr, "Pet panel assets are incomplete: %s\n", petsPath);
    }
    PetBattleAssets petBattle;
    if (petBattlePath) {
        petBattle.dir = petBattlePath;
        petBattle.available = true;
        loadPetBattleExtras(renderer, petBattle);
    }
    if (uiPath) {
        const std::array<const char*, 3> names{{"npc1mc.bmp", "npc2mc.bmp", "bigMap.bmp"}};
        for (std::size_t i = 0; i < ui.size(); ++i) {
            const std::string file = std::string(uiPath) + "/" + names[i];
            SDL_Surface* image = loadBmpResource(file.c_str());
            if (image) { ui[i] = SDL_CreateTextureFromSurface(renderer, image); SDL_FreeSurface(image); }
            if (ui[i]) { SDL_SetTextureBlendMode(ui[i], SDL_BLENDMODE_BLEND); }
            else { std::fprintf(stderr, "Unable to load %s: %s\n", file.c_str(), SDL_GetError()); }
        }
        for (std::size_t i = 0; i < mapButtons.buttons.size(); ++i) {
            const std::string file = std::string(uiPath) + "/bigMapBtn" + std::to_string(i + 1) + ".bmp";
            SDL_Surface* image = loadBmpResource(file.c_str());
            if (image) {
                mapButtons.boxes[i] = captureButtonHitArea(image, mapButtons.hitMasks[i], mapButtons.maskWidths[i]);
                mapButtons.buttons[i] = SDL_CreateTextureFromSurface(renderer, image);
                SDL_FreeSurface(image);
            }
            if (mapButtons.buttons[i]) { SDL_SetTextureBlendMode(mapButtons.buttons[i], SDL_BLENDMODE_BLEND); }
            else { std::fprintf(stderr, "Unable to load %s: %s\n", file.c_str(), SDL_GetError()); }
        }
        int loadedButtons = 0;
        for (auto* texture : mapButtons.buttons) { if (texture) { ++loadedButtons; } }
        std::printf("map_buttons=%d\n", loadedButtons);
    }
    if (soundPath && !audio.open(soundPath)) { std::fprintf(stderr, "Audio unavailable: %s\n", SDL_GetError()); }
    if (battle.sourceScene() && battle.sourceScene()->campaign() && !entryUiPath) {
        const int id = battle.sourceScene()->level().id();
        audio.music(id == 3 ? GameAudio::MusicLevel2 : id == 12 ? GameAudio::MusicLevel3 : GameAudio::MusicLevel1);
    }
    SDL_GameController* controller = nullptr;
    SDL_GameController* controller2 = nullptr;
    const auto openController = [&]() {
        for (int i = 0; !controller && i < SDL_NumJoysticks(); ++i) {
            if (SDL_IsGameController(i)) { controller = SDL_GameControllerOpen(i); }
        }
        // P2 手柄:尽量打开第 2 个手柄(第 0 个已给 P1)。
        for (int i = 1; !controller2 && i < SDL_NumJoysticks(); ++i) {
            if (SDL_IsGameController(i) && SDL_GameControllerFromPlayerIndex(i) != controller) {
                controller2 = SDL_GameControllerOpen(i);
            }
        }
    };
    openController();
    Actor previous = battle.player();
    int previousCamera = battle.sourceScene() ? battle.sourceScene()->cameraX() : 0;
    Input input;
    // 双人 P2 输入:独立边级。默认复用与 P1 相同的键位映射(第二个控制器或
    // 相同键盘键),用不同的人控制时需换手柄/分键。双人未激活时为闲置。
    Input inputCoop;
    Village village;
    AppScene appScene = entryAssets.background != nullptr ? AppScene::Entry : AppScene::Play;
    RoleSelection role;
    if (femalePreview) { role.setFemale(true); }
    role.setAppearance(appearancePreview);
    role.setMage(magePreview);
    int headIcon = headIconPreview; // symbol 108 frame: appearance, +4 for female
    RolePreviewMotion previewMotion;
    std::string roleName = "HERO";
    int comboHits = 0, comboTimer = 0;
    float comboAlpha = 0.0f;
    int lastHitEvents = battle.hitEvents();
    EntryMenu entryMenu;
    entryMenu.setHasSave(!playerSaveError && playerSave.generation > 0);
    // Main.isBegin: only a started game may write saveDate. Sitting on the
    // entry menu (or previewing the village) must not clobber an existing save
    // with the CLI default career.
    bool sessionStarted = false;
    // 本地双人标志:从主菜单「双人游戏」- 新游戏 开启。开启后所有场景重新创建
    // 时都会带上 P2 主角。
    bool coopActive = false;
    // 局域网联机(M3)。会话在进入关卡后绑定:场景重建 => 新会话抓初始快照。
    // 主机本地决定关卡并把 START_GAME 发给客机;客机按 START_GAME 载入同一关卡
    // 后绑定会话,两边从 tick 0 用同一份输入跑同一条确定性时间线。
    UdpTransport lanTransport;
    std::unique_ptr<LockstepSession> lanSession;
    std::unique_ptr<LanHost> lanHost;
    std::unique_ptr<LanClient> lanClient;
    int lanMode = 0;              // 0 未联机,1 主机,2 客机
    std::uint32_t lanLastDiscoverMs = 0;
    std::string lanStatus;        // 局域网菜单页的状态提示
    // 创建/加入房间时只有握手对象;真正开赛(主机进关卡/客机收到 START_GAME)
    // 时才创建会话并绑定。
    int lanPendingLevel = 0;      // 客机:START_GAME 指定的关卡;主机:待开赛关卡
    // 主机已创建房间、正等客机握手进关。用显式标志而不是 appScene==Entry:
    // 无 --entry-ui 时无头启动的初始场景就是 Play,不能拿菜单场景当等待状态。
    bool lanHostWaitingJoin = false;
    // 本端要绑定的 UDP 端口。局域网主机用游戏发现端口 24024(客机的广播探测
    // 才能命中);客机/互联网模式改用随机临时端口(0),否则同一台机器上再开
    // 一个客户端会抢占 24024 导致 bind 失败,也避免与主机自己冲突。
    std::uint16_t lanBindPort = 24024;
    LanProfile lanProfileSelf;    // 本端档案(名字/职业/外观),握手时发送
    // 互联网联机(M4)。信令/中继服务器撮合房间;打洞成功则直连,失败则走中继。
    // 底层字节仍由 lanTransport(UdpTransport)收发;relayTransport 在其上做
    // 打洞与中继封装,对 LanHost/LanClient 完全透明。
    std::unique_ptr<RelayTransport> lanRelay;
    std::string lanRoomCode;                 // 本端房间码(主机分配/客机输入)
    std::string lanSignalStatus;             // 信令页状态提示
    std::uint32_t lanSignalRequestMs = 0;    // 上次发送信令请求的时间(重试用)
    int lanSignalPhase = 0;                  // 0 空闲,1 等待 ROOM_CREATED,2 等待 PEER_ENDPOINT
    NetAddress lanSignalServer;              // 服务器端点
    std::string lanEnteredCode;              // 客机输入的房间码(规范化后)
    // 下列助手在 activateEntry/enterLevel 中调用,但它们的定义位置更靠后
    // (需要用到 enterLevel 等闭包)。用 std::function 前向声明,定义在下面。
    std::function<bool()> ensureLanTransport;
    std::function<void()> lanStartHostLevelCb;   // 主机进关卡后发 START_GAME
    std::function<void()> lanPollAndSync;        // 每帧处理 LAN 收发与推进
    // 菜单动作(定义在 LAN 助手块,activateEntry 中调用)。
    std::function<void()> lanMenuCreateRoom;
    std::function<void()> lanMenuJoinRoom;
    std::function<void()> lanMenuSelectRoom;
    // 互联网(M4)菜单动作与信令轮询(定义在 LAN 助手块)。
    std::function<void()> lanMenuNetHostRoom;
    std::function<void()> lanMenuNetJoinRoom;
    std::function<void()> lanMenuNetConnect;
    std::function<void()> lanSignalPoll;
    std::function<void()> lanStopAll;
    EntryOverlay entryOverlay = EntryOverlay::None;
    HelpBrowser helpBrowser;
    if ((smokeHelp || smokeMaker) && !entryAssets.overlaysReady) {
        std::fprintf(stderr, "Smoke help/maker requested but the exported pages are missing\n"); return 2;
    }
    if (smokeHelp) { helpBrowser.show(); helpBrowser.setPage(smokeHelp); entryOverlay = EntryOverlay::Help; }
    else if (smokeMaker) { entryOverlay = EntryOverlay::Maker; }
    bool entryPressed = false;
    int entryPressedIndex = -1;
    const char* entryNotice = nullptr;
    int entryNoticeFrames = 0;
    int flowStage = kFlowEntry;
    FixedClock clock(kLogicHz);
    bool running = true;
    PauseState pause;
    KeyMapUiState keyMapUi;
    SettingsUiState settingsUi;
    SaveAccountUiState saveAccUi;
    BagState bag;
    PetPanelState petPanel;
    GameOverState gameOver;
    TipBannerState petTip;
#ifdef __SWITCH__
    bool gamepadMode = true;
#else
    bool gamepadMode = false;
#endif
    int roleCursor = 4;
    int mapCursor = 0;
    PadStickNav stickNav;
    // 无头自测(--smoke-frames/--smoke-ticks)不看真实窗口焦点:双进程联调时后开
    // 的窗口会抢走先开窗口的焦点,导致先启动的一端被自动暂停、根本不跑 tick,
    // 联机自测永远停在 tick 0。真实游玩时仍按窗口焦点暂停。
    pause.focused = smokeFrames || smokeTicks || (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS);
    FILE* inputLog = inputLogPath ? std::fopen(inputLogPath, "w") : nullptr;
    if (inputLogPath && !inputLog) { std::perror("input log"); }
    int frameCount = 0, result = 0;
    bool capturedWin = false;
    Uint64 last = SDL_GetPerformanceCounter();
    const double frequency = double(SDL_GetPerformanceFrequency());
    std::vector<Timing> samples;
    const auto entryPageIndex = [&]() {
        // Main.showOnePlayMenu: menu3 (with Continue) only when checkDate(1)
        // finds a save; otherwise menu2 (New Game / Back).
        if (entryMenu.page() == EntryPage::Single) { return entryMenu.hasSave() ? 2 : 1; }
        return entryMenu.page() == EntryPage::Two ? 2 : 0;
    };
    // 联机子菜单(局域网/互联网)都使用独立的文本布局,不是原版按钮贴图。
    // 这里命中区(entryButtonCount==0)与绘制(drawLanMenuPage)共用一个判断。
    const auto lanPageActive = [&]() {
        return entryMenu.page() == EntryPage::LanMenu || entryMenu.page() == EntryPage::LanClient ||
               entryMenu.page() == EntryPage::NetMenu || entryMenu.page() == EntryPage::NetClient ||
               entryMenu.page() == EntryPage::LanRoom;
    };
    const auto entryButtons = [&]() -> const EntryButton* {
        if (lanPageActive()) { return entryAssets.twoButtons.data(); }
        const int page = entryPageIndex();
        return page == 0 ? entryAssets.mainButtons.data() : page == 1 ? entryAssets.singleButtons.data() : entryAssets.twoButtons.data();
    };
    // 当前页实际可交互的按钮数量;局域网页为 0(用文本行命中区单独处理)。
    const auto entryButtonCount = [&]() {
        return lanPageActive() ? 0 : entryMenu.itemCount();
    };
    const auto notice = [&](const char* message) { entryNotice = message; entryNoticeFrames = 72; };
    // saveDealer.saveDate / tempDate: the save stores the career growth and
    // the character-creation choices, so Continue can rebuild the role sheet.
    // It is written on every level transition (enter, clear/return) and on
    // quit; a defeat restores the last copy instead.
    const auto persistPlayer = [&]() {
        if (!saveBase || playerSaveError || !battle.sourceScene() || record || replay) { return; }
        SaveGame out = battle.sourceScene()->saveGame();
        out.generation = playerSave.generation;
        out.active = playerSave.active;
        out.level1Cleared = progress.level1Cleared;
        out.maps = unlockedMaps;
        out.female = role.female();
        out.appearance = role.appearance();
        bool saved = false;
        if (!saveRepo.rootDir().empty()) {
            saved = saveRepo.saveActive(out, "", nullptr);
        } else {
            saved = saveSaveGame(saveBase, out);
        }
        if (!saved) {
            playerSaveError = true;
            std::fprintf(stderr, "Failed to save player state\n");
        } else {
            playerSave = out;
            entryMenu.setHasSave(true);
        }
    };
    // Main.continueGame: gameLevel = 0, beginFight with saveDealer.tempDate.
    // The port rebuilds the village scene with the saved career and restores
    // the stored growth, equipment, bag, materials and pets.
    const auto continueGame = [&]() {
        if (playerSaveError) { notice("SAVE ERROR"); return; }
        if (playerSave.generation == 0) { notice("NO SAVED GAME"); return; }
        if (!battle.sourceScene() || battle.sourceScene()->level().id() != 0) { notice("NO VILLAGE SCENE"); return; }
        if (!rolesPath) { notice("ROLE ART IS NOT AVAILABLE"); return; }
        const std::string path = std::string(rolesPath) + "/" + (playerSave.female ? "f" : "m") +
            std::to_string(playerSave.appearance) + (playerSave.mage ? "/character-sheet-mage.bmp" : "/character-sheet.bmp");
        if (!loadCharacterFrames(renderer, path.c_str(), characterFrames)) {
            notice("SAVED ROLE ART IS MISSING");
            std::fprintf(stderr, "Unable to load the saved role sheet: %s\n", path.c_str());
            return;
        }
        role.setFemale(playerSave.female);
        role.setAppearance(playerSave.appearance);
        role.setMage(playerSave.mage);
        battle.setMage(playerSave.mage);
        headIcon = (playerSave.female ? 4 : 0) + (playerSave.appearance - 1);
        const SourceLevel current = battle.sourceScene()->level();
        const bool currentCampaign = battle.sourceScene()->campaign();
        battle.useSourceLevel(current, currentCampaign);
        if (!battle.sourceScene()->applySaveGame(playerSave)) {
            notice("SAVED GAME IS INCOMPATIBLE");
            std::fprintf(stderr, "Saved player state does not match the continued village scene\n");
            return;
        }
        unlockedMaps = playerSave.maps.empty() ? defaultMaps(playerSave.level1Cleared) : playerSave.maps;
        for (int id : debugUnlockMaps) { if (!hasMapId(unlockedMaps, id)) { unlockedMaps.push_back(id); } }
        sessionStarted = true;
        previous = battle.player();
        previousCamera = battle.sourceScene()->cameraX();
        appScene = AppScene::Play;
        SDL_StopTextInput();
        village.close(); village.releaseUp();
        bag.open = false; bag.mode = 0;
        input.clear(); clock.reset();
        audio.play(GameAudio::Select);
    };
    // Original help button matrices (from export_help_maker.py) and the visible
    // part of the maker close button. Return 1 = prev, 2 = next, 3 = close.
    const auto overlayButtonAt = [&](float x, float y) -> int {
        if (entryOverlay == EntryOverlay::Help) {
            if (x >= 368.75f && x < 486.25f && y >= 517.2f && y < 574.85f) { return 1; }
            if (x >= 576.7f && x < 694.2f && y >= 517.2f && y < 574.85f) { return 2; }
            if (x >= 754.05f && x < 812.95f && y >= 517.15f && y < 548.6f) { return 3; }
        } else if (entryOverlay == EntryOverlay::Maker) {
            if (x >= 918.0f && x < 960.0f && y >= 38.0f && y < 112.0f) { return 3; }
        }
        return 0;
    };
    const auto beginRoleSelection = [&]() {
        bool previewsReady = true;
        for (SDL_Texture* texture : rolePreviews) { previewsReady = previewsReady && texture; }
        if (!roleUi[0] || !previewsReady || !roleChoice.ready || !rolesPath) {
            notice("ROLE ART IS NOT AVAILABLE");
            std::fprintf(stderr, "Role selection needs --role-ui (screen, previews and choice icons) and --roles-dir\n");
            return false;
        }
        appScene = AppScene::RoleSelect;
        roleCursor = 4;
        previewMotion = RolePreviewMotion{};
#ifndef __SWITCH__
        SDL_StartTextInput();
#endif
        audio.play(GameAudio::Select); clock.reset(); input.clear();
        return true;
    };
    const auto confirmRole = [&]() {
        if (!(appScene == AppScene::RoleSelect) || !rolesPath) { return false; }
        if (roleName.empty()) {
            notice("ENTER A NAME");
            return false;
        }
        // Mage sheets use the same 44-frame grid and origin as the warrior
        // sheet; only the starter dress/weapon layers differ.
        const std::string path = std::string(rolesPath) + "/" + (role.female() ? "f" : "m") + std::to_string(role.appearance()) +
            (role.mage() ? "/character-sheet-mage.bmp" : "/character-sheet.bmp");
        if (!loadCharacterFrames(renderer, path.c_str(), characterFrames)) {
            notice(role.mage() ? "MAGE ART IS MISSING" : "ROLE ART IS MISSING");
            std::fprintf(stderr, "Unable to load chosen role: %s\n", path.c_str());
            return false;
        }
        appScene = AppScene::Play; SDL_StopTextInput();
        sessionStarted = true;
        // creatRoleMc: a new character's mapArray starts with ["1"].
        unlockedMaps = defaultMaps(false);
        for (int id : debugUnlockMaps) { if (!hasMapId(unlockedMaps, id)) { unlockedMaps.push_back(id); } }
        battle.setMage(role.mage());
        headIcon = (role.female() ? 4 : 0) + (role.appearance() - 1);
        // Rebuild the village scene with the chosen career so HP/MP and the
        // HUD reflect the new character before the first level is entered.
        if (battle.sourceScene()) {
            const SourceLevel current = battle.sourceScene()->level();
            battle.useSourceLevel(current, battle.sourceScene()->campaign());
            if (coopActive) { battle.sourceScene()->setCoop(true); }
            previous = battle.player();
            previousCamera = battle.sourceScene()->cameraX();
        }
        audio.play(GameAudio::Select); clock.reset(); input.clear();
        return true;
    };
    const auto activateEntry = [&]() {
        const EntryPage pageBefore = entryMenu.page();
        const EntryCommand command = entryMenu.activate();
        audio.play(GameAudio::Select); clock.reset(); input.clear();
        // 房间等待页"取消":停掉正在进行的联机握手/信令,回到模式选择页。
        if (pageBefore == EntryPage::LanRoom && command == EntryCommand::Back) {
            if (lanStopAll) { lanStopAll(); }
            lanStatus.clear();
            return;
        }
        if (command == EntryCommand::OpenSingle || command == EntryCommand::OpenTwo ||
            command == EntryCommand::OpenLan || command == EntryCommand::OpenNet ||
            command == EntryCommand::Back) { return; }
        if (command == EntryCommand::NewGame && pageBefore == EntryPage::Single) { beginRoleSelection(); return; }
        if (command == EntryCommand::Continue && pageBefore == EntryPage::Single) { continueGame(); return; }
        // 双人游戏:新游戏直接用战士 P1(跳过选角),P2 由第二手柄/独立按键驱动。
        // 与单人逻辑复用村庄/关卡流程,仅开启 coopActive。
        if (command == EntryCommand::NewGame && pageBefore == EntryPage::Two) {
            coopActive = true;
            beginRoleSelection();
            return;
        }
        // 局域网模式选择:0 创建房间,1 加入房间(客户页由扫描结果填充)。
        if (pageBefore == EntryPage::LanMenu) {
            if (command == EntryCommand::LanHostRoom) { if (lanMenuCreateRoom) { lanMenuCreateRoom(); } }
            else if (command == EntryCommand::LanClientFind) { if (lanMenuJoinRoom) { lanMenuJoinRoom(); } }
            return;
        }
        // 客机:选中某个已发现房间后发起加入。
        if (pageBefore == EntryPage::LanClient && command == EntryCommand::LanStart) {
            if (lanMenuSelectRoom) { lanMenuSelectRoom(); }
            return;
        }
        // 互联网(M4):创建房间(向信令服务器登记)/ 输入房间码加入。
        if (pageBefore == EntryPage::NetMenu) {
            if (command == EntryCommand::NetHostRoom) { if (lanMenuNetHostRoom) { lanMenuNetHostRoom(); } }
            else if (command == EntryCommand::NetJoinRoom) { if (lanMenuNetJoinRoom) { lanMenuNetJoinRoom(); } }
            return;
        }
        if (pageBefore == EntryPage::NetClient && command == EntryCommand::NetConnect) {
            if (lanMenuNetConnect) { lanMenuNetConnect(); }
            return;
        }
        if (command == EntryCommand::Settings) {
            entryOverlay = EntryOverlay::KeyMap;
            openKeyMapOverlay(controller, keyMapUi, gamepadMode);
            return;
        }
        if ((command == EntryCommand::Help || command == EntryCommand::Maker) && entryAssets.overlaysReady) {
            if (command == EntryCommand::Help) { helpBrowser.show(); entryOverlay = EntryOverlay::Help; }
            else { entryOverlay = EntryOverlay::Maker; }
            return;
        }
        notice("NOT AVAILABLE IN THIS BUILD");
    };
    // saveDealer.tempDate is shared by every fight scene in the original, so
    // entering a level keeps the live growth/equipment/bag. useSourceLevel
    // reseeds a scene, therefore the live save is copied across here. A defeat
    // restores the last persisted copy instead (Main.deleteGame(false) clones
    // saveDate back into tempDate).
    const auto switchScene = [&](const SourceLevel& level, bool campaignLevel, bool carry, const SaveGame* restore) {
        SaveGame carried;
        if (carry && battle.sourceScene()) { carried = battle.sourceScene()->saveGame(); }
        battle.useSourceLevel(level, campaignLevel);
        // 双人:每个场景都启用 P2 主角。
        if (coopActive) { battle.sourceScene()->setCoop(true); }
        if (restore) {
            if (restore->generation > 0 && !battle.sourceScene()->applySaveGame(*restore)) {
                std::fprintf(stderr, "Saved player state does not match the re-entered scene\n");
            }
        } else if (carry && !battle.sourceScene()->applySaveGame(carried)) {
            std::fprintf(stderr, "Unable to carry player state into the next scene\n");
        }
        previous = battle.player();
    };
    const auto setFarBackground = [&](const char* path) {
        if (!path) { return true; }
        SDL_Surface* image = loadBmpResource(path);
        SDL_Texture* texture = nullptr;
        if (image && image->w == 1860 && image->h == 660) { texture = SDL_CreateTextureFromSurface(renderer, image); }
        if (image) { SDL_FreeSurface(image); }
        if (!texture) { std::fprintf(stderr, "Unable to load far background: %s\n", path); return false; }
        if (farBackground) { SDL_DestroyTexture(farBackground); }
        farBackground = texture;
        return true;
    };
    // levelDate.bgMusic: music1 for lvDate1/2/11, music2 for lvDate3 and
    // music3 for lvDate12.
    const auto levelMusicClip = [](int levelId) {
        return levelId == 3 ? GameAudio::MusicLevel2 : levelId == 12 ? GameAudio::MusicLevel3 : GameAudio::MusicLevel1;
    };
    // <levels-dir>/<id>/ holds the exported grid and both background layers.
    // Levels 1/2 keep their legacy flags so the existing smoke runs are unchanged.
    const auto levelAssetPaths = [&](int levelId, std::string& levelFile, std::string& nearFile, std::string& farFile) {
        if (levelsDirPath && levelImplemented(levelId)) {
            const std::string dir = std::string(levelsDirPath) + "/" + std::to_string(levelId);
            levelFile = dir + "/level.yzlevel";
            nearFile = dir + "/near.bmp";
            farFile = dir + "/far.bmp";
            // The source registry can know a level before its exported grid and
            // art exist. An installed package without levels-dir must still
            // report such a map as unimplemented instead of a silent dead click.
            if (resourceExists(levelFile) && resourceExists(nearFile) &&
                resourceExists(farFile)) { return true; }
        }
        if (levelId == 2 && level2Path && background2Path) {
            levelFile = level2Path; nearFile = background2Path;
            farFile = farBackground2Path ? farBackground2Path : "";
            return true;
        }
        if (levelId == 1 && nextLevelPath && nextBackgroundPath) {
            levelFile = nextLevelPath; nearFile = nextBackgroundPath;
            farFile = farBackgroundPath ? farBackgroundPath : "";
            return true;
        }
        return false;
    };
    const auto enterLevel = [&](int levelId) {
        std::string levelFile, nearFile, farFile;
        if (village.view() != VillageView::Map || !hasMapId(unlockedMaps, levelId) || record || replay ||
            !levelAssetPaths(levelId, levelFile, nearFile, farFile)) { return false; }
        SourceLevel next; std::string error;
        std::string levelText;
        std::istringstream stream(readTextResource(levelFile, levelText) ? levelText : std::string());
        SDL_Surface* image = loadBmpResource(nearFile);
        bool entered = false;
        if (next.read(stream, error) && next.id() == levelId && image && image->w == next.pixelWidth() && image->h == next.pixelHeight()) {
            SDL_Texture* texture = SDL_CreateTextureFromSurface(renderer, image);
            if (texture) {
                if (background) { SDL_DestroyTexture(background); }
                background = texture; SDL_SetTextureBlendMode(background, SDL_BLENDMODE_BLEND);
                setFarBackground(farFile.empty() ? nullptr : farFile.c_str());
                switchScene(next, campaign, true, nullptr);
                // 联机主机:本地确定关卡后,通知客机同一关卡并绑定主机会话。
                if (lanMode == 1 && lanStartHostLevelCb) { lanStartHostLevelCb(); }                previousCamera = 0; village.close(); input.clear(); clock.reset();
                comboHits = 0; comboTimer = 0; comboAlpha = 0.0f; lastHitEvents = battle.hitEvents(); entered = true;
                audio.music(levelMusicClip(levelId)); audio.play(GameAudio::Select);
                // Every level transition writes the carried career so a quit
                // or defeat returns to the state at the level entrance.
                persistPlayer();
                std::printf("level_enter=%d boss=%d\n", levelId, int(battle.sourceScene() != nullptr));
            }
        } else { std::fprintf(stderr, "Unable to enter level %d: %s\n", levelId, error.c_str()); }
        if (image) { SDL_FreeSurface(image); }
        return entered;
    };
    // ---------------------------------------------------------------------
    // 局域网联机编排(M3)。设计要点:
    //   1. 握手与开赛分离:创建房间/扫描加入只建立 LanHost/LanClient;
    //   2. 主机进关卡 -> 发 START_GAME(关卡/种子/双方档案)-> 绑定新会话;
    //   3. 客机收到 START_GAME -> 载入同一关卡 -> 绑定新会话;
    //   4. 之后每帧 publishInput + poll + advance,输入/哈希/快照都由会话层负责。
    const auto makeLanProfile = [&]() {
        LanProfile profile;
        profile.name = roleName;
        profile.mage = role.mage();
        profile.female = role.female();
        profile.appearance = role.appearance();
        return profile;
    };
    const auto lanResourceCrc = [&]() {
        return ResourceStore::instance().packActive() ? ResourceStore::instance().pack().headerCrc() : 0u;
    };
    // 新建会话(关卡重建后)。会话构造时立即抓初始快照。
    const auto rebindLanSession = [&](int localPlayer) {
        NetConfig config;
        config.localPlayer = localPlayer;
        config.playerCount = 2;
        config.inputDelayTicks = 2;
        config.rollbackWindowTicks = 120;
        config.maxSnapshotBytes = 512 * 1024;
        GameHooks hooks;
        hooks.tickFn = [&](const PlayerInputs& frames) {
            if (battle.sourceScene()) { battle.sourceScene()->tickCoop(frames); }
        };
        hooks.stateHashFn = [&]() {
            return battle.sourceScene() ? battle.sourceScene()->coopStateHash() : 0ull;
        };
        hooks.saveFn = [&]() {
            std::vector<std::uint8_t> bytes;
            if (battle.sourceScene()) { battle.sourceScene()->captureSnapshot(bytes); }
            return bytes;
        };
        hooks.restoreFn = [&](const std::vector<std::uint8_t>& bytes) {
            return battle.sourceScene() && battle.sourceScene()->applySnapshot(bytes);
        };
        lanSession = std::make_unique<LockstepSession>(config, hooks);
        if (lanHost) { lanHost->setSession(*lanSession); }
        if (lanClient) { lanClient->setSession(*lanSession); }
        // 联机时双方都由会话喂双输入,场景必须是双人模式。
        if (battle.sourceScene()) { battle.sourceScene()->setCoop(true); }
    };
    // 载入联机关卡并绑定会话。localPlayer:主机 0、客机 1。会话在场景就位后
    // 创建,保证初始快照来自正确场景。
    // 载入联机关卡并绑定会话。localPlayer:主机 0、客机 1。会话在场景就位后
    // 创建,保证初始快照来自正确场景。联机强制双方使用同一职业(战士),否则
    // 两端会构造出不同的 SourceScene 初始状态,哈希从第 0 tick 起就分歧。
    const auto loadLanLevel = [&](int levelId, int localPlayer) {
        std::string levelFile, nearFile, farFile;
        std::string levelText;
        battle.setMage(false);
        role.setMage(false);
        if (!levelAssetPaths(levelId, levelFile, nearFile, farFile)) {
            std::fprintf(stderr, "LAN: level %d assets missing\n", levelId);
            return false;
        }
        if (levelFile.empty() || !readTextResource(levelFile, levelText)) {
            std::fprintf(stderr, "LAN: level %d text missing\n", levelId);
            return false;
        }
        SourceLevel next; std::string error;
        std::istringstream stream(levelText);
        SDL_Surface* image = loadBmpResource(nearFile);
        bool entered = false;
        if (next.read(stream, error) && next.id() == levelId && image &&
            image->w == next.pixelWidth() && image->h == next.pixelHeight()) {
            SDL_Texture* texture = SDL_CreateTextureFromSurface(renderer, image);
            if (texture) {
                if (background) { SDL_DestroyTexture(background); }
                background = texture; SDL_SetTextureBlendMode(background, SDL_BLENDMODE_BLEND);
                setFarBackground(farFile.empty() ? nullptr : farFile.c_str());
                // 联机开新的双人局:不继承单机存档,双方都用同一份战士初始状态。
                switchScene(next, true, false, nullptr);
                rebindLanSession(localPlayer);
                previousCamera = 0; village.close(); village.releaseUp(); input.clear(); clock.reset();
                comboHits = 0; comboTimer = 0; comboAlpha = 0.0f; lastHitEvents = battle.hitEvents();
                audio.music(levelMusicClip(levelId)); entered = true;
                std::printf("lan_level_loaded=%d slot=%d\n", levelId, localPlayer);
            }
        } else { std::fprintf(stderr, "LAN level load failed (%d): %s\n", levelId, error.c_str()); }
        if (image) { SDL_FreeSurface(image); }
        return entered;
    };
    // 主机:进入联机关卡并通知客机。
    const auto lanStartHostLevel = [&](int levelId) {
        // 局域网主机是 lanMode==1;互联网主机是 lanMode==3(打洞完成后同样进入关卡)。
        if (!((lanMode == 1 || lanMode == 3) && lanHost)) { return; }
        if (!loadLanLevel(levelId, 0)) { return; }
        lanHost->setLevel(levelId);
        lanHost->sendStartGame(lanProfileSelf, levelId);
        std::printf("lan_host_level=%d\n", levelId);
    };
    // 前向声明的回调在定义完成后绑定。
    ensureLanTransport = [&]() {
        if (lanTransport.isOpen()) { return true; }
        std::string error;
        if (!lanTransport.open(lanBindPort, &error)) {
            lanStatus = "network unavailable: " + error;
            std::fprintf(stderr, "LAN transport open failed: %s\n", error.c_str());
            notice("NETWORK UNAVAILABLE");
            return false;
        }
        std::printf("lan_transport_open port=%u\n", unsigned(lanTransport.localAddress().port));
        return true;
    };
    lanStartHostLevelCb = [&]() {
        // 主机经 enterLevel 进入关卡后,该场景已由 switchScene 重建:在此重建
        // 会话并重新下发 START_GAME,让客机载入同一关。换关时双方都从新关卡的
        // tick 0 重新起步。
        if (lanMode != 1 || !lanHost || !battle.sourceScene()) { return; }
        const int level = battle.sourceScene()->level().id();
        rebindLanSession(0);
        lanHost->setLevel(level);
        lanHost->sendStartGame(lanProfileSelf, level);
    };
    // 停止联机:关闭传输、丢弃会话。
    const auto stopLan = [&]() {
        lanHost.reset();
        lanClient.reset();
        lanSession.reset();
        lanRelay.reset();
        lanTransport.close();
        lanMode = 0;
        lanStatus.clear();
        lanSignalStatus.clear();
        lanSignalPhase = 0;
        lanRoomCode.clear();
        lanPendingLevel = 0;
        lanHostWaitingJoin = false;
        lanBindPort = 24024; // 回到默认:下一次创建房间重新决定端口
    };
    lanStopAll = [&]() { stopLan(); };
    // 菜单动作。
    lanMenuCreateRoom = [&]() {
        if (!ensureLanTransport()) { return; }
        // 主机创建房间:只建立 LanHost 并进入"房间等待页"(LanRoom),不立刻
        // 载入关卡。客机在 poll 中握手完成后(lanHost->clientJoined())才由
        // lanPollAndSync 调 lanStartHostLevel 进关并下发 START_GAME——这满足
        // "开局先选房间、等待连接"的流程。
        lanMode = 1;
        lanProfileSelf = makeLanProfile();
        coopActive = true;
        lanBindPort = 24024; // 主机必须绑发现端口,客机的广播才能到达
        lanHost = std::make_unique<LanHost>(lanTransport, lanProfileSelf, 1, lanResourceCrc());
        lanHost->open(SDL_GetTicks());
        lanHostWaitingJoin = true;
        lanStatus = "room open: waiting for client...";
        entryMenu.setRoomInternet(false);
        entryMenu.open(EntryPage::LanRoom);
        std::printf("lan_host_open port=%u\n", unsigned(lanTransport.localAddress().port));
    };
    lanMenuJoinRoom = [&]() {
        // 客机改用随机临时端口:同一台机器上再开一个客户端不会抢主机的 24024,
        // 也避免两台机器上"先到先用"的端口竞争。
        lanBindPort = 0;
        if (!ensureLanTransport()) { return; }
        // 客机进入"扫描并选择房间"页。加入前的关卡载入等收到 START_GAME 后再做。
        if (lanMode != 2 || !lanClient) {
            lanHost.reset();
            lanSession.reset();
            lanMode = 2;
            lanProfileSelf = makeLanProfile();
            lanClient = std::make_unique<LanClient>(lanTransport, lanProfileSelf, lanResourceCrc());
            lanClient->open(SDL_GetTicks());
        }
        lanClient->clearRooms();
        lanClient->discover(SDL_GetTicks());
        lanLastDiscoverMs = SDL_GetTicks();
        lanStatus = "scanning for rooms...";
        entryMenu.open(EntryPage::LanClient);
    };
    lanMenuSelectRoom = [&]() {
        const int room = entryMenu.lanSelectedRoom();
        if (lanClient && room >= 0 && room < int(lanClient->rooms().size())) {
            lanClient->join(lanClient->rooms()[std::size_t(room)].first, SDL_GetTicks());
            lanStatus = "joining room...";
            std::printf("lan_join_room=%d\n", room);
        }
    };

    // ---- 互联网联机(M4)----
    // 复用整套 LAN 编排:唯一区别是传输换成 RelayTransport(打洞直连或服务器中继)。
    // 因此这里只负责"信令握手 + 打洞完成",之后帧同步逻辑完全不变。
    // 信令服务器缺省指向 --net-host/--net-client 给出的地址。
    const auto netServerAddress = [&](NetAddress& out) {
        if (!lanDebugRelayServer) { return false; }
        return UdpTransport::parseIpv4(lanDebugRelayServer, lanDebugRelayPort, out);
    };
    const auto netSendSignal = [&](SignalMessage type, const std::vector<std::uint8_t>& payload) {
        std::vector<std::uint8_t> wire;
        wire.push_back(std::uint8_t(type));
        wire.insert(wire.end(), payload.begin(), payload.end());
        lanTransport.send(lanSignalServer, wire);
        lanSignalRequestMs = SDL_GetTicks();
    };
    // 主机:向服务器登记房间。房间码到达后再创建 LanHost 并进关卡。
    lanMenuNetHostRoom = [&]() {
        lanBindPort = 0; // 互联网模式走信令打洞,不需要绑发现端口
        if (!ensureLanTransport() || !netServerAddress(lanSignalServer)) {
            lanSignalStatus = "relay server not configured (--net-host SERVER:PORT)";
            notice("NO RELAY SERVER");
            return;
        }
        lanMode = 3; // 3 = 互联网主机
        lanProfileSelf = makeLanProfile();
        coopActive = true;
        lanRelay.reset();
        lanHost.reset();
        lanClient.reset();
        lanSession.reset();
        lanRoomCode.clear();
        RoomAnnounce announce;
        announce.hostName = lanProfileSelf.name;
        announce.levelId = 1;
        announce.resourceCrc = lanResourceCrc();
        announce.playerCount = 1;
        netSendSignal(SignalMessage::RegisterRoom, encodeRoomAnnounce(announce));
        lanSignalPhase = 1; // 等待 ROOM_CREATED
        lanSignalStatus = "registering room...";
        // 进入房间等待页:服务器分配房间码后显示在页面上,然后等客机打洞+握手。
        entryMenu.setRoomInternet(true);
        entryMenu.open(EntryPage::LanRoom);
    };
    // 客机:打开房间码输入页。
    lanMenuNetJoinRoom = [&]() {
        lanBindPort = 0; // 同主机:互联网模式不需要固定发现端口
        if (!ensureLanTransport() || !netServerAddress(lanSignalServer)) {
            lanSignalStatus = "relay server not configured (--net-client SERVER:PORT)";
            notice("NO RELAY SERVER");
            return;
        }
        lanMode = 4; // 4 = 互联网客机
        lanProfileSelf = makeLanProfile();
        lanRelay.reset();
        lanHost.reset();
        lanClient.reset();
        lanSession.reset();
        lanSignalPhase = 0;
        lanSignalStatus = "enter the host room code";
        // Switch 直接弹系统软键盘输入房间码(与角色名同一套 swkbd);PC/桌面走
        // SDL_TEXTINPUT 逐键输入,见主循环 NetClient 页的文本输入分支。
#ifndef __SWITCH__
        SDL_StartTextInput();
#else
        std::string code = lanRoomCode;
        if (host::promptText("输入房主房间码", code, 10)) {
            lanRoomCode = code;
            entryMenu.setRoomCode(lanRoomCode);
        }
#endif
        entryMenu.setRoomCode(lanRoomCode);
    };
    // 客机:用输入的房间码向服务器解析房主端点。
    lanMenuNetConnect = [&]() {
        std::string code;
        if (!normalizeRoomCode(lanRoomCode, code)) {
            lanSignalStatus = "invalid room code (6 letters/digits)";
            notice("BAD ROOM CODE");
            return;
        }
        lanRoomCode = code;
        netSendSignal(SignalMessage::ResolveRoom, encodeRoomResolve(RoomResolve{code}));
        lanSignalPhase = 2; // 等待 PEER_ENDPOINT
        lanSignalStatus = "resolving room " + code + "...";
        std::fprintf(stderr, "net_resolve_sent code=%s\n", code.c_str());
    };
    // 信令状态机:每帧处理服务器回包;拿到对端端点后开始打洞,打洞结束把
    // LAN 编排层切到 RelayTransport。
    const auto netSignalPoll = [&]() {
        const std::uint32_t now = SDL_GetTicks();
        // 登记/解析请求 700ms 未回应就重发(信令不可靠)。
        if ((lanSignalPhase == 1 || lanSignalPhase == 2) && now - lanSignalRequestMs >= 700) {
            if (lanSignalPhase == 1) {
                RoomAnnounce announce;
                announce.hostName = lanProfileSelf.name;
                announce.levelId = 1;
                announce.resourceCrc = lanResourceCrc();
                announce.playerCount = 1;
                netSendSignal(SignalMessage::RegisterRoom, encodeRoomAnnounce(announce));
            } else {
                netSendSignal(SignalMessage::ResolveRoom, encodeRoomResolve(RoomResolve{lanRoomCode}));
            }
        }
        // 打洞开始后 RelayTransport 接管原始 UDP:探测包/中继信封/HRMP 帧全部
        // 由它内部消费。信令只能在打洞前直接读 socket,否则会把对方的打洞探测
        // 误当成信令包吞掉,导致永远打不通。
        if (lanRelay) {
            lanRelay->poll(now);
            if (lanSignalPhase == 3 && lanRelay->ready()) {
                lanSignalPhase = 4;
                lanSignalStatus = lanRelay->direct() ? "connected (direct)" : "connected (relay)";
                std::fprintf(stderr, "net_punch_done direct=%d probes=%d\n",
                            int(lanRelay->direct()), lanRelay->probesSent());
                if (lanMode == 3 && lanHost) {
                    // 主机:打洞完成只表示通道打通,还要等客机的 JOIN_REQ 握手
                    // (clientJoined)。进关卡与 START_GAME 由 lanPollAndSync 在
                    // clientJoined 后触发,主机因此在房间码页等待连接。
                    lanSignalStatus = "peer punched, waiting for client...";
                } else if (lanMode == 4 && lanClient) {
                    lanClient->setTransport(*lanRelay);
                    lanClient->join(lanRelay->peerAddress(), now);
                } else if (lanMode == 4 && !lanClient) {
                    lanClient = std::make_unique<LanClient>(*lanRelay, lanProfileSelf, lanResourceCrc());
                    lanClient->open(now);
                    lanClient->join(lanRelay->peerAddress(), now);
                }
            }
            return;
        }
        NetDatagram datagram;
        while (lanTransport.receive(datagram)) {
            if (datagram.bytes.empty()) { continue; }
            const auto type = static_cast<SignalMessage>(datagram.bytes[0]);
            const std::vector<std::uint8_t> payload(datagram.bytes.begin() + 1, datagram.bytes.end());
            if (type == SignalMessage::RoomCreated) {
                RoomCreatedInfo info;
                if (!decodeRoomCreated(payload, info)) { continue; }
                lanRoomCode = info.code;
                entryMenu.setRoomCode(info.code);
                lanSignalPhase = 0;
                lanSignalStatus = "room code " + info.code + " (share with your friend)";
                std::fprintf(stderr, "net_room_created code=%s\n", info.code.c_str());
                // 注意:这里不创建 LanHost。主机在收到 PEER_ENDPOINT 后才会创建,
                // 且必须让它直接绑定 RelayTransport(见下),否则引用换绑无效会导致
                // 主机永远收不到客机输入。
            } else if (type == SignalMessage::PeerEndpoint) {
                PeerEndpointInfo info;
                if (!decodePeerEndpoint(payload, info)) { continue; }
                if (lanRelay) { continue; } // 重复端点通知
                NetAddress serverAddr{};
                if (!netServerAddress(serverAddr)) { continue; }
                // 双方用不同 nonce 发起打洞,避免把对方探测误认成自己的。
                const std::uint32_t nonce = info.token ^ (lanMode == 3 ? 0xA5A5A5A5u : 0x5A5A5A5Au);
                lanRelay = std::make_unique<RelayTransport>(
                    lanTransport, serverAddr, info.code,
                    lanMode == 3 ? RoomRole::Host : RoomRole::Client, info.token,
                    info.peer, nonce, now);
                // 关键:主机也像客机一样,等打洞完成后再创建 LanHost 并直接绑定
                // RelayTransport。若在 room_created 阶段就先建了绑定原始 UDP 的
                // LanHost,之后再试图 setTransport 换绑是无效的(transport_ 是
                // 引用成员,无法重新绑定),主机就会一直读空 socket 而同桌机永远
                // 收不到输入。
                if (lanMode == 3) {
                    lanHost.reset();
                    lanHost = std::make_unique<LanHost>(*lanRelay, lanProfileSelf, 1, lanResourceCrc());
                    lanHost->open(now);
                    lanHostWaitingJoin = true; // 打洞后仍需等客机握手,才进关卡
                }
                lanSignalPhase = 3; // 打洞中
                lanSignalStatus = "punching through NAT...";
                std::fprintf(stderr, "net_peer_endpoint role=%u port=%u\n",
                            unsigned(lanMode == 3 ? 0 : 1), unsigned(info.peer.port));
            } else if (type == SignalMessage::SignalError || type == SignalMessage::RoomClosed) {
                SignalErrorInfo info;
                if (!decodeSignalError(payload, info)) { continue; }
                lanSignalPhase = 0;
                lanSignalStatus = info.error == SignalErrorCode::RoomFull ? "room is full" :
                                  info.error == SignalErrorCode::UnknownRoom ? "room not found" :
                                  "connection refused";
                std::fprintf(stderr, "net_signal_error code=%d\n", int(info.error));
            }
        }
    };
    lanSignalPoll = netSignalPoll;

    // 每帧 LAN 处理:握手轮询、收发输入、推进会话。客机收到 START_GAME 后
    // 在此载入关卡并绑定会话。返回 true 表示会话已就绪(主循环用 LAN 仿真)。
    lanPollAndSync = [&]() {
        if (lanMode == 0) { return false; }
        const std::uint32_t now = SDL_GetTicks();
        // 互联网(M4):先跑信令握手与打洞,完成后 lanRelay 接管。
        if (lanMode == 3 || lanMode == 4) {
            if (lanSignalPoll) { lanSignalPoll(); }
            // 打洞完成前绝不轮询编排层:若在打洞中调用 poll,编排层会先于
            // RelayTransport 把对方的打洞探测包从 socket 取走,导致永久打不通。
            if (lanRelay && lanRelay->ready()) {
                if (lanMode == 3 && lanHost) {
                    lanHost->poll(now);
                    // 互联网主机:打洞完成后先停在房间码页等客机握手;客机加入
                    // (clientJoined)后才进关发 START_GAME。
                    if (lanHostWaitingJoin && lanHost->clientJoined() && !lanSession) {
                        lanHostWaitingJoin = false;
                        coopActive = true;
                        appScene = AppScene::Play;
                        lanStartHostLevel(1);
                        lanSignalStatus = "client joined, entering level";
                        entryMenu.open(EntryPage::Main);
                    }
                }
                else if (lanMode == 4 && lanClient) {
                    lanClient->poll(now);
                    if (lanClient->started() && !lanSession) {
                        const int level = lanClient->handshake().start.levelId;
                        if (level > 0) {
                            coopActive = true;
                            appScene = AppScene::Play;
                            loadLanLevel(level, 1);
                        }
                    }
                }
            }
            return lanSession != nullptr;
        }
        if (lanMode == 1 && lanHost) {
            lanHost->poll(now);
            // 局域网主机:房间等待页上等到客机握手完成才载入第 1 关并下发
            // START_GAME(满足"开局先选房间等待连接")。
            if (lanHostWaitingJoin && lanHost->clientJoined() && !lanSession) {
                lanHostWaitingJoin = false;
                coopActive = true;
                appScene = AppScene::Play;
                lanStartHostLevel(1);
                entryMenu.open(EntryPage::Main); // 离开房间页;进入 Play 后不会再绘制它
                std::printf("lan_host_client_joined level=1\n");
            }
        } else if (lanMode == 2 && lanClient) {
            lanClient->poll(now);
            // 客机开赛:START_GAME 到达后载入主机指定的关卡(仅一次)。
            if (lanClient->started() && !lanSession) {
                const int level = lanClient->handshake().start.levelId;
                if (level > 0) {
                    coopActive = true;
                    appScene = AppScene::Play;
                    loadLanLevel(level, 1);
                    // 客机也在房间码页等待,进场后把菜单复位,避免返回时残留房间页。
                    if (entryMenu.page() == EntryPage::LanRoom) { entryMenu.open(EntryPage::Main); }
                }
            }
            // 客机菜单页刷新房间列表。
            if (entryMenu.page() == EntryPage::LanClient) {
                entryMenu.setLanRoomCount(int(lanClient->rooms().size()));
                if (now - lanLastDiscoverMs >= 1000) {
                    lanClient->discover(now);
                    lanLastDiscoverMs = now;
                }
            }
        }
        return lanSession != nullptr;
    };
    const auto collectPlayableUnlockedMaps = [&]() {
        std::vector<int> list;
        for (int id = 1; id <= kMapButtonCount; ++id) {
            std::string l, n, f;
            if (hasMapId(unlockedMaps, id) && levelImplemented(id) && levelAssetPaths(id, l, n, f)) {
                list.push_back(id);
            }
        }
        return list;
    };
    const auto currentMapSelectedId = [&]() -> int {
        const auto list = collectPlayableUnlockedMaps();
        if (list.empty()) { return 0; }
        if (mapCursor < 0 || mapCursor >= int(list.size())) { mapCursor = 0; }
        return list[std::size_t(mapCursor)];
    };
    const auto returnVillage = [&]() {
        if (!returnLevelPath || !returnBackgroundPath) { return false; }
        SourceLevel next; std::string error;
        std::string levelText;
        std::istringstream stream(readTextResource(returnLevelPath, levelText) ? levelText : std::string());
        SDL_Surface* image = loadBmpResource(returnBackgroundPath);
        bool entered = false;
        if (next.read(stream, error) && next.id() == 0 && image && image->w == next.pixelWidth() && image->h == next.pixelHeight()) {
            SDL_Texture* texture = SDL_CreateTextureFromSurface(renderer, image);
            if (texture) {
                const int finishedLevel = battle.sourceScene() ? battle.sourceScene()->level().id() : 0;
                if (background) { SDL_DestroyTexture(background); }
                background = texture; SDL_SetTextureBlendMode(background, SDL_BLENDMODE_BLEND);
                setFarBackground(farBackgroundPath);
                switchScene(next, false, true, nullptr);
                previousCamera = 0; village.close(); village.releaseUp(); input.clear(); clock.reset();
                comboHits = 0; comboTimer = 0; comboAlpha = 0.0f; lastHitEvents = battle.hitEvents(); entered = true;
                audio.music(GameAudio::MusicBegin);
                if (saveBase && !progressError) {
                    if (finishedLevel == 2) { progress.level2Cleared = true; }
                    else if (finishedLevel == 1) { progress.level1Cleared = true; }
                    else if (finishedLevel == 3) { progress.level3Cleared = true; }
                    else if (finishedLevel == 11) { progress.level11Cleared = true; }
                    else if (finishedLevel == 12) { progress.level12Cleared = true; }
                    if (!saveProgress(saveBase, progress)) { progressError = true; std::fprintf(stderr, "Failed to save level progress\n"); }
                }
                // mainrole/fightMain.dealOutDoor: deleteGame(true) persists the
                // cleared career together with the new map progress.
                persistPlayer();
            }
        } else { std::fprintf(stderr, "Unable to return to village: %s\n", error.c_str()); }
        if (image) { SDL_FreeSurface(image); }
        return entered;
    };
    // Direct previews (no entry UI) start from the stored career. The entry
    // menu keeps the village pristine until Continue or New Game is chosen.
    if (appScene == AppScene::Play && !playerSaveError && playerSave.generation > 0 && battle.sourceScene() &&
        !battle.sourceScene()->applySaveGame(playerSave)) {
        std::fprintf(stderr, "Player save does not match this career or scene\n");
    }
    if (!petGrants.empty()) {
        if (!battle.sourceScene()) {
            std::fprintf(stderr, "Pet grants need a loaded scene\n");
        } else {
            for (const Pet& pet : petGrants) {
                // mainrole.checkNewPet: one pet per family, 16 at most.
                if (!battle.sourceScene()->addPet(pet)) {
                    std::fprintf(stderr, "Unable to grant pet %d level %d: family already present or bag full\n",
                                 pet.id, pet.level);
                }
            }
        }
    }
    if (smokePetBattle && battle.sourceScene() && battle.sourceScene()->campaign()) {
        // Deterministic companion for battle captures: grant a first-family pet
        // and drive the hero toward the nearest enemy so both fight.
        if (battle.sourceScene()->pets().empty()) {
            battle.sourceScene()->addPet(Pet{10101, 5, 0});
        }
    }
    const auto petSelectMove = [&](int delta) {
        SourceScene* scene = battle.sourceScene();
        const int count = scene ? int(scene->pets().size()) : 0;
        if (count <= 0) { petPanel.selected = -1; return; }
        const int base = petPanel.selected < 0 || petPanel.selected >= count ? 0 : petPanel.selected;
        petPanel.selected = ((base + delta) % count + count) % count;
    };
    // PatKnapsack.workClick/restClick: the working pet is the single companion
    // slot. Work assigns it, Rest clears the slot.
    const auto petToggleWork = [&]() {
        SourceScene* scene = battle.sourceScene();
        if (!scene || petPanel.selected < 0 || petPanel.selected >= int(scene->pets().size())) { return false; }
        const int target = petPanel.selected == scene->activePet() ? -1 : petPanel.selected;
        if (!scene->setActivePet(target)) { return false; }
        persistPlayer();
        return true;
    };
    // fightMain.gameOver(false) + the first key after overBoard's last frame:
    // tear the fight down, drop everything gained since the last save and go
    // back to the village (gameLevel = 0 -> beginFight).
    const auto returnVillageAfterDefeat = [&]() {
        if (!returnLevelPath || !returnBackgroundPath) { return false; }
        SourceLevel next; std::string error;
        std::string levelText;
        std::istringstream stream(readTextResource(returnLevelPath, levelText) ? levelText : std::string());
        SDL_Surface* image = loadBmpResource(returnBackgroundPath);
        bool entered = false;
        if (next.read(stream, error) && next.id() == 0 && image && image->w == next.pixelWidth() && image->h == next.pixelHeight()) {
            SDL_Texture* texture = SDL_CreateTextureFromSurface(renderer, image);
            if (texture) {
                if (background) { SDL_DestroyTexture(background); }
                background = texture; SDL_SetTextureBlendMode(background, SDL_BLENDMODE_BLEND);
                setFarBackground(farBackgroundPath);
                const SaveGame* restore = !playerSaveError && playerSave.generation > 0 ? &playerSave : nullptr;
                switchScene(next, false, false, restore);
                previousCamera = 0; village.close(); village.releaseUp(); input.clear(); clock.reset();
                bag.open = false; bag.mode = 0;
                gameOver = {};
                comboHits = 0; comboTimer = 0; comboAlpha = 0.0f; lastHitEvents = battle.hitEvents();
                audio.music(GameAudio::MusicBegin);
                entered = true;
            }
        } else { std::fprintf(stderr, "Unable to return to village after defeat: %s\n", error.c_str()); }
        if (image) { SDL_FreeSurface(image); }
        return entered;
    };
    if (smokePet && battle.sourceScene()) {
        SourceScene* scene = battle.sourceScene();
        if (scene->level().id() == 0) {
            if (scene->pets().empty()) {
                scene->addPet(Pet{10101, 12, 40});
                scene->addPet(Pet{10201, 3, 210});
                scene->addPet(Pet{10302, 21, 0});
            }
            scene->setActivePet(0);
            // Same activation rectangle as the pet NPC (fightMain.dealHitNpc).
            village.interact(400, 600, true);
            petPanel.selected = 0;
        } else {
            std::fprintf(stderr, "Smoke pet needs the village level\n");
        }
    }
    if (smokeBag && battle.sourceScene()) {
        auto* scene = battle.sourceScene();
        scene->addToInventory(Equipment{102, 0, {EquipStat::PAtt}});
        scene->addToInventory(Equipment{402, 0, {EquipStat::MDef, EquipStat::Hp}});
        scene->addMaterial(2001, 5);
        scene->addMaterial(2003, 2);
        bag.open = true;
        bag.mode = smokeBag - 1;
        bag.cursor = 0;
    }
    host::log("进入主循环，显示主菜单");
    // 联机调试入口:--lan-host PORT / --lan-client HOST PORT。跳过菜单直接进入
    // 第 1 关并建立会话(主机立即载入;客机由 START_GAME 驱动载入)。
    if (lanDebugMode == 1) {
        // 调试主机:--lan-host PORT 指定要绑定的端口。为了 PC 上双开自测,
        // 允许绑一个非 24024 的端口(客机用 --lan-client 直连即可)。
        lanBindPort = lanDebugPort;
        ensureLanTransport();
        lanMode = 1;
        lanProfileSelf = makeLanProfile();
        coopActive = true;
        lanHost = std::make_unique<LanHost>(lanTransport, lanProfileSelf, 1, lanResourceCrc());
        lanHost->open(SDL_GetTicks());
        if (smokeLanMenu) {
            // 走菜单路径:主菜单 -> 双人 -> 局域网 -> 创建房间,停在房间等待页。
            entryMenu.open(EntryPage::LanRoom);
            entryMenu.setRoomInternet(false);
            lanHostWaitingJoin = true;
            lanStatus = "room open: waiting for client...";
            std::printf("lan_debug_host room-wait port=%u\n", unsigned(lanTransport.localAddress().port));
        } else {
            lanStartHostLevel(1);
            appScene = AppScene::Play;
            std::printf("lan_debug_host level=1 port=%u\n", unsigned(lanTransport.localAddress().port));
        }
    } else if (lanDebugMode == 2) {
        // 客机绑定临时端口(0),避免与主机固定端口冲突;lanDebugPort 是目标主机端口。
        const std::uint16_t targetPort = lanDebugPort;
        lanBindPort = 0;
        ensureLanTransport();
        lanMode = 2;
        lanProfileSelf = makeLanProfile();
        lanClient = std::make_unique<LanClient>(lanTransport, lanProfileSelf, lanResourceCrc());
        lanClient->open(SDL_GetTicks());
        NetAddress target;
        if (lanDebugHost && UdpTransport::parseIpv4(lanDebugHost, targetPort, target)) {
            lanClient->join(target, SDL_GetTicks());
            std::printf("lan_debug_client bind=%u join=%s:%u\n",
                        unsigned(lanTransport.localAddress().port), lanDebugHost, unsigned(targetPort));
        } else {
            std::fprintf(stderr, "lan-client: invalid host %s\n", lanDebugHost ? lanDebugHost : "(null)");
        }
    } else if (lanDebugMode == 3) {
        // 互联网主机调试:登记房间;房间码与打洞由 netSignalPoll 推进。
        lanBindPort = 0; // lanMenuNetHostRoom 内部也会置 0,这里提前设置避免误绑
        ensureLanTransport();
        if (lanMenuNetHostRoom) { lanMenuNetHostRoom(); }
        std::fprintf(stderr, "net_debug_host bind=%u server=%s:%u\n", unsigned(lanTransport.localAddress().port),
                    lanDebugRelayServer ? lanDebugRelayServer : "(null)", unsigned(lanDebugRelayPort));
    } else if (lanDebugMode == 4) {
        // 互联网客机调试:房间码由 --net-client 的第二个参数给出。
        lanBindPort = 0;
        ensureLanTransport();
        if (lanMenuNetJoinRoom) { lanMenuNetJoinRoom(); }
        if (lanDebugRoomCode) { lanRoomCode = lanDebugRoomCode; if (lanMenuNetConnect) { lanMenuNetConnect(); } }
        std::fprintf(stderr, "net_debug_client bind=%u server=%s:%u code=%s\n", unsigned(lanTransport.localAddress().port),
                    lanDebugRelayServer ? lanDebugRelayServer : "(null)", unsigned(lanDebugRelayPort),
                    lanDebugRoomCode ? lanDebugRoomCode : "(none)");
    }

#ifndef __SWITCH__
    const auto padBoundAnywhere = [&keymap](int code) {
        for (int i = 0; i < InputMapping::kActionCount; ++i) {
            if (keymap.binding(BindAction(i)).pad == code) { return true; }
        }
        return false;
    };
#endif
    const auto openSettingsOverlay = [&](bool fromPlay) {
        settingsUi = {};
        settingsUi.open = true;
        settingsUi.openedFromPlay = fromPlay;
        if (fromPlay && appScene == AppScene::Play && !pause.paused()) {
            pause.toggleManual();
        }
        clock.reset();
        input.clear();
    };
    const auto closeSettingsOverlay = [&]() {
        const bool resumePlay = settingsUi.openedFromPlay && appScene == AppScene::Play && pause.paused();
        settingsUi = {};
        if (entryOverlay == EntryOverlay::Settings) { entryOverlay = EntryOverlay::None; }
        if (resumePlay) { pause.resume(); }
        clock.reset();
        input.clear();
    };
    const auto openSaveAccountOverlay = [&]() {
        saveAccUi = {};
        saveAccUi.open = true;
        const auto& accts = saveRepo.table().accounts;
        for (int i = 0; i < int(accts.size()); ++i) {
            if (accts[size_t(i)].accountId == saveRepo.table().activeAccountId) {
                saveAccUi.accCursor = i;
                for (int j = 0; j < int(accts[size_t(i)].slots.size()); ++j) {
                    if (accts[size_t(i)].slots[size_t(j)].slotId == saveRepo.table().activeSlotId) {
                        saveAccUi.slotCursor = j;
                        break;
                    }
                }
                break;
            }
        }
        clock.reset();
        input.clear();
    };
    const auto applySelectedAccountSlot = [&]() {
        const auto& accts = saveRepo.table().accounts;
        if (accts.empty() || saveAccUi.accCursor < 0 || saveAccUi.accCursor >= int(accts.size())) { return; }
        const std::string accId = accts[size_t(saveAccUi.accCursor)].accountId;
        const auto& slots = accts[size_t(saveAccUi.accCursor)].slots;
        if (slots.empty() || saveAccUi.slotCursor < 0 || saveAccUi.slotCursor >= int(slots.size())) { return; }
        const std::string slotId = slots[size_t(saveAccUi.slotCursor)].slotId;

        if (!saveRepo.selectAccountSlot(accId, slotId)) {
            saveAccUi.status = trText(settings.language, "写入 accounts.map 失败", "Failed to update accounts.map");
            return;
        }
        SaveGame loaded;
        const SaveRead readRes = saveRepo.loadActive(loaded);
        if (readRes == SaveRead::Invalid) {
            playerSaveError = true;
            saveAccUi.status = trText(settings.language, "存档解压或校验失败", "Corrupted compressed save");
            return;
        }
        playerSaveError = false;
        playerSave = (readRes == SaveRead::Valid) ? loaded : SaveGame{};
        unlockedMaps = playerSave.maps.empty() ? defaultMaps(playerSave.level1Cleared) : playerSave.maps;
        for (int id : debugUnlockMaps) { if (!hasMapId(unlockedMaps, id)) { unlockedMaps.push_back(id); } }
        entryMenu.setHasSave(playerSave.generation > 0);
        if (appScene == AppScene::Play && battle.sourceScene() && readRes == SaveRead::Valid) {
            if (battle.sourceScene()->level().id() != 0) { returnVillage(); }
            if (battle.sourceScene() && battle.sourceScene()->level().id() == 0) {
                continueGame();
                if (!pause.paused()) { pause.toggleManual(); }
            }
            saveAccUi.open = false;
            closeSettingsOverlay();
            return;
        }
        saveAccUi.status = readRes == SaveRead::Valid
            ? trText(settings.language, "已切换并读取该账号存档", "Switched & loaded slot")
            : trText(settings.language, "已切换至空存档槽位", "Switched to empty slot");
    };
    const auto returnToTitleFromSettings = [&]() {
        if (sessionStarted && battle.sourceScene()) {
            persistPlayer();
            if (battle.sourceScene()->level().id() != 0) { returnVillage(); }
        }
        saveAccUi = {};
        keyMapUi = {};
        settingsUi = {};
        pause.resume();
        village.close();
        village.releaseUp();
        bag.open = false;
        bag.mode = 0;
        gameOver = {};
        entryOverlay = EntryOverlay::None;
        appScene = AppScene::Entry;
        entryMenu.setHasSave(!playerSaveError && playerSave.generation > 0);
        audio.music(GameAudio::MusicBegin);
        clock.reset();
        input.clear();
    };
    const auto activateSettingsRow = [&](int rowIdx, bool& timingResetOut) {
        const AppLanguage lang = settings.language;
        if (rowIdx == 0) {
            settings.language = (settings.language == AppLanguage::ZhCn) ? AppLanguage::EnUs : AppLanguage::ZhCn;
            if (saveBase) { saveSettings(saveBase, settings); }
            settingsUi.status = trText(settings.language, "语言已切换为简体中文", "Language switched to English");
        } else if (rowIdx == 1) {
            openKeyMapOverlay(controller, keyMapUi, gamepadMode);
        } else if (rowIdx == 2) {
            if (saveRepo.rootDir().empty()) {
                settingsUi.status = trText(lang, "当前未指定存档目录", "No save root configured");
            } else {
                openSaveAccountOverlay();
            }
        } else if (rowIdx == 3) {
            audio.toggleMute();
            settingsUi.status = audio.muted()
                ? trText(lang, "已开启静音", "Audio muted")
                : trText(lang, "声音已恢复", "Audio enabled");
        } else if (appScene == AppScene::Play && rowIdx == 4) {
            closeSettingsOverlay();
            timingResetOut = true;
        } else if (appScene == AppScene::Play && rowIdx == 5) {
            returnToTitleFromSettings();
            timingResetOut = true;
        } else {
            closeSettingsOverlay();
            timingResetOut = true;
        }
        clock.reset();
        input.clear();
    };
    const auto handleSettingsKeyDown = [&](int scancode, bool& timingResetOut) {
        const int total = SettingsUiState::totalRows(appScene);
        if (scancode == SDL_SCANCODE_UP || scancode == SDL_SCANCODE_W) {
            settingsUi.row = (settingsUi.row + total - 1) % total;
        } else if (scancode == SDL_SCANCODE_DOWN || scancode == SDL_SCANCODE_S) {
            settingsUi.row = (settingsUi.row + 1) % total;
        } else if ((scancode == SDL_SCANCODE_LEFT || scancode == SDL_SCANCODE_A ||
                    scancode == SDL_SCANCODE_RIGHT || scancode == SDL_SCANCODE_D) &&
                   (settingsUi.row == 0 || settingsUi.row == 3)) {
            activateSettingsRow(settingsUi.row, timingResetOut);
        } else if (scancode == SDL_SCANCODE_RETURN || scancode == SDL_SCANCODE_SPACE) {
            activateSettingsRow(settingsUi.row, timingResetOut);
        } else if (scancode == SDL_SCANCODE_ESCAPE || scancode == SDL_SCANCODE_F1 || scancode == SDL_SCANCODE_F10) {
            closeSettingsOverlay();
            timingResetOut = true;
        }
    };
    const auto handleSettingsPadCode = [&](int code, bool& timingResetOut) {
        const int total = SettingsUiState::totalRows(appScene);
        if (code == SDL_CONTROLLER_BUTTON_DPAD_UP) {
            settingsUi.row = (settingsUi.row + total - 1) % total;
        } else if (code == SDL_CONTROLLER_BUTTON_DPAD_DOWN) {
            settingsUi.row = (settingsUi.row + 1) % total;
        } else if ((code == SDL_CONTROLLER_BUTTON_DPAD_LEFT || code == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) &&
                   (settingsUi.row == 0 || settingsUi.row == 3)) {
            activateSettingsRow(settingsUi.row, timingResetOut);
        } else if (code == SDL_CONTROLLER_BUTTON_A) {
            activateSettingsRow(settingsUi.row, timingResetOut);
        } else if (code == SDL_CONTROLLER_BUTTON_B || code == SDL_CONTROLLER_BUTTON_START ||
                   code == SDL_CONTROLLER_BUTTON_BACK) {
            closeSettingsOverlay();
            timingResetOut = true;
        }
    };
    const auto handleSettingsPointerDown = [&](float x, float y, bool& timingResetOut) {
        const int total = SettingsUiState::totalRows(appScene);
        if (x >= SettingsUiState::kRowX && x < SettingsUiState::kRowX + SettingsUiState::kRowW &&
            y >= SettingsUiState::kRowTop && y < SettingsUiState::kRowTop + total * SettingsUiState::kRowH) {
            const int r = int(y - SettingsUiState::kRowTop) / SettingsUiState::kRowH;
            settingsUi.row = r;
            activateSettingsRow(r, timingResetOut);
            return;
        }
        if (x < SettingsUiState::kPanelX || x >= SettingsUiState::kPanelX + SettingsUiState::kPanelW ||
            y < SettingsUiState::kPanelY || y >= SettingsUiState::kPanelY + SettingsUiState::kPanelH) {
            closeSettingsOverlay();
            timingResetOut = true;
        }
    };
    const auto activateSaveAccountBtn = [&](int btnIdx) {
        const AppLanguage lang = settings.language;
        const auto& tbl = saveRepo.table();
        if (tbl.accounts.empty()) { return; }
        const auto& acc = tbl.accounts[size_t(std::clamp(saveAccUi.accCursor, 0, int(tbl.accounts.size()) - 1))];
        if (btnIdx == 0) {
            applySelectedAccountSlot();
        } else if (btnIdx == 1) {
            if (!(sessionStarted && battle.sourceScene()) || playerSaveError) {
                saveAccUi.status = trText(lang, "请先开始或继续游戏后再写入当前槽位", "Enter game before saving to slot");
                return;
            }
            if (acc.slots.empty()) { return; }
            const int sIdx = std::clamp(saveAccUi.slotCursor, 0, int(acc.slots.size()) - 1);
            const std::string targetSlot = acc.slots[size_t(sIdx)].slotId;
            if (!saveRepo.selectAccountSlot(acc.accountId, targetSlot)) { return; }
            SaveGame out = battle.sourceScene()->saveGame();
            out.generation = playerSave.generation;
            out.active = 0;
            out.level1Cleared = progress.level1Cleared;
            out.maps = unlockedMaps;
            out.female = role.female();
            out.appearance = role.appearance();
            CompressStats cstats;
            if (saveRepo.saveSlot(acc.accountId, targetSlot, out, "", &cstats)) {
                playerSave = out;
                entryMenu.setHasSave(true);
                saveAccUi.status = trText(lang, "已压缩保存: ", "Compressed & saved: ") +
                    std::to_string(cstats.rawBytes) + "B->" + std::to_string(cstats.packedBytes) +
                    "B (" + std::to_string(cstats.ratioPercent()) + "%)";
            } else {
                saveAccUi.status = trText(lang, "写入压缩存档失败", "Failed to write compressed save");
            }
        } else if (btnIdx == 2) {
            std::string newName = "勇者" + std::to_string(tbl.accounts.size() + 1) + "号";
            host::promptText(trText(lang, "输入新账号名称", "New account name"), newName, 14);
            const std::string created = saveRepo.createAccount(newName, true);
            if (!created.empty()) {
                saveAccUi.accCursor = int(saveRepo.table().accounts.size()) - 1;
                saveAccUi.slotCursor = 0;
                playerSave = {};
                playerSaveError = false;
                entryMenu.setHasSave(false);
                saveAccUi.status = trText(lang, "已新建账号并创建 SD 目录: ", "Created account dir: ") + created;
            }
        } else if (btnIdx == 3) {
            std::string label = trText(lang, "存档 ", "Slot ") + std::to_string(acc.slots.size() + 1);
            const std::string created = saveRepo.createSlot(acc.accountId, label, true);
            if (!created.empty()) {
                const auto* updatedAcc = saveRepo.table().findAccount(acc.accountId);
                saveAccUi.slotCursor = updatedAcc ? int(updatedAcc->slots.size()) - 1 : 0;
                playerSave = {};
                playerSaveError = false;
                entryMenu.setHasSave(false);
                saveAccUi.status = trText(lang, "已新建槽位: ", "Created slot: ") + created;
            }
        } else if (btnIdx == 4) {
            std::string renameTo = acc.displayName;
            if (host::promptText(trText(lang, "修改账号名称", "Rename account"), renameTo, 14) &&
                saveRepo.renameAccount(acc.accountId, renameTo)) {
                saveAccUi.status = trText(lang, "账号已改名", "Account renamed");
            } else {
                saveAccUi.status = trText(lang, "改名需要在支持软键盘设备上输入", "Rename uses Switch keyboard");
            }
        } else {
            if (saveAccUi.pane == 0 && tbl.accounts.size() > 1) {
                if (saveRepo.deleteAccount(acc.accountId)) {
                    saveAccUi.accCursor = 0;
                    saveAccUi.slotCursor = 0;
                    applySelectedAccountSlot();
                    saveAccUi.status = trText(lang, "已删除账号目录及映射", "Account deleted");
                }
            } else if (!acc.slots.empty()) {
                const int sIdx = std::clamp(saveAccUi.slotCursor, 0, int(acc.slots.size()) - 1);
                if (saveRepo.deleteSlot(acc.accountId, acc.slots[size_t(sIdx)].slotId)) {
                    saveAccUi.slotCursor = 0;
                    applySelectedAccountSlot();
                    saveAccUi.status = trText(lang, "已删除或清空槽位", "Slot deleted/cleared");
                }
            }
        }
    };
    const auto handleSaveAccountKeyDown = [&](int scancode) {
        const auto& tbl = saveRepo.table();
        const int accCount = int(tbl.accounts.size());
        const int slotCount = accCount > 0 ? int(tbl.accounts[size_t(std::clamp(saveAccUi.accCursor, 0, accCount - 1))].slots.size()) : 0;
        if (scancode == SDL_SCANCODE_ESCAPE) { saveAccUi.open = false; return; }
        if (scancode == SDL_SCANCODE_TAB) { saveAccUi.pane = (saveAccUi.pane + 1) % 3; return; }
        if (scancode == SDL_SCANCODE_LEFT || scancode == SDL_SCANCODE_A) {
            if (saveAccUi.pane == 2) { saveAccUi.btnCursor = (saveAccUi.btnCursor + SaveAccountUiState::kBtnCount - 1) % SaveAccountUiState::kBtnCount; }
            else { saveAccUi.pane = (saveAccUi.pane + 2) % 3; }
        } else if (scancode == SDL_SCANCODE_RIGHT || scancode == SDL_SCANCODE_D) {
            if (saveAccUi.pane == 2) { saveAccUi.btnCursor = (saveAccUi.btnCursor + 1) % SaveAccountUiState::kBtnCount; }
            else { saveAccUi.pane = (saveAccUi.pane + 1) % 3; }
        } else if (scancode == SDL_SCANCODE_UP || scancode == SDL_SCANCODE_W) {
            if (saveAccUi.pane == 0 && accCount > 0) { saveAccUi.accCursor = (saveAccUi.accCursor + accCount - 1) % accCount; saveAccUi.slotCursor = 0; }
            else if (saveAccUi.pane == 1 && slotCount > 0) { saveAccUi.slotCursor = (saveAccUi.slotCursor + slotCount - 1) % slotCount; }
            else if (saveAccUi.pane == 2) { saveAccUi.pane = 1; }
        } else if (scancode == SDL_SCANCODE_DOWN || scancode == SDL_SCANCODE_S) {
            if (saveAccUi.pane == 0 && accCount > 0) { saveAccUi.accCursor = (saveAccUi.accCursor + 1) % accCount; saveAccUi.slotCursor = 0; }
            else if (saveAccUi.pane == 1 && slotCount > 0) { saveAccUi.slotCursor = (saveAccUi.slotCursor + 1) % slotCount; }
        } else if (scancode == SDL_SCANCODE_RETURN || scancode == SDL_SCANCODE_SPACE) {
            if (saveAccUi.pane == 2) { activateSaveAccountBtn(saveAccUi.btnCursor); }
            else { applySelectedAccountSlot(); }
        } else if (scancode == SDL_SCANCODE_DELETE || scancode == SDL_SCANCODE_BACKSPACE) {
            activateSaveAccountBtn(5);
        }
    };
    const auto handleSaveAccountPadCode = [&](int code) {
        const auto& tbl = saveRepo.table();
        const int accCount = int(tbl.accounts.size());
        const int slotCount = accCount > 0 ? int(tbl.accounts[size_t(std::clamp(saveAccUi.accCursor, 0, accCount - 1))].slots.size()) : 0;
        if (code == SDL_CONTROLLER_BUTTON_B || code == SDL_CONTROLLER_BUTTON_START || code == SDL_CONTROLLER_BUTTON_BACK) {
            saveAccUi.open = false;
            return;
        }
        if (code == SDL_CONTROLLER_BUTTON_LEFTSHOULDER) { saveAccUi.pane = (saveAccUi.pane + 2) % 3; return; }
        if (code == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) { saveAccUi.pane = (saveAccUi.pane + 1) % 3; return; }
        if (code == SDL_CONTROLLER_BUTTON_X) { activateSaveAccountBtn(1); return; }
        if (code == SDL_CONTROLLER_BUTTON_Y) { activateSaveAccountBtn(4); return; }
        if (code == SDL_CONTROLLER_BUTTON_DPAD_LEFT) {
            if (saveAccUi.pane == 2) { saveAccUi.btnCursor = (saveAccUi.btnCursor + SaveAccountUiState::kBtnCount - 1) % SaveAccountUiState::kBtnCount; }
            else { saveAccUi.pane = (saveAccUi.pane + 2) % 3; }
        } else if (code == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) {
            if (saveAccUi.pane == 2) { saveAccUi.btnCursor = (saveAccUi.btnCursor + 1) % SaveAccountUiState::kBtnCount; }
            else { saveAccUi.pane = (saveAccUi.pane + 1) % 3; }
        } else if (code == SDL_CONTROLLER_BUTTON_DPAD_UP) {
            if (saveAccUi.pane == 0 && accCount > 0) { saveAccUi.accCursor = (saveAccUi.accCursor + accCount - 1) % accCount; saveAccUi.slotCursor = 0; }
            else if (saveAccUi.pane == 1 && slotCount > 0) { saveAccUi.slotCursor = (saveAccUi.slotCursor + slotCount - 1) % slotCount; }
            else if (saveAccUi.pane == 2) { saveAccUi.pane = 1; }
        } else if (code == SDL_CONTROLLER_BUTTON_DPAD_DOWN) {
            if (saveAccUi.pane == 0 && accCount > 0) { saveAccUi.accCursor = (saveAccUi.accCursor + 1) % accCount; saveAccUi.slotCursor = 0; }
            else if (saveAccUi.pane == 1 && slotCount > 0) { saveAccUi.slotCursor = (saveAccUi.slotCursor + 1) % slotCount; }
        } else if (code == SDL_CONTROLLER_BUTTON_A) {
            if (saveAccUi.pane == 2) { activateSaveAccountBtn(saveAccUi.btnCursor); }
            else if (saveAccUi.pane == 0) { saveAccUi.pane = 1; }
            else { applySelectedAccountSlot(); }
        }
    };
    const auto handleSaveAccountPointerDown = [&](float x, float y) {
        const auto& tbl = saveRepo.table();
        const int visibleRows = SaveAccountUiState::kListH / SaveAccountUiState::kRowH;
        for (int i = 0; i < SaveAccountUiState::kBtnCount; ++i) {
            const SDL_Rect r = saveAccButtonRect(i);
            if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) {
                saveAccUi.pane = 2;
                saveAccUi.btnCursor = i;
                activateSaveAccountBtn(i);
                return;
            }
        }
        if (x >= SaveAccountUiState::kAccX && x < SaveAccountUiState::kAccX + SaveAccountUiState::kAccW &&
            y >= SaveAccountUiState::kAccY + 6 && y < SaveAccountUiState::kAccY + SaveAccountUiState::kListH) {
            const int accFirst = std::max(0, saveAccUi.accCursor - visibleRows + 1);
            const int clicked = accFirst + int(y - (SaveAccountUiState::kAccY + 6)) / SaveAccountUiState::kRowH;
            if (clicked >= 0 && clicked < int(tbl.accounts.size())) {
                saveAccUi.pane = 0;
                saveAccUi.accCursor = clicked;
                saveAccUi.slotCursor = 0;
            }
            return;
        }
        if (x >= SaveAccountUiState::kSlotX && x < SaveAccountUiState::kSlotX + SaveAccountUiState::kSlotW &&
            y >= SaveAccountUiState::kSlotY + 6 && y < SaveAccountUiState::kSlotY + SaveAccountUiState::kListH &&
            !tbl.accounts.empty()) {
            const auto& acc = tbl.accounts[size_t(saveAccUi.accCursor)];
            const int slotFirst = std::max(0, saveAccUi.slotCursor - visibleRows + 1);
            const int clicked = slotFirst + int(y - (SaveAccountUiState::kSlotY + 6)) / SaveAccountUiState::kRowH;
            if (clicked >= 0 && clicked < int(acc.slots.size())) {
                saveAccUi.pane = 1;
                saveAccUi.slotCursor = clicked;
            }
            return;
        }
        if (x < SaveAccountUiState::kPanelX || x >= SaveAccountUiState::kPanelX + SaveAccountUiState::kPanelW ||
            y < SaveAccountUiState::kPanelY || y >= SaveAccountUiState::kPanelY + SaveAccountUiState::kPanelH) {
            saveAccUi.open = false;
        }
    };
    const auto handlePlayPadCode = [&](int code, bool& timingResetOut) {
        if ((appScene == AppScene::Entry) && entryOverlay == EntryOverlay::Help && !pause.paused()) {
            if (code == SDL_CONTROLLER_BUTTON_START) { helpBrowser.close(); entryOverlay = EntryOverlay::None; openSettingsOverlay(false); timingResetOut = true; }
            else if (code == SDL_CONTROLLER_BUTTON_DPAD_LEFT) { helpBrowser.prev(); }
            else if (code == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) { helpBrowser.next(); }
            else if (code == SDL_CONTROLLER_BUTTON_B) { helpBrowser.close(); entryOverlay = EntryOverlay::None; }
            return;
        }
        if ((appScene == AppScene::Entry) && entryOverlay == EntryOverlay::Maker && !pause.paused()) {
            if (code == SDL_CONTROLLER_BUTTON_START) { entryOverlay = EntryOverlay::None; openSettingsOverlay(false); timingResetOut = true; }
            else if (code == SDL_CONTROLLER_BUTTON_B) { entryOverlay = EntryOverlay::None; }
            return;
        }
        if ((appScene == AppScene::Entry) && !pause.paused()) {
            if (code == SDL_CONTROLLER_BUTTON_START) { openSettingsOverlay(false); timingResetOut = true; }
            else if (code == SDL_CONTROLLER_BUTTON_DPAD_UP) { entryMenu.move(-1); entryPressed = false; }
            else if (code == SDL_CONTROLLER_BUTTON_DPAD_DOWN) { entryMenu.move(1); entryPressed = false; }
            else if (code == SDL_CONTROLLER_BUTTON_A) { activateEntry(); timingResetOut = true; }
            else if (code == SDL_CONTROLLER_BUTTON_B) {
                // 房间等待页按 B 取消:先停掉联机握手/信令再回模式选择页。
                const bool wasRoom = entryMenu.page() == EntryPage::LanRoom;
#ifdef __SWITCH__
                entryMenu.back();
#else
                if (!entryMenu.back()) { running = false; }
#endif
                if (wasRoom) { if (lanStopAll) { lanStopAll(); } lanStatus.clear(); }
            }
            return;
        }
        if ((appScene == AppScene::RoleSelect)) {
            if (code == SDL_CONTROLLER_BUTTON_START) { openSettingsOverlay(false); timingResetOut = true; }
            else if (code == SDL_CONTROLLER_BUTTON_DPAD_UP) { roleCursor = (roleCursor + 4) % 5; }
            else if (code == SDL_CONTROLLER_BUTTON_DPAD_DOWN) { roleCursor = (roleCursor + 1) % 5; }
            else if (code == SDL_CONTROLLER_BUTTON_DPAD_LEFT || code == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) {
                const int step = code == SDL_CONTROLLER_BUTTON_DPAD_RIGHT ? 1 : -1;
                if (roleCursor == 0) { role.setFemale(!role.female()); }
                else if (roleCursor == 1) { role.setAppearance(((role.appearance() - 1 + step + 4) % 4) + 1); }
                else if (roleCursor == 2) { role.setMage(!role.mage()); }
            }
            else if (code == SDL_CONTROLLER_BUTTON_A) {
                if (roleCursor == 0) { role.setFemale(!role.female()); }
                else if (roleCursor == 1) { role.setAppearance((role.appearance() % 4) + 1); }
                else if (roleCursor == 2) { role.setMage(!role.mage()); }
                else if (roleCursor == 3) {
                    host::promptText("请输入角色名", roleName, 14);
                    clock.reset(); input.clear(); timingResetOut = true;
                } else {
                    timingResetOut |= confirmRole();
                }
            }
            else if (code == SDL_CONTROLLER_BUTTON_X) { role.setMage(!role.mage()); }
            else if (code == SDL_CONTROLLER_BUTTON_Y) {
                host::promptText("请输入角色名", roleName, 14);
                clock.reset(); input.clear(); timingResetOut = true;
            }
            else if (code == SDL_CONTROLLER_BUTTON_B) { appScene = AppScene::Entry; SDL_StopTextInput(); }
            return;
        }
        if (battle.sourceScene() && village.view() == VillageView::Pet && !bag.open && !pause.paused()) {
            if (code == SDL_CONTROLLER_BUTTON_B || code == SDL_CONTROLLER_BUTTON_START) { village.close(); petPanel = {}; }
            else if (code == SDL_CONTROLLER_BUTTON_DPAD_LEFT) { petSelectMove(-1); }
            else if (code == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) { petSelectMove(1); }
            else if (code == SDL_CONTROLLER_BUTTON_DPAD_UP) { petSelectMove(-kPetGridColumns); }
            else if (code == SDL_CONTROLLER_BUTTON_DPAD_DOWN) { petSelectMove(kPetGridColumns); }
            else if (code == SDL_CONTROLLER_BUTTON_A) { petToggleWork(); }
            clock.reset(); input.clear(); timingResetOut = true;
            return;
        }
        if (battle.sourceScene() && village.view() == VillageView::Equipment && !bag.open && !pause.paused()) {
            if (code == SDL_CONTROLLER_BUTTON_B || code == SDL_CONTROLLER_BUTTON_A || code == SDL_CONTROLLER_BUTTON_START) {
                village.close();
            } else if (code == SDL_CONTROLLER_BUTTON_DPAD_LEFT || code == SDL_CONTROLLER_BUTTON_LEFTSHOULDER) {
                village.selectEquipmentTab((village.equipmentTab() + 2) % 3);
            } else if (code == SDL_CONTROLLER_BUTTON_DPAD_RIGHT || code == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) {
                village.selectEquipmentTab((village.equipmentTab() + 1) % 3);
            } else if (code == SDL_CONTROLLER_BUTTON_X || code == SDL_CONTROLLER_BUTTON_Y) {
                village.showEquipmentHelp(!village.equipmentHelp());
            }
            clock.reset(); input.clear(); timingResetOut = true;
            return;
        }
        if (battle.sourceScene() && village.view() == VillageView::Map && !bag.open && !pause.paused()) {
            const auto maps = collectPlayableUnlockedMaps();
            if (!maps.empty()) {
                if (code == SDL_CONTROLLER_BUTTON_DPAD_LEFT || code == SDL_CONTROLLER_BUTTON_DPAD_UP) {
                    mapCursor = (mapCursor + int(maps.size()) - 1) % int(maps.size());
                } else if (code == SDL_CONTROLLER_BUTTON_DPAD_RIGHT || code == SDL_CONTROLLER_BUTTON_DPAD_DOWN) {
                    mapCursor = (mapCursor + 1) % int(maps.size());
                } else if (code == SDL_CONTROLLER_BUTTON_A) {
                    const int selected = currentMapSelectedId();
                    if (selected > 0) { timingResetOut |= enterLevel(selected); }
                }
            }
            if (code == SDL_CONTROLLER_BUTTON_B || code == SDL_CONTROLLER_BUTTON_START) { village.close(); }
            clock.reset(); input.clear(); timingResetOut = true;
            return;
        }
        if (bag.open) {
            SourceScene* scene = battle.sourceScene();
            if (code == SDL_CONTROLLER_BUTTON_B || code == SDL_CONTROLLER_BUTTON_START) {
                if (bag.mode == 1) { bag.mode = 0; } else { bag.open = false; }
            } else if (scene && bag.mode == 0) {
                // 双人:Y 在 P1/P2 的背包之间切换(单人时无效果)。
                const int owner = bag.owner == 1 && scene->coop() ? 1 : 0;
                const int count = int(scene->inventory(owner).size());
                if (code == SDL_CONTROLLER_BUTTON_Y && scene->coop()) {
                    bag.owner = owner == 0 ? 1 : 0;
                    bag.cursor = 0; bag.notice.clear(); bag.noticeTicks = 0;
                } else if (count > 0 && (code == SDL_CONTROLLER_BUTTON_DPAD_UP || code == SDL_CONTROLLER_BUTTON_DPAD_DOWN)) {
                    bag.cursor = (bag.cursor + (code == SDL_CONTROLLER_BUTTON_DPAD_UP ? count - 1 : 1)) % count;
                } else if (code == SDL_CONTROLLER_BUTTON_LEFTSHOULDER || code == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) {
                    bag.tab ^= 1;
                } else if (code == SDL_CONTROLLER_BUTTON_X) {
                    if (count > 0) { bag.mode = 1; bag.notice.clear(); bag.noticeTicks = 0; }
                } else if (code == SDL_CONTROLLER_BUTTON_A) {
                    if (count > 0 && scene->equipInventory(std::size_t(bag.cursor), owner)) { bag.notice = "装备已更换"; }
                    else { bag.notice = "该物品不能装备"; }
                    bag.noticeTicks = 120;
                }
            } else if (scene && bag.mode == 1 && bag.cursor < int(scene->inventory(bag.owner).size())) {
                const int owner = bag.owner == 1 && scene->coop() ? 1 : 0;
                if (code == SDL_CONTROLLER_BUTTON_X) {
                    const Equipment& item = scene->inventory(owner)[std::size_t(bag.cursor)];
                    SourceScene::EnhanceRequest request;
                    request.matchingGems = std::min(3, scene->materialCount(equipmentGemKind(item.id)));
                    request.luckGem = bag.luck; request.wishGem = bag.wish; request.protectGem = bag.protect;
                    const EnhanceResult result = scene->enhanceInventory(std::size_t(bag.cursor), request, owner);
                    bag.notice = !result.attempted ? "无法强化" : result.success ? "强化成功" :
                                 result.destroyed ? "强化失败，装备已损毁" : "强化失败，装备保留";
                    bag.noticeTicks = 120;
                    const int remaining = int(scene->inventory(owner).size());
                    bag.cursor = remaining > 0 ? std::clamp(bag.cursor, 0, remaining - 1) : 0;
                } else if (code == SDL_CONTROLLER_BUTTON_Y) {
                    bag.luck = !bag.luck;
                } else if (code == SDL_CONTROLLER_BUTTON_LEFTSHOULDER) {
                    bag.wish = !bag.wish;
                } else if (code == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) {
                    bag.protect = !bag.protect;
                } else if (code == SDL_CONTROLLER_BUTTON_A) {
                    bag.mode = 0;
                }
            }
            clock.reset(); input.clear(); timingResetOut = true;
            return;
        }
        if (code == SDL_CONTROLLER_BUTTON_START) {
            openSettingsOverlay(appScene == AppScene::Play);
            timingResetOut = true;
            return;
        }
        if (pause.paused()) {
            if (code == SDL_CONTROLLER_BUTTON_BACK) {
                openSettingsOverlay(true);
                timingResetOut = true;
            } else if (code == SDL_CONTROLLER_BUTTON_B || code == keymap.binding(BindAction::Pause).pad) {
                pause.resume(); clock.reset(); input.clear(); timingResetOut = true;
            }
            return;
        }
        if (!(appScene == AppScene::Entry) && code == keymap.binding(BindAction::Bag).pad &&
            battle.sourceScene() && bagAssets.ready) {
            bag.open = true; bag.mode = 0; bag.tab = 0; bag.owner = 0; bag.cursor = 0; bag.notice.clear(); bag.noticeTicks = 0;
            bag.luck = bag.wish = bag.protect = false;
            clock.reset(); input.clear(); timingResetOut = true;
            return;
        }
        if (!(appScene == AppScene::Entry) && code == SDL_CONTROLLER_BUTTON_A && village.view() == VillageView::Map) {
            timingResetOut |= enterLevel(1); return;
        }
        if (code == SDL_CONTROLLER_BUTTON_B && village.view() != VillageView::World) { village.close(); return; }
#ifndef __SWITCH__
        if (code == SDL_CONTROLLER_BUTTON_BACK && !padBoundAnywhere(code)) { running = false; return; }
#endif
        if (code == keymap.binding(BindAction::Pause).pad) {
            openSettingsOverlay(true); timingResetOut = true; return;
        }
        if (code == keymap.binding(BindAction::Mute).pad) { audio.toggleMute(); }
        if (code == keymap.binding(BindAction::Reset).pad && !record && !replay) {
            battle.reset(); previous = battle.player();
            previousCamera = battle.sourceScene() ? battle.sourceScene()->cameraX() : 0;
            clock.reset(); input.clear(); timingResetOut = true;
        }
        input.jump |= code == keymap.binding(BindAction::Jump).pad;
        input.attack |= code == keymap.binding(BindAction::Attack).pad;
        input.left |= code == keymap.binding(BindAction::MoveLeft).pad;
        input.right |= code == keymap.binding(BindAction::MoveRight).pad;
        input.fast1 |= code == keymap.binding(BindAction::Fast1).pad;
        input.fast2 |= code == keymap.binding(BindAction::Fast2).pad;
        input.fast3 |= code == keymap.binding(BindAction::Fast3).pad;
        input.fast4 |= code == keymap.binding(BindAction::Fast4).pad;
    };
    const auto handlePointerMotion = [&](float x, float y) {
        if (saveAccUi.open || keyMapUi.open || settingsUi.open || pause.paused() || gameOver.active) { return; }
        if ((appScene == AppScene::Entry) && entryOverlay == EntryOverlay::None) {
            const EntryButton* buttons = entryButtons();
            for (int i = 0; i < entryButtonCount(); ++i) {
                const SDL_Rect& hit = buttons[i].hit;
                if (x >= hit.x && x < hit.x + hit.w && y >= hit.y && y < hit.y + hit.h) { entryMenu.setSelection(i); break; }
            }
            return;
        }
        if ((appScene == AppScene::Play) && village.view() == VillageView::Pet && battle.sourceScene()) {
            petPanel.hover = -1;
            const auto& pets = battle.sourceScene()->pets();
            for (std::size_t i = 0; i < pets.size() && i < std::size_t(kPetGridCapacity); ++i) {
                int cx = 0, cy = 0; petSlotCenter(int(i), cx, cy);
                if (x >= cx - kPetIconSize / 2 && x < cx + kPetIconSize / 2 &&
                    y >= cy - kPetIconSize / 2 && y < cy + kPetIconSize / 2) {
                    petPanel.hover = int(i); break;
                }
            }
        }
    };
    const auto handlePointerDown = [&](float x, float y, bool& timingResetOut) {
        if (saveAccUi.open) {
            handleSaveAccountPointerDown(x, y);
            clock.reset(); input.clear(); timingResetOut = true;
            return;
        }
        if (keyMapUi.open) {
            handleKeyMapMouseDown(x, y, controller, saveBase, keymap, keyMapUi, entryOverlay, settings.language);
            clock.reset(); input.clear(); timingResetOut = true;
            return;
        }
        if (settingsUi.open) {
            handleSettingsPointerDown(x, y, timingResetOut);
            return;
        }
        if (pause.paused()) {
            if (x >= 280 && x < 480 && y >= 306 && y < 332) {
                openSettingsOverlay(true);
            } else {
                pause.resume();
            }
            clock.reset(); input.clear(); timingResetOut = true;
            return;
        }
        if (gameOver.active) {
            if (gameOver.finished) {
                if (returnVillageAfterDefeat()) { timingResetOut = true; }
                else { std::fprintf(stderr, "Defeat return failed; staying on the defeat board\n"); }
            }
            return;
        }
        if (!(appScene == AppScene::Entry) && !(appScene == AppScene::RoleSelect) && battle.sourceScene() && bagAssets.ready) {
            const bool hudBag = x >= 232 && x < 312 && y >= 38 && y < 72;
            const bool closeButton = bag.open && bag.mode == 0 && x >= 748 && x < 778 && y >= 104 && y < 132;
            if (bag.open ? (closeButton || hudBag) : hudBag) {
                bag.open = !bag.open; bag.mode = 0; bag.notice.clear(); bag.noticeTicks = 0;
                clock.reset(); input.clear(); timingResetOut = true;
                return;
            }
        }
        if (bag.open && battle.sourceScene()) {
            SourceScene* scene = battle.sourceScene();
            if (bag.mode == 0) {
                const int ox = 172, oy = 100;
                // 双人:点击左上角角色信息行切换 P1/P2 的背包。
                if (scene->coop() && x >= ox + 16 && x < ox + 240 && y >= oy + 44 && y < oy + 72) {
                    bag.owner = bag.owner == 1 ? 0 : 1;
                    bag.cursor = 0; bag.notice.clear(); bag.noticeTicks = 0;
                    clock.reset(); input.clear(); timingResetOut = true; return;
                }
                if (x >= ox + 366 && x < ox + 598 && y >= oy + 36 && y < oy + 62) {
                    bag.tab ^= 1; clock.reset(); input.clear(); timingResetOut = true; return;
                }
                const int owner = bag.owner == 1 && scene->coop() ? 1 : 0;
                const int count = int(scene->inventory(owner).size());
                if (count > 0 && x >= ox + 366 && x < ox + 598 && y >= oy + 66 && y < oy + 306) {
                    const int first = std::max(0, bag.cursor - 5);
                    const int row = int(y - (oy + 66)) / 40;
                    const int idx = first + row;
                    if (idx >= 0 && idx < count) {
                        if (bag.cursor == idx) {
                            bag.notice = scene->equipInventory(std::size_t(idx), owner) ? "装备已更换，属性已重新计算" : "该物品不能装备";
                            bag.noticeTicks = 120;
                        } else {
                            bag.cursor = idx;
                        }
                        clock.reset(); input.clear(); timingResetOut = true; return;
                    }
                }
            } else if (bag.mode == 1) {
                const int ox = 142, oy = 102;
                if (y >= oy + 120 && y < oy + 144 && x >= ox + 296 && x < ox + 520) { bag.luck = !bag.luck; }
                else if (y >= oy + 144 && y < oy + 168 && x >= ox + 296 && x < ox + 520) { bag.wish = !bag.wish; }
                else if (y >= oy + 168 && y < oy + 192 && x >= ox + 296 && x < ox + 520) { bag.protect = !bag.protect; }
                clock.reset(); input.clear(); timingResetOut = true;
            }
            return;
        }
        if ((appScene == AppScene::Entry) && entryOverlay == EntryOverlay::None) {
            if (lanPageActive()) {
                // 联机页的文本行命中区与 drawLanMenuPage 的布局一致。
                int row = -1;
                if (entryMenu.page() == EntryPage::LanMenu || entryMenu.page() == EntryPage::NetMenu ||
                    entryMenu.page() == EntryPage::NetClient) {
                    // 主机/互联网页与互联网加入页都是最左边一列行(行距 40px)。
                    if (x >= 340 && x < 880 && y >= 246) {
                        row = int((y - 252) / 40);
                        const int count = entryMenu.itemCount();
                        if (row >= 0 && row < count) { entryMenu.setSelection(row); entryPressed = true; entryPressedIndex = row; }
                    }
                } else if (entryMenu.page() == EntryPage::LanRoom) {
                    // 房间等待页:整块"取消"行(位于 y=252+128=380 附近)。
                    if (x >= 340 && x < 880 && y >= 372 && y < 412) {
                        entryMenu.setSelection(0); entryPressed = true; entryPressedIndex = 0;
                    }
                } else {
                    const int rooms = entryMenu.lanRoomCount();
                    if (x >= 340 && x < 880 && y >= 246 && y < 252 + rooms * 32) {
                        row = int((y - 252) / 32);
                        if (row >= 0 && row < rooms) { entryMenu.setSelection(row); entryPressed = true; entryPressedIndex = row; }
                    } else if (x >= 340 && x < 880 && y >= 252 + 6 * 32 + 8 && y < 252 + 6 * 32 + 40) {
                        entryMenu.setSelection(rooms); entryPressed = true; entryPressedIndex = rooms;
                    }
                }
                return;
            }
            const EntryButton* buttons = entryButtons();
            entryPressed = false; entryPressedIndex = -1;
            for (int i = 0; i < entryButtonCount(); ++i) {
                const SDL_Rect& hit = buttons[i].hit;
                if (x >= hit.x && x < hit.x + hit.w && y >= hit.y && y < hit.y + hit.h) {
                    entryMenu.setSelection(i); entryPressed = true; entryPressedIndex = i; break;
                }
            }
            return;
        }
        if ((appScene == AppScene::RoleSelect)) {
            if (y >= 143 && y <= 243 && x >= 663 && x < 758) { role.setFemale(false); roleCursor = 0; }
            else if (y >= 143 && y <= 243 && x >= 803 && x < 898) { role.setFemale(true); roleCursor = 0; }
            else if (y >= 262 && y <= 328 && x >= 636 && x < 930) { role.setAppearance(std::clamp(int((x - 640) / 75) + 1, 1, 4)); roleCursor = 1; }
            else if (y >= 340 && y <= 406 && x >= 636 && x < 704) { role.setMage(false); roleCursor = 2; }
            else if (y >= 340 && y <= 406 && x >= 711 && x < 779) { role.setMage(true); roleCursor = 2; }
            else if (y >= 422 && y <= 452 && x >= 664 && x <= 858) {
                roleCursor = 3;
                host::promptText("请输入角色名", roleName, 14);
                clock.reset(); input.clear(); timingResetOut = true;
            }
            else if (y >= 495 && y <= 550 && x >= 680 && x <= 890) { roleCursor = 4; timingResetOut |= confirmRole(); }
            return;
        }
        if (!(appScene == AppScene::Entry) && village.view() == VillageView::Map) {
            if (x >= 764 && x < 846 && y >= 502 && y < 536) { village.close(); return; }
            for (int i = kMapButtonCount - 1; i >= 0; --i) {
                const SDL_Rect& box = mapButtons.boxes[std::size_t(i)];
                if (box.w <= 0 || !hasMapId(unlockedMaps, i + 1)) { continue; }
                const int px = int(x), py = int(y);
                if (px < box.x || py < box.y || px >= box.x + box.w || py >= box.y + box.h) { continue; }
                const auto& mask = mapButtons.hitMasks[std::size_t(i)];
                const std::size_t bit = std::size_t(py) * std::size_t(mapButtons.maskWidths[std::size_t(i)]) + std::size_t(px);
                if (mask.empty() || !(mask[bit / 32] & (std::uint32_t(1) << (bit % 32)))) { continue; }
                std::string levelFile, nearFile, farFile;
                if (levelImplemented(i + 1) && levelAssetPaths(i + 1, levelFile, nearFile, farFile)) {
                    timingResetOut |= enterLevel(i + 1);
                } else { std::printf("map_unimplemented=%d\n", i + 1); }
                break;
            }
            return;
        }
        if (!(appScene == AppScene::Entry) && (village.view() == VillageView::Pet || village.view() == VillageView::Equipment)) {
            if (x >= 725 && x <= 757 && y >= 150 && y <= 182) { village.close(); petPanel = {}; }
            else if (village.view() == VillageView::Pet) {
                SourceScene* scene = battle.sourceScene();
                if (scene) {
                    const auto& pets = scene->pets();
                    const int workX = kPetPanelX + kPetWorkButtonX, workY = kPetPanelY + kPetWorkButtonY;
                    int hit = -1;
                    for (std::size_t i = 0; i < pets.size() && i < std::size_t(kPetGridCapacity); ++i) {
                        int cx = 0, cy = 0; petSlotCenter(int(i), cx, cy);
                        if (x >= cx - kPetIconSize / 2 && x < cx + kPetIconSize / 2 &&
                            y >= cy - kPetIconSize / 2 && y < cy + kPetIconSize / 2) { hit = int(i); break; }
                    }
                    if (hit >= 0) { petPanel.selected = hit; petPanel.hover = hit; }
                    else if (petPanel.selected >= 0 && x >= workX && x < workX + 50 && y >= workY && y < workY + 23) {
                        petToggleWork();
                    } else if (x >= kPetPanelX && x < kPetPanelX + 606 && y >= kPetPanelY && y < kPetPanelY + 333) {
                        petPanel.selected = -1;
                    }
                }
            }
            else if (village.view() == VillageView::Equipment) {
                if (y >= 207 && y <= 234 && x >= 174 && x <= 365) { village.selectEquipmentTab(int(x - 174) / 64); }
                else if (x >= 740 && x <= 775 && y >= 200 && y <= 245) { village.showEquipmentHelp(false); }
                else if (x >= 740 && x <= 775 && y >= 245 && y <= 295) { village.showEquipmentHelp(true); }
            }
        }
    };
    const auto handlePointerUp = [&](float x, float y, bool& timingResetOut) {
        if (keyMapUi.open) { return; }
        if ((appScene == AppScene::Entry) && entryOverlay != EntryOverlay::None) {
            const int hit = overlayButtonAt(x, y);
            if (hit == 1) { helpBrowser.prev(); }
            else if (hit == 2) { helpBrowser.next(); }
            else if (hit == 3) { helpBrowser.close(); entryOverlay = EntryOverlay::None; }
            return;
        }
        if ((appScene == AppScene::Entry)) {
            const EntryButton* buttons = entryButtons();
            int hitIndex = -1;
            for (int i = 0; i < entryButtonCount(); ++i) {
                const SDL_Rect& hit = buttons[i].hit;
                if (x >= hit.x && x < hit.x + hit.w && y >= hit.y && y < hit.y + hit.h) { hitIndex = i; break; }
            }
            if (entryPressed && hitIndex != -1 && hitIndex == entryPressedIndex && !pause.paused()) {
                activateEntry(); timingResetOut = true;
            }
            entryPressed = false; entryPressedIndex = -1;
        }
    };
    while (running && host::pump()) {
        const Uint64 now = SDL_GetPerformanceCounter();
        const double elapsed = double(now - last) / frequency;
        last = now;
        bool timingReset = false;
        // 局域网:每帧先处理握手/收发/同步(含客机 START_GAME 后载入关卡)。
        // 单机/本地双人 lanMode==0,这一步直接返回。
        if (lanPollAndSync) { lanPollAndSync(); }
        SDL_Event event;
        if (smokeEntry && (appScene == AppScene::Entry) && !(appScene == AppScene::RoleSelect) && (frameCount == 1 || frameCount == 3)) {
            SDL_Event simulated{}; simulated.type = SDL_KEYDOWN; simulated.key.keysym.scancode = SDL_SCANCODE_RETURN;
            SDL_PushEvent(&simulated);
        }
        // 主菜单 -> 第 1 行(双人) -> 双人页第 2 行(互联网) -> Enter,停在 NetMenu。
        if (smokeNetMenu && (appScene == AppScene::Entry) && entryOverlay == EntryOverlay::None) {
            SDL_Scancode key = SDL_SCANCODE_UNKNOWN;
            if (frameCount == 1) { key = SDL_SCANCODE_DOWN; }        // 主菜单 0 -> 1(双人)
            else if (frameCount == 3) { key = SDL_SCANCODE_RETURN; } // 进入双人子菜单
            else if (frameCount == 6) { key = SDL_SCANCODE_DOWN; }   // 第 1 行:局域网
            else if (frameCount == 8) { key = SDL_SCANCODE_DOWN; }   // 第 2 行:互联网
            else if (frameCount == 10) { key = SDL_SCANCODE_RETURN; } // 进入互联网模式页
            else if (frameCount == 13 && entryMenu.page() == EntryPage::NetMenu) { key = SDL_SCANCODE_DOWN; }
            else if (frameCount == 15) { key = SDL_SCANCODE_RETURN; } // 进入房间码输入页
            if (key != SDL_SCANCODE_UNKNOWN) {
                SDL_Event simulated{}; simulated.type = SDL_KEYDOWN; simulated.key.keysym.scancode = key;
                SDL_PushEvent(&simulated);
            }
        }
        if (smokeContinue && appScene == AppScene::Entry && entryOverlay == EntryOverlay::None) {
            SDL_Scancode key = SDL_SCANCODE_UNKNOWN;
            if (frameCount == 1) { key = SDL_SCANCODE_RETURN; }
            else if (frameCount == 3) { key = SDL_SCANCODE_DOWN; }
            else if (frameCount == 5) { key = SDL_SCANCODE_RETURN; }
            if (key != SDL_SCANCODE_UNKNOWN) {
                SDL_Event simulated{}; simulated.type = SDL_KEYDOWN; simulated.key.keysym.scancode = key;
                SDL_PushEvent(&simulated);
            }
        }
        if (smokeFlow) {
            SDL_Event simulated{};
            if (flowStage == kFlowEntry && (appScene == AppScene::Entry)) {
                simulated.type = SDL_KEYDOWN; simulated.key.keysym.scancode = SDL_SCANCODE_RETURN;
                SDL_PushEvent(&simulated);
            } else if (flowStage == kFlowEntry && (appScene == AppScene::RoleSelect)) {
                flowStage = 1;
            } else if (flowStage == kFlowRole && (appScene == AppScene::RoleSelect)) {
                simulated.type = SDL_KEYDOWN; simulated.key.keysym.scancode = SDL_SCANCODE_RETURN; SDL_PushEvent(&simulated);
            } else if ((flowStage == kFlowPet && village.view() == VillageView::Pet) || (flowStage == kFlowEquipment && village.view() == VillageView::Equipment)) {
                simulated.type = SDL_KEYDOWN; simulated.key.keysym.scancode = SDL_SCANCODE_ESCAPE;
                SDL_PushEvent(&simulated); ++flowStage;
            } else if (flowStage == kFlowMap && village.view() == VillageView::Map) {
                simulated.type = SDL_MOUSEBUTTONDOWN; simulated.button.button = SDL_BUTTON_LEFT;
                if (smokeMapUnimplemented) {
                    // btn13 is the last map and is still unported; a click
                    // prints map_unimplemented=13 without leaving the map.
                    simulated.button.x = 389; simulated.button.y = 184;
                    SDL_PushEvent(&simulated);
                }
                // (249,437) is opaque on btn2 and clear on btn3..13, so the
                // level-two flow no longer collides with the ported btn12.
                simulated.button.x = smokeFlow2 ? 249 : 300; simulated.button.y = smokeFlow2 ? 437 : 160;
                SDL_PushEvent(&simulated); flowStage = 7;
            } else if (flowStage == kFlowLevel && battle.sourceScene() &&
                       battle.sourceScene()->level().id() == (smokeFlow2 ? 2 : 1)) { flowStage = 8; }
        }
        if (smokeDefeat && gameOver.active) {
            if (gameOver.finished && defeatFinishedFrame < 0) { defeatFinishedFrame = frameCount; }
            if (defeatFinishedFrame >= 0 && frameCount >= defeatFinishedFrame + 10 && !defeatKeySent) {
                SDL_Event simulated{};
                simulated.type = SDL_KEYDOWN; simulated.key.keysym.scancode = SDL_SCANCODE_SPACE;
                SDL_PushEvent(&simulated); defeatKeySent = true;
            }
        }
        while (SDL_PollEvent(&event)) {
            if (inputLog && (event.type == SDL_KEYDOWN || event.type == SDL_KEYUP || event.type == SDL_WINDOWEVENT)) {
                std::fprintf(inputLog, "event=%u window_event=%u scancode=%d keycode=%d repeat=%d focused=%d manual=%d tick=%u\n",
                    event.type, event.type == SDL_WINDOWEVENT ? event.window.event : 0,
                    event.type == SDL_KEYDOWN || event.type == SDL_KEYUP ? event.key.keysym.scancode : 0,
                    event.type == SDL_KEYDOWN || event.type == SDL_KEYUP ? event.key.keysym.sym : 0,
                    event.type == SDL_KEYDOWN || event.type == SDL_KEYUP ? event.key.repeat : 0,
                    int(pause.focused), int(pause.manual), battle.ticks());
                std::fflush(inputLog);
            }
            if (event.type == SDL_QUIT) { running = false; }
            if (event.type == SDL_CONTROLLERDEVICEADDED) { openController(); }
            if (event.type == SDL_CONTROLLERDEVICEREMOVED && controller &&
                SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(controller)) == event.cdevice.which) {
                SDL_GameControllerClose(controller); controller = nullptr; input.clear();
                pause.manual = true; clock.reset(); timingReset = true; openController();
            }
            if (event.type == SDL_WINDOWEVENT && !smokeFrames && !smokeTicks &&
                (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST || event.window.event == SDL_WINDOWEVENT_FOCUS_GAINED)) {
                pause.focused = event.window.event == SDL_WINDOWEVENT_FOCUS_GAINED;
#ifndef __SWITCH__
                if (pause.focused && (appScene == AppScene::RoleSelect)) { SDL_StartTextInput(); }
                else if (!pause.focused) { SDL_StopTextInput(); }
#else
                if (!pause.focused) { SDL_StopTextInput(); }
#endif
                clock.reset(); input.clear(); timingReset = true;
            }
            if (event.type == SDL_APP_WILLENTERBACKGROUND || event.type == SDL_APP_DIDENTERFOREGROUND) {
                pause.foreground = event.type == SDL_APP_DIDENTERFOREGROUND;
                clock.reset(); input.clear(); timingReset = true;
            }
            if (event.type == SDL_MOUSEMOTION) {
                float x = 0, y = 0; SDL_RenderWindowToLogical(renderer, event.motion.x, event.motion.y, &x, &y);
                handlePointerMotion(x, y);
                continue;
            }
            if (event.type == SDL_MOUSEBUTTONDOWN && event.button.button == SDL_BUTTON_LEFT) {
                float x = 0, y = 0; SDL_RenderWindowToLogical(renderer, event.button.x, event.button.y, &x, &y);
                handlePointerDown(x, y, timingReset);
                continue;
            }
            if (event.type == SDL_MOUSEBUTTONUP && event.button.button == SDL_BUTTON_LEFT) {
                float x = 0, y = 0; SDL_RenderWindowToLogical(renderer, event.button.x, event.button.y, &x, &y);
                handlePointerUp(x, y, timingReset);
                continue;
            }
            if (event.type == SDL_FINGERMOTION) {
                float x = 0, y = 0; fingerToLogical(renderer, window, event.tfinger.x, event.tfinger.y, x, y);
                handlePointerMotion(x, y);
                continue;
            }
            if (event.type == SDL_FINGERDOWN) {
                float x = 0, y = 0; fingerToLogical(renderer, window, event.tfinger.x, event.tfinger.y, x, y);
                handlePointerDown(x, y, timingReset);
                continue;
            }
            if (event.type == SDL_FINGERUP) {
                float x = 0, y = 0; fingerToLogical(renderer, window, event.tfinger.x, event.tfinger.y, x, y);
                handlePointerUp(x, y, timingReset);
                continue;
            }
            if (event.type == SDL_TEXTINPUT && (appScene == AppScene::RoleSelect) && !pause.paused()) {
                std::string candidate = roleName + event.text.text;
                if (utf8NameUnits(candidate) <= 14) { roleName = candidate; }
                continue;
            }
            // 互联网加入页:用 IME/SDL 文本输入直接累积房间码(允许小写与分隔符,
            // 连接时统一归一化)。房间码只需 6 位字母数字,加 2 位余量。
            if (event.type == SDL_TEXTINPUT && entryMenu.page() == EntryPage::NetClient && !pause.paused()) {
                std::string candidate = lanRoomCode + event.text.text;
                if (candidate.size() <= 10) { lanRoomCode = candidate; entryMenu.setRoomCode(lanRoomCode); }
                continue;
            }
            if (event.type == SDL_KEYDOWN && !event.key.repeat) {
                if (!smokeFrames) { gamepadMode = false; }
                const auto key = event.key.keysym.scancode == SDL_SCANCODE_UNKNOWN ?
                    SDL_GetScancodeFromKey(event.key.keysym.sym) : event.key.keysym.scancode;
                if (saveAccUi.open) {
                    handleSaveAccountKeyDown(int(key));
                    clock.reset(); input.clear(); timingReset = true;
                    continue;
                }
                if (keyMapUi.open) {
                    handleKeyMapKeyDown(int(key), controller, saveBase, keymap, keyMapUi, entryOverlay, settings.language);
                    clock.reset(); input.clear(); timingReset = true;
                    continue;
                }
                if (settingsUi.open) {
                    handleSettingsKeyDown(int(key), timingReset);
                    clock.reset(); input.clear(); timingReset = true;
                    continue;
                }
                if (key == SDL_SCANCODE_F1 || key == SDL_SCANCODE_F10) {
                    openSettingsOverlay(appScene == AppScene::Play);
                    timingReset = true;
                    continue;
                }
                if (pause.paused() && key == SDL_SCANCODE_TAB) {
                    openSettingsOverlay(true);
                    timingReset = true;
                    continue;
                }
                if ((appScene == AppScene::Entry) && entryOverlay == EntryOverlay::Help && !pause.paused()) {
                    if (key == SDL_SCANCODE_LEFT || key == SDL_SCANCODE_A) { helpBrowser.prev(); }
                    else if (key == SDL_SCANCODE_RIGHT || key == SDL_SCANCODE_D) { helpBrowser.next(); }
                    else if (key == SDL_SCANCODE_ESCAPE || key == SDL_SCANCODE_B) { helpBrowser.close(); entryOverlay = EntryOverlay::None; }
                    continue;
                }
                if ((appScene == AppScene::Entry) && entryOverlay == EntryOverlay::Maker && !pause.paused()) {
                    if (key == SDL_SCANCODE_ESCAPE || key == SDL_SCANCODE_B) { entryOverlay = EntryOverlay::None; }
                    continue;
                }
                if ((appScene == AppScene::Entry) && !pause.paused()) {
                    if (key == SDL_SCANCODE_UP || key == SDL_SCANCODE_W) { entryMenu.move(-1); entryPressed = false; }
                    else if (key == SDL_SCANCODE_DOWN || key == SDL_SCANCODE_S) { entryMenu.move(1); entryPressed = false; }
                    else if (key == SDL_SCANCODE_BACKSPACE && entryMenu.page() == EntryPage::NetClient && !lanRoomCode.empty()) {
                        lanRoomCode.pop_back(); entryMenu.setRoomCode(lanRoomCode);
                    }
                    else if (key == SDL_SCANCODE_RETURN || key == SDL_SCANCODE_SPACE) { activateEntry(); timingReset = true; }
                    else if (key == SDL_SCANCODE_ESCAPE) {
                        // 房间等待页 ESC 取消:停掉联机后再返回上一级。
                        const bool wasRoom = entryMenu.page() == EntryPage::LanRoom;
                        if (!entryMenu.back()) { running = false; }
                        if (wasRoom) { if (lanStopAll) { lanStopAll(); } lanStatus.clear(); }
                    }
                    continue;
                }
                if ((appScene == AppScene::RoleSelect)) {
                    if (key == SDL_SCANCODE_RETURN && !pause.paused()) { timingReset |= confirmRole(); }
                    else if (key == SDL_SCANCODE_ESCAPE) { appScene = AppScene::Entry; SDL_StopTextInput(); }
                    else if (key == SDL_SCANCODE_BACKSPACE) { removeLastCodepoint(roleName); }
                    else if (key == SDL_SCANCODE_Q) { role.setFemale(false); }
                    else if (key == SDL_SCANCODE_E) { role.setFemale(true); }
                    else if (key == SDL_SCANCODE_TAB) { role.setMage(!role.mage()); }
                    else if (key >= SDL_SCANCODE_1 && key <= SDL_SCANCODE_4) { role.setAppearance(int(key - SDL_SCANCODE_1) + 1); }
                    continue;
                }
                if (battle.sourceScene() && village.view() == VillageView::Pet && !bag.open && !pause.paused()) {
                    if (key == SDL_SCANCODE_ESCAPE || key == SDL_SCANCODE_B) { village.close(); petPanel = {}; }
                    else if (key == SDL_SCANCODE_LEFT || key == SDL_SCANCODE_A) { petSelectMove(-1); }
                    else if (key == SDL_SCANCODE_RIGHT || key == SDL_SCANCODE_D) { petSelectMove(1); }
                    else if (key == SDL_SCANCODE_UP || key == SDL_SCANCODE_W) { petSelectMove(-kPetGridColumns); }
                    else if (key == SDL_SCANCODE_DOWN || key == SDL_SCANCODE_S) { petSelectMove(kPetGridColumns); }
                    else if (key == SDL_SCANCODE_RETURN) { petToggleWork(); }
                    clock.reset(); input.clear(); timingReset = true;
                    continue;
                }
                if (bag.open) {
                    SourceScene* scene = battle.sourceScene();
                    if (key == SDL_SCANCODE_B || key == SDL_SCANCODE_ESCAPE) {
                        // One close leaves the bag; at the GoodsConsolidate NPC
                        // the panel behind it stays open like the original.
                        if (bag.mode == 1) { bag.mode = 0; } else { bag.open = false; }
                    } else if (scene && bag.mode == 0) {
                        const int owner = bag.owner == 1 && scene->coop() ? 1 : 0;
                        const int count = int(scene->inventory(owner).size());
                        if (key == SDL_SCANCODE_Q && scene->coop()) {
                            // 双人:Q 在 P1/P2 的背包之间切换。
                            bag.owner = owner == 0 ? 1 : 0;
                            bag.cursor = 0; bag.notice.clear(); bag.noticeTicks = 0;
                        } else if (key == SDL_SCANCODE_UP || key == SDL_SCANCODE_W || key == SDL_SCANCODE_DOWN || key == SDL_SCANCODE_S) {
                            if (count > 0) {
                                bag.cursor = (bag.cursor + (key == SDL_SCANCODE_UP || key == SDL_SCANCODE_W ? count - 1 : 1)) % count;
                            }
                        } else if (key == SDL_SCANCODE_TAB || key == SDL_SCANCODE_LEFT || key == SDL_SCANCODE_RIGHT) {
                            bag.tab ^= 1;
                        } else if (key == SDL_SCANCODE_E) {
                            if (count > 0) { bag.mode = 1; bag.notice.clear(); bag.noticeTicks = 0; }
                        } else if (key == SDL_SCANCODE_RETURN) {
                            if (count > 0 && scene->equipInventory(std::size_t(bag.cursor), owner)) {
                                bag.notice = "装备已更换，属性已重新计算";
                            } else {
                                bag.notice = "该物品不能装备";
                            }
                            bag.noticeTicks = 120;
                        }
                    } else if (scene && bag.mode == 1 && bag.cursor < int(scene->inventory(bag.owner).size())) {
                        const int owner = bag.owner == 1 && scene->coop() ? 1 : 0;
                        if (key == SDL_SCANCODE_1) { bag.luck = !bag.luck; }
                        else if (key == SDL_SCANCODE_2) { bag.wish = !bag.wish; }
                        else if (key == SDL_SCANCODE_3) { bag.protect = !bag.protect; }
                        else if (key == SDL_SCANCODE_E) { bag.mode = 0; }
                        else if (key == SDL_SCANCODE_RETURN) {
                            const Equipment& item = scene->inventory(owner)[std::size_t(bag.cursor)];
                            SourceScene::EnhanceRequest request;
                            request.matchingGems = std::min(3, scene->materialCount(equipmentGemKind(item.id)));
                            request.luckGem = bag.luck;
                            request.wishGem = bag.wish;
                            request.protectGem = bag.protect;
                            const EnhanceResult result = scene->enhanceInventory(std::size_t(bag.cursor), request, owner);
                            if (!result.attempted) { bag.notice = "无法强化：缺少对应强化石或特殊宝石"; }
                            else if (result.success) { bag.notice = "强化成功，装备等级提升"; }
                            else if (result.destroyed) { bag.notice = "强化失败，装备已损毁"; }
                            else { bag.notice = "强化失败，装备保留"; }
                            bag.noticeTicks = 120;
                            const int remaining = int(scene->inventory(owner).size());
                            bag.cursor = remaining > 0 ? std::clamp(bag.cursor, 0, remaining - 1) : 0;
                        }
                    }
                    clock.reset(); input.clear(); timingReset = true;
                    continue;
                }
                if (keymap.matchesKey(BindAction::Bag, int(key)) && battle.sourceScene() && bagAssets.ready && !pause.paused()) {
                    bag.open = true; bag.mode = 0; bag.tab = 0; bag.owner = 0; bag.cursor = 0; bag.notice.clear(); bag.noticeTicks = 0;
                    bag.luck = bag.wish = bag.protect = false;
                    clock.reset(); input.clear(); timingReset = true;
                    continue;
                }
                if (key == SDL_SCANCODE_ESCAPE) {
                    if (battle.sourceScene() && battle.sourceScene()->level().id() == 0 && village.view() != VillageView::World) { village.close(); }
                    else { running = false; }
                }
                if (key == SDL_SCANCODE_RETURN && village.view() == VillageView::Map && nextLevelPath && nextBackgroundPath && !record && !replay) {
                    timingReset |= enterLevel(1);
                }
                if (key == SDL_SCANCODE_3 && village.view() == VillageView::Map && levelsDirPath && !record && !replay) {
                    timingReset |= enterLevel(3);
                    continue;
                }
                if (key == SDL_SCANCODE_2 && village.view() == VillageView::Map && level2Path && background2Path && !record && !replay) {
                    timingReset |= enterLevel(2);
                    continue;
                }
                if (keymap.matchesKey(BindAction::Pause, int(key))) { pause.toggleManual(); clock.reset(); input.clear(); timingReset = true; }
                if (keymap.matchesKey(BindAction::Mute, int(key))) { audio.toggleMute(); }
                if (key == SDL_SCANCODE_RETURN && pause.paused()) { pause.resume(); clock.reset(); input.clear(); timingReset = true; }
                if (keymap.matchesKey(BindAction::Reset, int(key)) && !record && !replay) { battle.reset(); previous = battle.player(); previousCamera = battle.sourceScene() ? battle.sourceScene()->cameraX() : 0; comboHits = 0; comboTimer = 0; comboAlpha = 0.0f; lastHitEvents = battle.hitEvents(); clock.reset(); input.clear(); timingReset = true; }
                if (!pause.paused()) {
                    input.jump |= keymap.matchesKey(BindAction::Jump, int(key));
                    input.attack |= keymap.matchesKey(BindAction::Attack, int(key));
                    input.left |= keymap.matchesKey(BindAction::MoveLeft, int(key));
                    input.right |= keymap.matchesKey(BindAction::MoveRight, int(key));
                    input.fast1 |= keymap.matchesKey(BindAction::Fast1, int(key));
                    input.fast2 |= keymap.matchesKey(BindAction::Fast2, int(key));
                    input.fast3 |= keymap.matchesKey(BindAction::Fast3, int(key));
                    input.fast4 |= keymap.matchesKey(BindAction::Fast4, int(key));
                    // 双人 P2 键盘输入:箭头方向键移动,Num lock 区 4/6 亦可;
                    // `.` 跳,`/` 攻(在标准键位上与 WASD 分离)。
                    if (coopActive) {
                        inputCoop.left |= key == SDL_SCANCODE_LEFT || key == SDL_SCANCODE_KP_4;
                        inputCoop.right |= key == SDL_SCANCODE_RIGHT || key == SDL_SCANCODE_KP_6;
                        inputCoop.jump |= key == SDL_SCANCODE_PERIOD;
                        inputCoop.attack |= key == SDL_SCANCODE_SLASH;
                    }
                }
            }
            if (event.type == SDL_CONTROLLERBUTTONDOWN && controller &&
                SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(controller)) == event.cbutton.which) {
                gamepadMode = true;
                const auto button = event.cbutton.button;
                if (gameOver.active) {
                    if (gameOver.finished && !pause.paused()) {
                        if (returnVillageAfterDefeat()) { timingReset = true; }
                        else { std::fprintf(stderr, "Defeat return failed; staying on the defeat board\n"); }
                    }
                    continue;
                }
                if (saveAccUi.open) {
                    handleSaveAccountPadCode(int(button));
                    clock.reset(); input.clear(); timingReset = true;
                    continue;
                }
                if (keyMapUi.open) {
                    handleKeyMapPadCode(int(button), controller, saveBase, keymap, keyMapUi, entryOverlay, settings.language);
                    clock.reset(); input.clear(); timingReset = true;
                    continue;
                }
                if (settingsUi.open) {
                    handleSettingsPadCode(int(button), timingReset);
                    clock.reset(); input.clear(); timingReset = true;
                    continue;
                }
                handlePlayPadCode(int(button), timingReset);
            }
        }
        if (controller) {
            const bool zl = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 16000;
            const bool zr = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 16000;
            if (keyMapUi.open) {
                if (zl && !keyMapUi.prevZl) {
                    handleKeyMapPadCode(padcode::kTriggerLeft, controller, saveBase, keymap, keyMapUi, entryOverlay, settings.language);
                    clock.reset(); input.clear(); timingReset = true;
                }
                if (zr && !keyMapUi.prevZr) {
                    handleKeyMapPadCode(padcode::kTriggerRight, controller, saveBase, keymap, keyMapUi, entryOverlay, settings.language);
                    clock.reset(); input.clear(); timingReset = true;
                }
                keyMapUi.prevZl = zl;
                keyMapUi.prevZr = zr;
            } else if (!gameOver.active && !settingsUi.open && !saveAccUi.open) {
                if (zl && !input.prevZl) { gamepadMode = true; handlePlayPadCode(padcode::kTriggerLeft, timingReset); }
                if (zr && !input.prevZr) { gamepadMode = true; handlePlayPadCode(padcode::kTriggerRight, timingReset); }
            }
            input.prevZl = zl;
            input.prevZr = zr;

            int stepX = 0, stepY = 0;
            const bool menuStickActive = saveAccUi.open || keyMapUi.open || settingsUi.open ||
                appScene != AppScene::Play || pause.paused() || bag.open || village.view() != VillageView::World;
            if (menuStickActive && !gameOver.active) {
                stickNav.poll(controller, stepX, stepY);
                if (stepX != 0 || stepY != 0) {
                    gamepadMode = true;
                    const int xBtn = stepX < 0 ? SDL_CONTROLLER_BUTTON_DPAD_LEFT : SDL_CONTROLLER_BUTTON_DPAD_RIGHT;
                    const int yBtn = stepY < 0 ? SDL_CONTROLLER_BUTTON_DPAD_UP : SDL_CONTROLLER_BUTTON_DPAD_DOWN;
                    if (saveAccUi.open) {
                        if (stepY != 0) { handleSaveAccountPadCode(yBtn); }
                        if (stepX != 0) { handleSaveAccountPadCode(xBtn); }
                    } else if (keyMapUi.open) {
                        if (stepY != 0) { handleKeyMapPadCode(yBtn, controller, saveBase, keymap, keyMapUi, entryOverlay, settings.language); }
                        if (stepX != 0) { handleKeyMapPadCode(xBtn, controller, saveBase, keymap, keyMapUi, entryOverlay, settings.language); }
                    } else if (settingsUi.open) {
                        if (stepY != 0) { handleSettingsPadCode(yBtn, timingReset); }
                        if (stepX != 0) { handleSettingsPadCode(xBtn, timingReset); }
                    } else {
                        if (stepY != 0) { handlePlayPadCode(yBtn, timingReset); }
                        if (stepX != 0) { handlePlayPadCode(xBtn, timingReset); }
                    }
                    clock.reset(); input.clear(); timingReset = true;
                }
            } else {
                stickNav.reset();
            }
        }
        const Uint64 updateStart = SDL_GetPerformanceCounter();
        if (!pause.paused() && !keyMapUi.open && !settingsUi.open && !saveAccUi.open && !bag.open && running && !(appScene == AppScene::Entry) && !(appScene == AppScene::RoleSelect)) {
            clock.addElapsed((smokeFrames || smokeTicks) ? 1.0 / kLogicHz : timingReset ? 0.0 : elapsed);
            while (clock.consumeTick()) {
                InputFrame frame = input.consume(controller, keymap);
                if (smokeFrames || smokeTicks) {
                    const auto tick = battle.ticks();
                    frame = {tick % 160 > 100, tick % 160 < 80, tick % 60 == 0, tick % 12 == 0};
                    if (smokeSkill) { frame = {}; } // isolate the skill under test
                    if (battle.sourceScene() && battle.sourceScene()->campaign()) { frame = {false, true}; }
                    if ((smokePetBattle || specialPetSmoke) && battle.sourceScene() && battle.sourceScene()->campaign()) {
                        frame = {};
                        const auto* scene = battle.sourceScene();
                        const auto& body = battle.player();
                        const int px = body.box.x + body.box.w / 2;
                        const SourceEnemy* target = nullptr;
                        int closest = 100000;
                        for (const auto& enemy : scene->enemies()) {
                            if (enemy.actor.body.hp <= 0) { continue; }
                            const int distance = std::abs(enemy.actor.body.box.x + enemy.actor.body.box.w / 2 - px);
                            if (distance < closest) { closest = distance; target = &enemy; }
                        }
                        if (!target) { frame.right = true; }
                        else {
                            const int dx = target->actor.body.box.x + target->actor.body.box.w / 2 - px;
                            if (std::abs(dx) > 48 || (dx < 0 && body.facing > 0) || (dx > 0 && body.facing < 0)) {
                                frame.left = dx < 0; frame.right = dx > 0;
                            } else { frame.attackPressed = tick % 12 == 0; }
                        }
                    }
                    if (smokeFlow && battle.sourceScene() && battle.sourceScene()->level().id() == 0) {
                        frame = {};
                        const auto& body = battle.player();
                        const int x = body.box.x + body.box.w / 2, y = body.box.y + body.box.h;
                        const int target = flowStage == kFlowRole ? 370 : flowStage == kFlowToEquipment ? 720 : 1202;
                        if (flowStage == kFlowRole || flowStage == kFlowToEquipment || flowStage == kFlowToMap) {
                            if (x < target) { frame.right = true; }
                            else if (y >= 600 && y <= 640) { frame.up = true; }
                        }
                    }
                    if (smokeFlow && flowStage == kFlowCampaign && battle.sourceScene() && battle.sourceScene()->campaign()) {
                        frame = {};
                        const auto* scene = battle.sourceScene();
                        const auto& player = battle.player();
                        const int px = player.box.x + player.box.w / 2;
                        const SourceEnemy* target = nullptr;
                        int closest = 100000;
                        for (const auto& enemy : scene->enemies()) {
                            if (enemy.actor.body.hp <= 0) { continue; }
                            const int distance = std::abs(enemy.actor.body.box.x + enemy.actor.body.box.w / 2 - px);
                            if (distance < closest) { closest = distance; target = &enemy; }
                        }
                        if (scene->atExit()) { frame.up = true; }
                        else if (!target) { frame.right = true; }
                        else {
                            const int dx = target->actor.body.box.x + target->actor.body.box.w / 2 - px;
                            if (std::abs(dx) > 48 || (dx < 0 && player.facing > 0) || (dx > 0 && player.facing < 0)) {
                                frame.left = dx < 0; frame.right = dx > 0;
                            } else { frame.attackPressed = scene->ticks() % 12 == 0; }
                        }
                    }
                    if (smokeSkill && battle.ticks() == 30) {
                        frame = {};
                        frame.fast1 = smokeSkill == 1; frame.fast2 = smokeSkill == 2;
                        frame.fast3 = smokeSkill == 3; frame.fast4 = smokeSkill == 4;
                    }
                }
                if (replay) {
                    unsigned bits = 0;
                    const int read = std::fscanf(replay, "%u", &bits);
                    if (read == EOF) { running = false; break; }
                    if (read != 1 || bits > (replayV2 ? 63u : replayV3 ? 255u : 8191u)) { std::fprintf(stderr, "Invalid replay input at tick %u\n", battle.ticks()); result = 2; running = false; break; }
                    frame = {bool(bits & 1), bool(bits & 2), bool(bits & 4), bool(bits & 8), bool(bits & 16), bool(bits & 32), bool(bits & 64), bool(bits & 128)};
                    frame.skillHeld = bits & 256;
                    frame.fast1 = bits & 512; frame.fast2 = bits & 1024;
                    frame.fast3 = bits & 2048; frame.fast4 = bits & 4096;
                }
                if (record && std::fprintf(record, "%u\n", unsigned(frame.left) | unsigned(frame.right) << 1 |
                    unsigned(frame.jumpPressed) << 2 | unsigned(frame.attackPressed) << 3 |
                    unsigned(frame.jumpHeld) << 4 | unsigned(frame.attackHeld) << 5 |
                    unsigned(frame.up) << 6 | unsigned(frame.down) << 7 |
                    unsigned(frame.skillHeld) << 8 | unsigned(frame.fast1) << 9 |
                    unsigned(frame.fast2) << 10 | unsigned(frame.fast3) << 11 |
                    unsigned(frame.fast4) << 12) < 0) {
                    std::perror("record write"); result = 2; running = false; break;
                }
                previous = battle.player();
                if (battle.sourceScene()) { previousCamera = battle.sourceScene()->cameraX(); }
                const bool inVillage = battle.sourceScene() && battle.sourceScene()->level().id() == 0;
                const int hpBefore = battle.player().hp;
                const bool ticked = !inVillage || village.view() == VillageView::World;
                if (smokeBoss && !bossSpawned && battle.sourceScene() && battle.ticks() >= 30) {
                    bossSpawned = true;
                    if (!battle.sourceScene()->spawnBoss()) { std::fprintf(stderr, "Boss smoke needs a campaign scene\n"); }
                }
                if (smokeKillBoss && !bossKilled && battle.sourceScene()) {
                    if (const SourceEnemy* boss = battle.sourceScene()->bossEnemy()) {
                        bossKilled = battle.sourceScene()->damageEnemy(boss->id, 1500);
                    }
                }
                if (spawnSmokeItem && battle.ticks() >= 30) {
                    const auto& hero = battle.sourceScene()->hero().body.box;
                    battle.spawnSourceItem(smokeItemKind, smokeItemId, hero.x + hero.w / 2 + 80, hero.y + hero.h);
                    spawnSmokeItem = false;
                }
                if (specialPetSmoke && !specialPetSpawned && battle.sourceScene() &&
                    battle.sourceScene()->campaign() && battle.sourceScene()->level().id() != 0 &&
                    battle.ticks() >= 30) {
                    specialPetSpawned = battle.sourceScene()->spawnSpecialPet(specialPetSmoke);
                }
                if (smokeDefeat && !defeatApplied && battle.sourceScene() &&
                    battle.sourceScene()->level().id() != 0 && battle.ticks() >= 30) {
                    battle.sourceScene()->damageHero(9999);
                    defeatApplied = true;
                }
                if (ticked) {
                    // dealGame calls tipShow.runThis before dealAllArr, so a
                    // banner created by this tick's checkNewSkill stays on its
                    // first picture until the next tick. gameOver stops
                    // dealGame, freezing any active banner.
                    if ((!battle.sourceScene() || !battle.sourceScene()->defeated()) && petTip.active) {
                        if (petTip.frame >= tipBannerFrames(petTip)) { petTip.active = false; }
                        else { ++petTip.frame; }
                    }
                    if (lanMode == 2 && !lanSession) {
                        // 客机已发起加入但主机尚未 START_GAME:世界冻结,等待开赛,
                        // 避免在错误的场景上推进仿真。
                    } else if (lanSession && lanMode != 0 && battle.sourceScene()) {
                        // 联机:本帧输入交给 LAN 编排层(打戳并广播),随后只由会话
                        // 按双方输入到齐的 tick 推进仿真。两端跑同一条确定性时间线。
                        // 互联网模式(3/4)的 LanHost/LanClient 已经切到 RelayTransport,
                        // 输入输入走与局域网完全相同的一条路径。
                        if ((lanMode == 1 || lanMode == 3) && lanHost) {
                            lanHost->publishInput(frame);
                        } else if ((lanMode == 2 || lanMode == 4) && lanClient) {
                            lanClient->publishInput(frame);
                        }
                        lanSession->advance(4);
                        // 主机的每秒哈希校验/周期快照在 lanPollAndSync 内由 poll 处理;
                        // 这里只把输入推出去。
                    } else if (coopActive && battle.sourceScene()) {
                        // 双人:两位玩家输入同时喂给场景。tickCoop 内部会先走 P1 的
                        // 完整单人路径,因此这里不能再单独调 battle.tick(frame),否则
                        // P1 每个逻辑 tick 会被推进两次。
                        InputFrame frame2 = inputCoop.consumeCoop(controller2, keymap);
                        PlayerInputs pair{{frame, frame2}};
                        battle.tickCoop(pair);
                    } else {
                        battle.tick(frame);
                    }
                    // checkNewSkill banners for --smoke-exp captures: grant
                    // after tick() (which clears events_) and before the event
                    // loop below consumes them.
                    if (smokeExperience > 0 && !smokeExperienceApplied && battle.sourceScene() &&
                        battle.sourceScene()->level().id() != 0 && battle.ticks() >= 30) {
                        battle.applySourceExperience(smokeExperience);
                        smokeExperienceApplied = true;
                    }
                }
                // overBoard is a MovieClip on the stage, so it keeps advancing
                // while dealGame is stopped. One sprite frame per logic tick.
                if (gameOver.active && !gameOver.finished) {
                    if (++gameOver.frame >= kOverBoardFrames - 1) {
                        gameOver.frame = kOverBoardFrames - 1;
                        gameOver.finished = true;
                    }
                }
                if (inVillage) {
                    const auto& player = battle.player();
                    const VillageView viewBefore = village.view();
                    village.interact(player.box.x + player.box.w / 2, player.box.y + player.box.h, frame.up);
                    // fightMain.npcDo case 1 opens GoodsConsolidate. The original
                    // panel is drawn on its own; the port's functional bag /
                    // enhancement overlay is a separate window opened with B
                    // (fightMain keyArr) instead of stacking on the NPC page.
                    if (viewBefore == VillageView::World && village.view() == VillageView::Pet) { petPanel = {}; }
                    if (viewBefore == VillageView::World && village.view() == VillageView::Equipment) {
                        // The GoodsConsolidate panel must appear alone; the bag
                        // only opens afterwards through B / L shoulder.
                        std::printf("npc2_panel equipment=1 bag_open=%d\n", bag.open ? 1 : 0);
                    }
                    if (smokeFlow && flowStage == kFlowRole && village.view() == VillageView::Pet) { flowStage = 2; }
                    if (smokeFlow && flowStage == kFlowToEquipment && village.view() == VillageView::Equipment) { flowStage = 4; }
                    if (smokeFlow && flowStage == kFlowToMap && village.view() == VillageView::Map) { flowStage = 6; }
                }
                if (!inVillage && frame.up && battle.sourceScene() && battle.sourceScene()->campaign() && battle.sourceScene()->atExit()) {
                    if (returnVillage()) { if (smokeFlow && flowStage == kFlowCampaign) { flowStage = 9; } timingReset = true; break; }
                }
                const int hitsNow = battle.hitEvents();
                if (battle.sourceScene() && battle.sourceScene()->level().id() != 0) {
                    if (hitsNow > lastHitEvents) {
                        comboHits += hitsNow - lastHitEvents;
                        comboTimer = 30;
                        comboAlpha = 1.0f;
                    } else if (comboTimer > 0) {
                        --comboTimer;
                    } else {
                        comboHits = 0;
                    }
                    if (battle.player().hp < hpBefore) { comboHits = 0; comboTimer = 0; comboAlpha = 0.0f; }
                    comboAlpha = std::max(0.0f, comboAlpha - 0.03f);
                } else {
                    comboHits = 0; comboTimer = 0; comboAlpha = 0.0f;
                }
                lastHitEvents = hitsNow;
                // Gameplay audio is driven by SourceScene events; the platform no
                // longer infers sounds from action phases or cleared() comparisons.
                if (ticked && battle.sourceScene()) {
                    for (const auto& event : battle.sourceScene()->events()) {
                        switch (event.type) {
                            // allrole.beHit: "behit1" only for hitLight "lh1";
                            // hero attacks pass lh2/lh3 and get "behit2".
                            case SourceEventType::Hit:
                                audio.play(event.light == 1 ? GameAudio::Hit1 : GameAudio::Hit2);
                                break;
                            case SourceEventType::Attack1: audio.play(GameAudio::Attack1); break;
                            case SourceEventType::Attack2: audio.play(GameAudio::Attack2); break;
                            case SourceEventType::Attack3: audio.play(GameAudio::Attack3); break;
                            case SourceEventType::Pickup: audio.play(GameAudio::Get); break;
                            case SourceEventType::Clear: {
                                audio.play(GameAudio::Win);
                                // fightMain.dealLock: after winBoard is created,
                                // checkNewMap(nextMap) reveals new map buttons and
                                // shows tipShow "nmt".
                                const int clearedLevel = battle.sourceScene() ? battle.sourceScene()->level().id() : 0;
                                const bool newMap = revealMaps(unlockedMaps, nextMapsForLevel(clearedLevel));
                                if (newMap) { showTipBanner(petTip, SourceTipKind::NewMap); }
                                std::printf("new_map_tip=%d level=%d maps=%zu\n",
                                            int(newMap), clearedLevel, unlockedMaps.size());
                                persistPlayer();
                                break;
                            }
                            case SourceEventType::Defeat:
                                // gameOver(false): the lose sound and the
                                // overBoard clip replace the stopped fight.
                                audio.play(GameAudio::Lose);
                                gameOver = {}; gameOver.active = true;
                                defeatTriggered = true;
                                input.clear();
                                break;
                            case SourceEventType::NewPet:
                                // mainrole.checkNewPet -> showTip("npt", mySite).
                                showTipBanner(petTip, SourceTipKind::None);
                                break;
                            case SourceEventType::Tip:
                                // mainrole.checkNewSkill -> showTip("stN", mySite).
                                showTipBanner(petTip, SourceTipKind(event.id));
                                break;
                            case SourceEventType::Skill2: audio.play(GameAudio::Skill2); break;
                            case SourceEventType::Skill3: audio.play(GameAudio::Skill3); break;
                            case SourceEventType::Skill4: audio.play(GameAudio::Skill4); break;
                            // mainrole/petrole levelUp, petrole evolve and the
                            // petrole3 heal all use the "lvup" clip.
                            case SourceEventType::LevelUp: audio.play(GameAudio::LevelUp); break;
                            // petrole/specialrole/bigrole special pictures share
                            // the single "otherskill1" clip in sounddealer.
                            case SourceEventType::PetSkill: audio.play(GameAudio::OtherSkill1); break;
                        }
                    }
                }
                // bigMapMc's btnN MovieClips are on the SWF stage, so their
                // play() timelines advance on the logic cadence even while a
                // village panel pauses gameplay and bigMapMc is hidden.
                for (std::size_t i = 0; i < mapButtonState.frame.size(); ++i) {
                    if (mapButtonState.revealed[i] && mapButtonState.frame[i] < 10) { ++mapButtonState.frame[i]; }
                }
                if (village.view() == VillageView::Map) {
                    // bigmapdealer.initBigMap starts each newly listed button.
                    for (std::size_t i = 0; i < mapButtonState.frame.size(); ++i) {
                        if (!mapButtonState.revealed[i] && hasMapId(unlockedMaps, int(i) + 1)) {
                            mapButtonState.revealed[i] = true;
                            mapButtonState.frame[i] = 1;
                            std::printf("map_button_play=%d tick=%u\n", int(i) + 1, battle.ticks());
                        }
                    }
                }
            }
        } else {
            clock.reset();
            previous = battle.player();
            if (battle.sourceScene()) { previousCamera = battle.sourceScene()->cameraX(); }
        }
        const Uint64 submitStart = SDL_GetPerformanceCounter();
        if (!packStartupError.empty()) {
            // 资源包缺失时用中文错误页代替空白/闪退，并给出放置路径。
            SDL_SetRenderDrawColor(renderer, 24, 20, 18, 255);
            SDL_RenderClear(renderer);
            if (uiFont.ready()) {
                uiFont.draw(renderer, packStartupError.c_str(), 80, 120, SDL_Color{235, 210, 150, 255}, 3, 800);
                uiFont.draw(renderer, "按任意键退出", 80, 500, SDL_Color{160, 150, 140, 255}, 2, 0);
            } else {
                std::fprintf(stderr, "%s\n", packStartupError.c_str());
            }
        } else if ((appScene == AppScene::Entry)) {
            if (entryOverlay == EntryOverlay::Help) {
                drawHelpOverlay(renderer, entryAssets, helpBrowser, uiFont, gamepadMode);
            } else if (entryOverlay == EntryOverlay::Maker) {
                drawMakerOverlay(renderer, entryAssets, uiFont, gamepadMode);
            } else if (lanPageActive()) {
                const auto& rooms = lanClient ? lanClient->rooms() : emptyLanRooms;
                drawLanMenuPage(renderer, entryAssets, 1, entryMenu, rooms,
                                (entryMenu.page() == EntryPage::LanRoom || entryMenu.page() == EntryPage::NetMenu ||
                                 entryMenu.page() == EntryPage::NetClient) ? lanSignalStatus.c_str() : lanStatus.c_str(),
                                uiFont, gamepadMode);
            } else {
                const int pageIndex = entryPageIndex();
                const char* footer = gamepadMode
                    ? (pageIndex == 0
                           ? trText(settings.language,
                                    "十字键/摇杆 选择   A 确定   + 打开设置与多账号存档   支持触屏点击",
                                    "D-Pad/Stick: Move   A: Select   +: Settings & Saves   Touch Ready")
                           : pageIndex == 1
                                 ? trText(settings.language, "A 开始新游戏   B 返回   + 设置", "A: New Game   B: Back   +: Settings")
                                 : trText(settings.language, "A 选择   B 返回   + 设置", "A: Select   B: Back   +: Settings"))
                    : (pageIndex == 0 ? trText(settings.language,
                                               "上下选择 Enter确认  F1 设置与多账号存档  ESC 退出",
                                               "UP DOWN ENTER TO CHOOSE   F1 SETTINGS   ESC TO EXIT")
                       : pageIndex == 1 ? trText(settings.language, "Enter 新开游戏  F1 设置  ESC 返回", "ENTER NEW GAME   F1 SETTINGS   ESC BACK")
                                        : trText(settings.language, "Enter 选择  F1 设置  ESC 返回", "ENTER TO CHOOSE   F1 SETTINGS   ESC BACK"));
                drawEntryMenu(renderer, entryAssets, pageIndex, entryButtons(), entryButtonCount(), entryMenu.selection(),
                              entryPressed, footer, entryNoticeFrames, entryNotice, uiFont, gamepadMode);
            }
        } else if ((appScene == AppScene::RoleSelect)) {
            stepRolePreview(previewMotion, (role.female() ? 2 : 0) + (role.mage() ? 1 : 0));
            drawRoleSelection(renderer, roleUi[0], rolePreviews, roleChoice, role, previewMotion, uiFont, roleName, true,
                              entryNotice, entryNoticeFrames, gamepadMode, roleCursor);
        }
        else { draw(renderer, characterFrames, enemySheets, enemySheetsFlipped, background, farBackground, battle, previous, previousCamera, smokeFrames ? 1.0 : clock.alpha(), pause, village, ui, mapButtons.buttons, mapButtonState, unlockedMaps, npcPanels, finish, progress, progressError, hud, uiFont, comboHits, comboAlpha, roleChoice, headIcon, skillEffects, lightAssets, wordAssets, itemAssets, petBattle, petTip, bossAssets, bossBoard, gamepadMode, currentMapSelectedId()); }
        if (appScene == AppScene::Play && village.view() == VillageView::Pet && battle.sourceScene() &&
            battle.sourceScene()->level().id() == 0) {
            drawPetPanel(renderer, npcPanels[0], petAssets, petPanel, battle.sourceScene(), uiFont);
        }
        if (bag.noticeTicks > 0) { --bag.noticeTicks; }
        if (bag.open && !(appScene == AppScene::Entry) && !(appScene == AppScene::RoleSelect) && battle.sourceScene()) {
            drawBag(renderer, bagAssets, bag, *battle.sourceScene(), uiFont, gamepadMode);
        }
        if (settingsUi.open) {
            drawSettingsOverlay(renderer, settingsUi, settings, saveRepo, appScene,
                                gamepadMode, audio.muted(), uiFont);
        }
        if (saveAccUi.open) {
            drawSaveAccountOverlay(renderer, saveAccUi, saveRepo, settings.language,
                                   sessionStarted && battle.sourceScene() != nullptr, uiFont);
        }
        if (keyMapUi.open) { drawKeyMapOverlay(renderer, keymap, keyMapUi, uiFont, settings.language); }
        drawGameOver(renderer, overBoard, gameOver, uiFont);
        if (captureWinPath && !capturedWin && battle.sourceScene() && battle.sourceScene()->campaign() && battle.sourceScene()->winFrames() == 30) {
            capturedWin = capture(renderer, captureWinPath);
            if (!capturedWin) { std::fprintf(stderr, "Win capture failed: %s\n", SDL_GetError()); result = 1; }
        }
        if (capturePath && frameCount + 1 == smokeFrames && !capture(renderer, capturePath)) {
            std::fprintf(stderr, "Capture failed: %s\n", SDL_GetError()); result = 1;
        }
        const Uint64 presentStart = SDL_GetPerformanceCounter();
        SDL_RenderPresent(renderer);
        const Uint64 presentEnd = SDL_GetPerformanceCounter();
        samples.push_back({1000.0 * double(submitStart-updateStart)/frequency,
                           1000.0 * double(presentStart-submitStart)/frequency,
                           1000.0 * double(presentEnd-presentStart)/frequency});
        ++frameCount;
        if (entryNoticeFrames > 0) { --entryNoticeFrames; }
        if (samples.size() == 240) { report(samples); samples.clear(); }
        if (smokeFrames && frameCount >= smokeFrames) { running = false; }
        // --smoke-ticks:两端跑够同样多的仿真 tick 再收尾,便于逐 tick 对比哈希。
        if (smokeTicks && lanSession && int(lanSession->nextTick()) >= smokeTicks) { running = false; }
        // 自动驾驶兜底:联机无头自测若停留在"等对端加入/解析房间码"阶段
        // (会话未建立),不再无限挂起,给 CI/脚本 40 秒后按当前状态收尾。
        static std::uint32_t stallFrames = 0;
        if (smokeTicks && (lanMode != 0) && !lanSession) {
            ++stallFrames;
            if (frameCount >= 3600 && stallFrames >= 2400) { running = false; }  // 协商阶段最多 40 秒
        } else {
            stallFrames = 0;
        }
        // 会话已建立但仿真长时间不推进(帧同步僵局):同样兜底退出,否则无头自测
        // 会永久挂起,脚本/CI 无从判断失败。10 秒没有任何新 tick 即视为死锁。
        static std::uint32_t stalledTick = 0;
        static std::uint32_t stalledFrames = 0;
        if (smokeTicks && lanSession) {
            const std::uint32_t tick = lanSession->nextTick();
            if (tick == stalledTick) {
                ++stalledFrames;
                if (stalledFrames >= 2400) {
                    std::fprintf(stderr, "lan_deadlock tick=%u after %u frames\n", unsigned(tick),
                                 unsigned(stalledFrames));
                    running = false;
                }
            } else {
                stalledTick = tick;
                stalledFrames = 0;
            }
        } else {
            stalledFrames = 0;
        }
        if (!smokeFrames) { SDL_Delay(1); }
    }
    report(samples);
    std::printf("ticks=%u hash=%016llx frames=%d\n", battle.ticks(),
                static_cast<unsigned long long>(battle.stateHash()), frameCount);
    // 联机会话统计:确认全程没有需要纠偏/重同步的分歧。
    if (lanSession) {
        const SessionStats stats = lanSession->stats();
        std::printf("lan_session tick=%u sim=%u compared=%u resynced=%u failed=%u\n",
                    lanSession->nextTick(), stats.ticksSimulated, stats.hashesCompared,
                    stats.hashMismatchesResynced, stats.resyncsFailed);
    }
    std::printf("map_array_count=%zu map_level2=%d\n", unlockedMaps.size(), int(hasMapId(unlockedMaps, 2)));
    // 联调诊断(HR_NETDIAG=1):把编排层/中继层的收发计数打到 stderr,用于区分
    // "包根本没到"与"包到了但会话没推进"两类僵局。默认关闭。
    if (const char* diag = std::getenv("HR_NETDIAG")) {
        if (*diag && *diag != '0') {
            std::fprintf(stderr, "net_diag mode=%d host=%d client=%d relay=%d phase=%d paused=%d manual=%d focused=%d fg=%d\n",
                         lanMode, lanHost ? 1 : 0, lanClient ? 1 : 0, lanRelay ? 1 : 0, lanSignalPhase,
                         int(pause.paused()), int(pause.manual), int(pause.focused), int(pause.foreground));
            if (lanHost) {
                std::fprintf(stderr, "net_diag_host joined=%d started=%d peerArrived=%d pub=%u sent=%u\n",
                             int(lanHost->clientJoined()), int(lanHost->started()),
                             int(lanHost->peerBundleArrived()), lanHost->publishCount(),
                             lanHost->bundlesSent());
            }
            if (lanClient) {
                std::fprintf(stderr, "net_diag_client started=%d ack=%d bundles=%u snaps=%u\n",
                             int(lanClient->started()), int(lanClient->ackReceived()),
                             lanClient->bundlesReceived(), lanClient->snapshotsAdopted());
            }
            if (lanRelay) {
                std::fprintf(stderr, "net_diag_relay direct=%d ready=%d probes=%d "
                                     "sent[r=%u d=%u] recv[r=%u d=%u] own=%u\n",
                             int(lanRelay->direct()), int(lanRelay->ready()), lanRelay->probesSent(),
                             lanRelay->relayedSent(), lanRelay->directSent(),
                             lanRelay->relayedReceived(), lanRelay->directReceived(),
                             lanRelay->filteredOwn());
            }
        }
    }
    if (battle.sourceScene()) {
        std::printf("scene_items=%zu\n", battle.sourceScene()->items().size());
        if (!battle.sourceScene()->items().empty()) {
            const SourceItem& item = battle.sourceScene()->items().front();
            std::printf("first_item kind=%d id=%d x=%d y=%d site=%d\n", int(item.kind), item.id, item.x, item.y, int(item.site));
        }
    }
    if (smokeEntry || smokeFlow || smokeNetMenu) {
        std::printf("entry_visible=%d entry_page=%s entry_selection=%d role_visible=%d scene=%d\n",
                    int((appScene == AppScene::Entry)), entryMenu.pageName(), entryMenu.selection(), int((appScene == AppScene::RoleSelect)),
                    battle.sourceScene() ? battle.sourceScene()->level().id() : -1);
    }
    if (smokeContinue) {
        SourceScene* scene = battle.sourceScene();
        std::printf("continue_page=%s continue_selection=%d continue_has_save=%d continue_play=%d continue_scene=%d "
                    "continue_mage=%d continue_level=%d continue_hp=%d\n",
                    entryMenu.pageName(), entryMenu.selection(), int(entryMenu.hasSave()), int(appScene == AppScene::Play),
                    scene ? scene->level().id() : -1, scene ? int(scene->mage()) : -1,
                    scene ? scene->growth().level() : -1, scene ? scene->hero().body.hp : -1);
    }
    if (smokeFlow) {
        SourceScene* scene = battle.sourceScene();
        const SourceEnemy* boss = scene ? scene->bossEnemy() : nullptr;
        std::printf("flow_stage=%d scene=%d hero_hp=%d boss_hp=%d\n", flowStage,
                    scene ? int(scene->level().id()) : -1, scene ? scene->hero().body.hp : 0,
                    boss ? boss->actor.body.hp : -1);
    }
    if (smokeHelp || smokeMaker) {
        std::printf("overlay=%s help_page=%d overlays_ready=%d\n",
                    entryOverlay == EntryOverlay::Help ? "help" : entryOverlay == EntryOverlay::Maker ? "maker" : "none",
                    helpBrowser.page(), int(entryAssets.overlaysReady));
    }
    if (soundPath && smokeFrames) { std::printf("audio_ready=%d audio_loaded=%d audio_buffers=%u audio_nonzero=%u audio_limited=%u\n", int(audio.ready()), audio.loadedCount(), audio.renderedBuffers(), audio.audibleBuffers(), audio.limitedSamples()); }
    if (saveBase && (smokeEntry || smokeFlow)) {
        std::printf("progress_cleared=%d progress_level2=%d progress_error=%d generation=%u player_generation=%u session=%d\n",
                    int(progress.level1Cleared), int(progress.level2Cleared), int(progressError), progress.generation,
                    playerSave.generation, int(sessionStarted));
    }
    if (smokePet) {
        SourceScene* scene = battle.sourceScene();
        std::printf("pet_panel=%d pets=%zu active=%d pet_assets=%d scene_level=%d", int(village.view() == VillageView::Pet),
                    scene ? scene->pets().size() : 0, scene ? scene->activePet() : -1, int(petAssets.ready),
                    scene ? int(scene->level().id()) : -1);
        std::putchar(10);
    }
    if (battle.sourceScene() && battle.sourceScene()->hasBattlePet()) {
        const SourcePet& summoned = battle.sourceScene()->battlePet();
        const bool visual = summoned.formIndex >= 0 && summoned.formIndex < 9 &&
            petBattle.formLoaded[size_t(summoned.formIndex)] &&
            !petBattle.forms[size_t(summoned.formIndex)].empty();
        std::printf("battle_pet=1 hp=%d/%d mp=%d/%d level=%d exp=%d visual=%d projectiles=%zu\n",
                    summoned.hp, summoned.maxHp, summoned.mp, summoned.maxMp,
                    summoned.record.level, summoned.record.exp, int(visual),
                    battle.sourceScene()->projectiles().size());
    }
    if (smokeBoss) {
        SourceScene* scene = battle.sourceScene();
        const SourceEnemy* boss = scene ? scene->bossEnemy() : nullptr;
        const int bossKind = boss ? boss->kind : 0;
        const BossAssets& bossArt = bossAssets[std::size_t(
            bossKind >= kBigRoleBase && bossKind < kSpecialRoleBase ? bossKind - kBigRoleBase : 0)];
        std::printf("boss=%d hp=%d/%d hero_hp=%d visual=%d bar=%d projectiles=%zu\n",
                    int(boss != nullptr), boss ? boss->actor.body.hp : 0, boss ? boss->maxHp : 0,
                    scene ? scene->hero().body.hp : 0,
                    int(bossArt.ready),
                    int(boss && boss->actor.body.hp > 0 && bossBoard.ready),
                    scene ? scene->projectiles().size() : 0);
    }
    if (specialPetSmoke) {
        SourceScene* scene = battle.sourceScene();
        int roles = 0, roleHp = 0;
        if (scene) {
            for (const auto& enemy : scene->enemies()) {
                if (enemy.special == specialPetSmoke) { ++roles; roleHp += std::max(0, enemy.actor.body.hp); }
            }
        }
        bool owned = false;
        if (scene) { for (const Pet& pet : scene->pets()) { if (petFamily(pet.id) == specialPetSmoke) { owned = true; } } }
        std::printf("special_pet=%d special_roles=%d special_hp=%d hero_hp=%d special_owned=%d battle_pet=%d tip_frame=%d\n",
                    specialPetSmoke, roles, roleHp, scene ? scene->hero().body.hp : 0, int(owned),
                    int(scene && scene->hasBattlePet()), petTip.frame);
    }
    if (smokeExperience > 0) {
        std::printf("level_up tip_kind=%d tip_frame=%d tip_active=%d\n",
                    int(petTip.kind), petTip.frame, int(petTip.active));
    }
    if (experiencePreview > 0 && battle.sourceScene()) {
        const int previewLevel = battle.sourceScene()->growth().level();
        std::printf("hud_skill_tier=%d level=%d\n", skillBoardTier(previewLevel), previewLevel);
    }
    if (smokeDefeat) {
        std::printf("defeat=%d scene_level=%d defeated=%d\n", int(defeatTriggered),
                    battle.sourceScene() ? int(battle.sourceScene()->level().id()) : -1,
                    int(battle.sourceScene() && battle.sourceScene()->defeated()));
    }
    if (captureWinPath && !capturedWin) { std::fprintf(stderr, "Win capture frame not reached\n"); result = 1; }
    if (record && std::fclose(record) != 0) { std::perror("record close"); result = 2; }
    if (replay) { std::fclose(replay); }
    if (inputLog) { std::fclose(inputLog); }
    if (controller) { SDL_GameControllerClose(controller); }
    audio.close();
    destroyCharacterFrames(characterFrames);
    for (auto* texture : enemySheets) { if (texture) { SDL_DestroyTexture(texture); } }
    for (auto* texture : enemySheetsFlipped) { if (texture) { SDL_DestroyTexture(texture); } }
    if (background) { SDL_DestroyTexture(background); }
    if (farBackground) { SDL_DestroyTexture(farBackground); }
    destroyEntryAssets(entryAssets);
    // A defeat run is discarded, exactly like Main.deleteGame(false) restoring
    // saveDate into tempDate; do not write it back on window close. Sitting on
    // the entry menu without starting a game must not overwrite a save either.
    if (!gameOver.active && (sessionStarted || !entryUiPath)) { persistPlayer(); }
    destroyHudAssets(hud);
    for (auto* texture : roleUi) { if (texture) { SDL_DestroyTexture(texture); } }
    for (auto* texture : rolePreviews) { if (texture) { SDL_DestroyTexture(texture); } }
    destroyRoleChoiceAssets(roleChoice);
    destroySkillEffectAssets(skillEffects);
    destroyLightAssets(lightAssets);
    destroyWordAssets(wordAssets);
    destroyBagAssets(bagAssets);
    destroyItemAssets(itemAssets);
    destroyOverBoardAssets(overBoard);
    for (auto* texture : ui) { if (texture) { SDL_DestroyTexture(texture); } }
    for (auto* texture : mapButtons.buttons) { if (texture) { SDL_DestroyTexture(texture); } }
    destroyPetAssets(petAssets);
    destroyPetBattleAssets(petBattle);
    destroyBossAssets(bossAssets, bossBoard);
    for (auto* texture : npcPanels) { if (texture) { SDL_DestroyTexture(texture); } }
    for (auto* texture : finish) { if (texture) { SDL_DestroyTexture(texture); } }
    uiFont.clear();
    ResourceStore::instance().closePack();
    SDL_DestroyRenderer(renderer); SDL_DestroyWindow(window); SDL_Quit(); host::shutdown();
    return result;
}
