// Fonts: the measures a text control gives its scripts (FontAscent, FontDescent,
// FontExternalLeading, TextAdvance) and drawing a string.
//
// The original (FA exe 0x425290, 0x425500, 0x425940, 0x426610) makes a Windows GDI font for a
// family name and a size: CreateFont with height = -size (the em height in pixels), default
// weight and character set, antialiased quality. Ascent, descent and the leadings are GDI's text
// metrics of that font. A character's advance is the width DrawText computes for that one
// character (DT_CALCRECT | DT_NOPREFIX | DT_SINGLELINE); a string's advance is the sum over its
// characters, without kerning. A character's picture is drawn with DrawText too, white on black,
// and read back. The game's own fonts (/fonts/*.ttf) are added to the process at start (0x4305f0).
//
// On Windows we make the same calls, so measures and glyphs are the original's. Elsewhere (and on
// Windows with MOHO64UI_STB_FONTS, to compare) the font files are read and drawn with stb_truetype
// (ui/third_party/stb), with GDI's rules for the measures: the em `size` pixels high, ascent and
// descent from the font's OS/2 table, advances rounded to whole pixels. Checked on Windows against
// GDI: the front end's tests that measure text pass unchanged, and the main menu's text lies on
// the same pixels, only its edges a little lighter. A family the game's files lack comes from the
// system (fontconfig on Linux, the font folders on a Mac). A character the face has not (a Cyrillic
// letter in the game's decorative faces, which have Latin letters only) comes from the game's Arial,
// bold when the face is bold, its picture set on the face's own baseline: the stand-in that GDI's
// font linking gives on Windows. One Arial has not either (Chinese) comes from an installed font of
// the system that has it; in a Chinese game from the one for its script, on Windows too (SetTextLanguage).
#pragma once
#include <cstdint>
#include <string>

namespace moho {
class Vfs;
}

namespace moho::ui {

class DrawTarget;

struct FontMetrics {
  float height = 0;  // GDI's tmHeight: ascent + descent
  float ascent = 0, descent = 0, internalLeading = 0, externalLeading = 0;
};

// Add the game's font files to the process (once). Logs "adding font file ..." per file.
void InitFonts(const Vfs* vfs);

// The game's language ("cn", "tw", "us" ...): in a Chinese game the letters the game's fonts lack come from one font made for
// that script (on Windows Microsoft YaHei or JhengHei, on Linux what fontconfig has for it), so that a word is of one size
// and weight. Windows' own font linking, the original's way and that of every other language, takes each letter from the first
// linked font that has it: SimSun's pixel letters, with single ones of another font between them.
void SetTextLanguage(const std::string& language);

FontMetrics GetFontMetrics(const std::string& family, int size);
// The width of a UTF-8 string in pixels.
float StringAdvance(const std::string& family, int size, const std::string& text);
// Draw a UTF-8 string with its pen starting at x on the given baseline. With maxAdvance >= 0 only
// the characters that fit in that width are drawn.
void DrawString(DrawTarget& target, const std::string& family, int size, const std::string& text, float x, float baseline,
                uint32_t color, float maxAdvance = -1.0f);

}  // namespace moho::ui
