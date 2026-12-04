#pragma once

#include <SDL.h>
#include <memory>
#include <string>

namespace heroroad {
// Small TrueType text renderer used for the original Chinese UI strings.
// Glyphs are rasterized on demand and cached per pixel size.
class Font {
public:
    Font();
    ~Font();
    Font(const Font&) = delete;
    Font& operator=(const Font&) = delete;

    bool load(const char* path);
    void clear();
    bool ready() const;
    int lineHeight(int pixelHeight) const;
    int textWidth(const char* utf8, int pixelHeight) const;
    // Draws UTF-8 at the top-left of the line box. If maxWidth > 0, breaks
    // lines at that pixel width (CJK characters may break anywhere).
    // Returns the height occupied by the rendered lines.
    int draw(SDL_Renderer* renderer, const char* utf8, int x, int y,
             SDL_Color color, int pixelHeight, int maxWidth = 0) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Appends/removes one UTF-8 code point. These helpers keep the name field
// independent from SDL's text input event boundaries.
void appendUtf8(std::string& value, unsigned int codepoint);
void removeLastCodepoint(std::string& value);
int utf8NameUnits(const std::string& value);

} // namespace heroroad
