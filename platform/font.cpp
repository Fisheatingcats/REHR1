#include "platform/font.hpp"

#define STB_TRUETYPE_IMPLEMENTATION
#include "third_party/stb_truetype.h"
#include "platform/resource_pack.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <unordered_map>
#include <vector>

namespace heroroad {
namespace {

unsigned int nextCodepoint(const char*& cursor) {
    const unsigned char first = static_cast<unsigned char>(*cursor);
    if (first == 0) { return 0; }
    ++cursor;
    if (first < 0x80) { return first; }
    const int extra = first >= 0xF0 ? 3 : first >= 0xE0 ? 2 : first >= 0xC0 ? 1 : 0;
    unsigned int value = extra == 3 ? first & 0x07 : extra == 2 ? first & 0x0F : extra == 1 ? first & 0x1F : 0xFFFD;
    for (int i = 0; i < extra; ++i) {
        const unsigned char byte = static_cast<unsigned char>(*cursor);
        if (byte == 0) { return 0xFFFD; }
        ++cursor;
        if ((byte & 0xC0) != 0x80) { return 0xFFFD; }
        value = (value << 6) | (byte & 0x3F);
    }
    return value;
}

} // namespace

struct Font::Impl {
    struct Metrics {
        float scale = 0.0f;
        int ascent = 0, lineHeight = 0;
    };
    struct Glyph {
        SDL_Texture* texture = nullptr;
        int width = 0, height = 0, xoffset = 0, yoffset = 0, advance = 0;
    };

    std::vector<unsigned char> data;
    stbtt_fontinfo info{};
    std::unordered_map<std::uint64_t, Glyph> glyphs;
    std::unordered_map<int, Metrics> metrics;
    bool loaded = false;

    ~Impl() {
        for (auto& entry : glyphs) {
            if (entry.second.texture) { SDL_DestroyTexture(entry.second.texture); }
        }
    }

    const Metrics& sizeMetrics(int pixelHeight) {
        const auto found = metrics.find(pixelHeight);
        if (found != metrics.end()) { return found->second; }
        Metrics value;
        value.scale = stbtt_ScaleForPixelHeight(&info, float(pixelHeight));
        int ascent = 0, descent = 0, lineGap = 0;
        stbtt_GetFontVMetrics(&info, &ascent, &descent, &lineGap);
        value.ascent = int(std::lround(ascent * value.scale));
        value.lineHeight = std::max(1, int(std::lround((ascent - descent + lineGap) * value.scale)));
        return metrics.emplace(pixelHeight, value).first->second;
    }

    int advance(int pixelHeight, unsigned int codepoint) {
        int advance = 0, bearing = 0;
        stbtt_GetCodepointHMetrics(&info, int(codepoint), &advance, &bearing);
        return int(std::lround(advance * sizeMetrics(pixelHeight).scale));
    }

    const Glyph& glyph(SDL_Renderer* renderer, int pixelHeight, unsigned int codepoint) {
        const std::uint64_t key = (std::uint64_t(std::uint32_t(pixelHeight)) << 32) | codepoint;
        const auto found = glyphs.find(key);
        if (found != glyphs.end()) { return found->second; }
        const Metrics& size = sizeMetrics(pixelHeight);
        Glyph glyph;
        int advance = 0, bearing = 0;
        stbtt_GetCodepointHMetrics(&info, int(codepoint), &advance, &bearing);
        glyph.advance = int(std::lround(advance * size.scale));
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        stbtt_GetCodepointBitmapBox(&info, int(codepoint), size.scale, size.scale, &x0, &y0, &x1, &y1);
        glyph.width = std::max(0, x1 - x0);
        glyph.height = std::max(0, y1 - y0);
        glyph.xoffset = x0;
        glyph.yoffset = y0;
        if (glyph.width > 0 && glyph.height > 0) {
            std::vector<unsigned char> bitmap(std::size_t(glyph.width) * std::size_t(glyph.height));
            stbtt_MakeCodepointBitmap(&info, bitmap.data(), glyph.width, glyph.height, glyph.width, size.scale, size.scale, int(codepoint));
            SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormat(0, glyph.width, glyph.height, 32, SDL_PIXELFORMAT_ARGB8888);
            if (surface) {
                SDL_LockSurface(surface);
                for (int row = 0; row < glyph.height; ++row) {
                    Uint32* pixels = reinterpret_cast<Uint32*>(static_cast<unsigned char*>(surface->pixels) + row * surface->pitch);
                    for (int column = 0; column < glyph.width; ++column) {
                        const unsigned int alpha = bitmap[std::size_t(row) * std::size_t(glyph.width) + std::size_t(column)];
                        pixels[column] = (alpha << 24) | 0x00FFFFFFu;
                    }
                }
                SDL_UnlockSurface(surface);
                glyph.texture = SDL_CreateTextureFromSurface(renderer, surface);
                SDL_FreeSurface(surface);
                if (glyph.texture) { SDL_SetTextureBlendMode(glyph.texture, SDL_BLENDMODE_BLEND); }
            }
        }
        return glyphs.emplace(key, glyph).first->second;
    }
};

Font::Font() : impl_(new Impl) {}
Font::~Font() = default;

bool Font::load(const char* path) {
    if (!path) { return false; }
    if (!ResourceStore::instance().readAll(path, impl_->data)) { return false; }
    if (impl_->data.empty()) { return false; }
    const int offset = stbtt_GetFontOffsetForIndex(impl_->data.data(), 0);
    if (offset < 0 || !stbtt_InitFont(&impl_->info, impl_->data.data(), offset)) { return false; }
    impl_->loaded = true;
    return true;
}

void Font::clear() {
    if (!impl_) { return; }
    for (auto& entry : impl_->glyphs) {
        if (entry.second.texture) { SDL_DestroyTexture(entry.second.texture); entry.second.texture = nullptr; }
    }
    impl_->glyphs.clear();
}

bool Font::ready() const { return impl_ && impl_->loaded; }
int Font::lineHeight(int pixelHeight) const {
    return impl_ && impl_->loaded && pixelHeight > 0 ? impl_->sizeMetrics(pixelHeight).lineHeight : 0;
}

int Font::textWidth(const char* utf8, int pixelHeight) const {
    if (!impl_ || !impl_->loaded || !utf8 || pixelHeight <= 0) { return 0; }
    int width = 0, longest = 0;
    for (const char* cursor = utf8; *cursor;) {
        const unsigned int codepoint = nextCodepoint(cursor);
        if (codepoint == '\n') { longest = std::max(longest, width); width = 0; continue; }
        width += impl_->advance(pixelHeight, codepoint);
    }
    return std::max(longest, width);
}

int Font::draw(SDL_Renderer* renderer, const char* utf8, int x, int y, SDL_Color color, int pixelHeight, int maxWidth) const {
    if (!renderer || !impl_ || !impl_->loaded || !utf8 || pixelHeight <= 0) { return 0; }
    const int originX = x;
    int penX = x, penY = y, lineStart = x;
    int baseline = penY + impl_->sizeMetrics(pixelHeight).ascent;
    for (const char* cursor = utf8; *cursor;) {
        const unsigned int codepoint = nextCodepoint(cursor);
        if (codepoint == '\r') { continue; }
        if (codepoint == '\n') {
            penX = originX; lineStart = originX; penY += lineHeight(pixelHeight);
            baseline = penY + impl_->sizeMetrics(pixelHeight).ascent;
            continue;
        }
        const int advance = impl_->advance(pixelHeight, codepoint);
        if (maxWidth > 0 && penX > lineStart && penX + advance > originX + maxWidth) {
            penX = originX; lineStart = originX; penY += lineHeight(pixelHeight);
            baseline = penY + impl_->sizeMetrics(pixelHeight).ascent;
        }
        const Impl::Glyph& glyph = impl_->glyph(renderer, pixelHeight, codepoint);
        if (glyph.texture) {
            SDL_SetTextureColorMod(glyph.texture, color.r, color.g, color.b);
            SDL_SetTextureAlphaMod(glyph.texture, color.a);
            const SDL_Rect target{penX + glyph.xoffset, baseline + glyph.yoffset, glyph.width, glyph.height};
            SDL_RenderCopy(renderer, glyph.texture, nullptr, &target);
        }
        penX += advance;
    }
    return penY + lineHeight(pixelHeight) - y;
}

void appendUtf8(std::string& value, unsigned int codepoint) {
    if (codepoint <= 0x7F) { value.push_back(char(codepoint)); }
    else if (codepoint <= 0x7FF) {
        value.push_back(char(0xC0 | (codepoint >> 6)));
        value.push_back(char(0x80 | (codepoint & 0x3F)));
    } else if (codepoint <= 0xFFFF) {
        value.push_back(char(0xE0 | (codepoint >> 12)));
        value.push_back(char(0x80 | ((codepoint >> 6) & 0x3F)));
        value.push_back(char(0x80 | (codepoint & 0x3F)));
    } else if (codepoint <= 0x10FFFF) {
        value.push_back(char(0xF0 | (codepoint >> 18)));
        value.push_back(char(0x80 | ((codepoint >> 12) & 0x3F)));
        value.push_back(char(0x80 | ((codepoint >> 6) & 0x3F)));
        value.push_back(char(0x80 | (codepoint & 0x3F)));
    }
}

void removeLastCodepoint(std::string& value) {
    if (value.empty()) { return; }
    std::size_t index = value.size() - 1;
    while (index > 0 && (static_cast<unsigned char>(value[index]) & 0xC0) == 0x80) { --index; }
    value.erase(index);
}

int utf8NameUnits(const std::string& value) {
    int units = 0;
    for (const char* cursor = value.c_str(); *cursor;) {
        const unsigned int codepoint = nextCodepoint(cursor);
        units += codepoint >= 19968 && codepoint <= 40891 ? 2 : 1;
    }
    return units;
}

} // namespace heroroad
