// Translations of our own texts (GitHub issue 26): one plain text file per language, ui/data/loc/<language>.txt, text only.
//
//   # a note, passed over
//   en: Frame Rate
//   tr: 帧率
//
// `en` is the English text as the program has it, `tr` its translation (empty: not translated yet, the English shows).
// A line break inside a text is written \n, a backslash \\. The English text itself is the key: a text that is changed in the
// program shows in English until its translation is made anew, never with a translation that no longer fits.
// The file comes from players, so nothing in it is run, and each pair is checked before it is used (WhyRefused).
#pragma once
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct lua_State;

namespace moho::ui {

struct Translation {
  std::vector<std::pair<std::string, std::string>> texts;  // (English, translated), in the file's order
  std::vector<std::string> refused;                        // "line 12: why"; at most kTranslationMostRefusedShown
  int refusedCount = 0;
  int untranslated = 0;                                    // pairs whose `tr` is empty
};

constexpr size_t kTranslationMostBytes = 4 * 1024 * 1024;
constexpr size_t kTranslationMostText = 8000;
constexpr int kTranslationMostRefusedShown = 40;

// Why a translation may not stand for the English text; "" when it may. Refused: bytes that are no UTF-8, control
// characters, those that turn the writing direction around and those that show nothing, a <LOC tag, a web address, an @ or a
// name with a dot in it ("discord.gg") that the English has not (wide letters count as plain ones), a %-place or a
// {word name} the English does not have in the same order and any other % (string.format would fail or show something
// else), blanks of any width alone, a text many times the English one's length or with more than two line breaks more.
std::string WhyRefused(std::string_view en, std::string_view tr);

Translation ParseTranslation(std::string_view file);

// moho64ui_Translation(language) -> { [English] = translated }, how many, how many refused; nil without a file.
// moho64ui_TranslationOfText(file's text) -> the same from a text, for the tests (a run with a test script only).
void RegisterTranslationBindings(lua_State* L);

// The text in the language the scripts loaded last, for the program's own sentences outside them; the text itself where
// there is no translation. From any thread (a game's scripts load on a thread of their own).
std::string InLoadedLanguage(const std::string& en);

}  // namespace moho::ui
