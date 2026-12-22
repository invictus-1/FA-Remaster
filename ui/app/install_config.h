// install_config.h - install.cfg, the file beside an installed copy's program that says which game files are played and
// where they are. One reader for the program (app/main.cpp) and the installer (installer/install.cpp): what one of them
// takes for the player's choice, the other does too. Only the C++ library is used here.
//
// Lines `name = value`; # begins a comment; a value may stand in quotes; names, and the words of `files`, count without
// case; the last line of a name counts. A mark some editors put at a file's start (a byte-order mark) is passed over.
#pragma once
#include <string>
#include <string_view>

namespace moho::ui {

struct InstallConfig {
  std::string faf;    // FAF's folder ("": the default)
  std::string game;   // Forged Alliance's folder, for a game without FAF ("": look for it)
  std::string files;  // "faf" / "plain": the player's choice; "": no such line, or another word

  // The files to play: "faf", "plain", or "" where nothing was ever chosen (FAF's where they are there, else without).
  // An install of before the choice names FAF's folder and has no `files` line: its player has FAF, and is told what is
  // missing when it cannot be found, rather than given another game without a word.
  std::string Choice() const { return !files.empty() ? files : !faf.empty() ? "faf" : ""; }
};

inline InstallConfig ReadInstallConfig(std::string_view text) {
  auto trim = [](std::string_view v) {
    const size_t a = v.find_first_not_of(" \t\r\""), b = v.find_last_not_of(" \t\r\"");
    return a == std::string_view::npos ? std::string_view() : v.substr(a, b - a + 1);
  };
  auto lower = [](std::string_view v) {
    std::string s(v);
    for (char& c : s)
      if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
  };
  InstallConfig c;
  if (text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);
  while (!text.empty()) {
    const size_t end = text.find('\n');
    const std::string_view line = trim(text.substr(0, end));
    text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    const size_t eq = line.find('=');
    if (eq == std::string_view::npos || line[0] == '#') continue;
    const std::string name = lower(trim(line.substr(0, eq)));
    const std::string_view value = trim(line.substr(eq + 1));
    if (value.empty()) continue;
    if (name == "faf") c.faf = value;
    if (name == "game") c.game = value;
    if (name == "files") c.files = lower(value) == "faf" || lower(value) == "plain" ? lower(value) : "";
  }
  return c;
}

}  // namespace moho::ui
