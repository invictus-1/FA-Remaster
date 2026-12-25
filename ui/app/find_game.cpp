// find_game.cpp - see find_game.h.
#include "app/find_game.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <iterator>
#include <map>

#include "core/hostfs.h"
#include "core/zip.h"

namespace moho::ui {
namespace {

constexpr const char* kGameBelowLibrary = "/steamapps/common/Supreme Commander Forged Alliance";

// The game's own packed files (.scd) are there: a game taken off again can leave its folders behind.
bool HasGame(const std::string& folder) {
  if (folder.empty()) return false;
  for (const std::string& name : hostfs::ListDirectory(folder + "/gamedata")) {
    const std::string lower = hostfs::ToLower(name);
    if (lower.size() > 4 && lower.compare(lower.size() - 4, 4, ".scd") == 0) return true;
  }
  return false;
}

// Whether `folder` is `inside` itself or holds it: a path that may never be made to stand for another folder.
bool Holds(const std::string& folder, const std::string& inside) {
  const std::string f = hostfs::ToLower(hostfs::CleanPath(folder)), i = hostfs::ToLower(hostfs::CleanPath(inside));
  if (f.empty() || f == "/") return true;
  return i.compare(0, f.size(), f) == 0 && (i.size() == f.size() || i[f.size()] == '/');
}

// Wine's drive Z: is this PC's whole disk: the path without it ("" when `path` is not on it).
std::string WineWholeDisk(const std::string& path) {
  return path.size() > 3 && (path[0] == 'Z' || path[0] == 'z') && path[1] == ':' ? path.substr(2) : std::string();
}

bool HasPackedFiles(const std::string& folder) {
  for (const std::string& name : hostfs::ListDirectory(folder)) {
    const std::string lower = hostfs::ToLower(name);
    if (lower.size() > 4 && lower.compare(lower.size() - 4, 4, ".nx2") == 0) return true;
  }
  return false;
}

}  // namespace

std::string DefaultFafFolder(const std::string& home) { return home + "/.faforever"; }

std::string WithHome(const std::string& path, const std::string& home) {
  for (const char* lead : {"~", "$HOME", "${HOME}"}) {
    const std::string_view l = lead;
    if (path.compare(0, l.size(), l) == 0 && (path.size() == l.size() || path[l.size()] == '/')) return home + path.substr(l.size());
  }
  return path;
}

bool ReadLuaPath(std::string_view lua, std::string_view name, std::string* out) {
  if (lua.substr(0, 3) == "\xEF\xBB\xBF") lua.remove_prefix(3);  // (a mark some editors put first)
  for (size_t p = 0; p < lua.size();) {
    const size_t e = std::min(lua.find('\n', p), lua.size());
    const std::string_view line = lua.substr(p, e - p);
    p = e + 1;
    auto skip = [&line](size_t i) { return std::min(line.find_first_not_of(" \t\r", i), line.size()); };
    size_t i = skip(0);
    if (line.substr(i, 2) == "--") continue;
    if (line.substr(i, 6) == "local ") i = skip(i + 6);
    if (line.substr(i, name.size()) != name) continue;
    i = skip(i + name.size());
    if (line.substr(i, 1) != "=") continue;
    i = skip(i + 1);
    if (i >= line.size()) continue;
    std::string value;
    const char quote = line[i];
    if (quote == '"' || quote == '\'') {
      size_t k = i + 1;
      for (; k < line.size() && line[k] != quote; ++k) {
        if (line[k] == '\\' && k + 1 < line.size()) ++k;  // (\\ and \" : a path holds no other)
        value += line[k];
      }
      if (k >= line.size()) continue;  // (never closed)
    } else if (line.substr(i, 2) == "[[") {
      const size_t end = line.find("]]", i + 2);
      if (end == std::string_view::npos) continue;
      value = std::string(line.substr(i + 2, end - i - 2));
    } else {
      continue;
    }
    if (value.empty()) continue;
    *out = value;
    return true;
  }
  return false;
}

std::vector<std::string> LibrariesIn(std::string_view vdf) {
  // The file is quoted words and braces: `"path" "/mnt/games/SteamLibrary"`; until 2021 `"1" "/mnt/games/SteamLibrary"`.
  std::vector<std::string> libraries;
  std::string key;
  bool haveKey = false;
  for (size_t i = 0; i < vdf.size(); ++i) {
    if (vdf[i] == '{' || vdf[i] == '}') haveKey = false;
    if (vdf[i] != '"') continue;
    std::string word;
    for (++i; i < vdf.size() && vdf[i] != '"'; ++i) {
      if (vdf[i] == '\\' && i + 1 < vdf.size()) ++i;
      word += vdf[i];
    }
    if (!haveKey) {
      key = word;
      haveKey = true;
      continue;
    }
    haveKey = false;
    const bool number = !key.empty() && std::all_of(key.begin(), key.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
    const bool folder = !word.empty() && (word[0] == '/' || (word.size() > 2 && word[1] == ':'));  // (or a Windows drive's)
    if ((hostfs::ToLower(key) == "path" || number) && folder) libraries.push_back(word);
  }
  return libraries;
}

std::vector<std::string> SteamLibraries(const std::string& home, const std::string& dataHome) {
  namespace fs = std::filesystem;
  std::vector<std::string> libraries, seen;
  auto add = [&](const std::string& folder) {
    if (!hostfs::IsDirectory(folder + "/steamapps")) return;
    // (~/.steam/steam is a link to the same folder: each counts once)
    std::error_code error;
    const std::string there = hostfs::Resolve(folder);
    const auto real = fs::canonical(fs::path(std::u8string(there.begin(), there.end())), error).u8string();
    const std::string one = error ? there : std::string(real.begin(), real.end());
    if (std::find(seen.begin(), seen.end(), one) != seen.end()) return;
    seen.push_back(one);
    libraries.push_back(folder);
  };
  std::vector<std::string> steams;
  if (!dataHome.empty()) steams.push_back(dataHome + "/Steam");
  for (const char* below : {"/.local/share/Steam", "/.steam/steam", "/.steam/root", "/.var/app/com.valvesoftware.Steam/.local/share/Steam",
                            "/snap/steam/common/.local/share/Steam", "/Library/Application Support/Steam"})
    steams.push_back(home + below);
  for (const std::string& steam : steams) {
    add(steam);
    for (const char* list : {"/steamapps/libraryfolders.vdf", "/config/libraryfolders.vdf"})
      if (const auto text = hostfs::ReadFile(steam + list))
        for (const std::string& library : LibrariesIn(*text)) add(library);
  }
  return libraries;
}

std::vector<std::string> WindowsSteamLibraries(const std::vector<std::string>& steams) {
  std::vector<std::string> libraries, seen;
  auto add = [&](const std::string& folder) {
    const std::string clean = hostfs::CleanPath(folder), key = hostfs::ToLower(clean);
    if (clean.empty() || std::find(seen.begin(), seen.end(), key) != seen.end()) return;
    seen.push_back(key);
    if (hostfs::IsDirectory(clean + "/steamapps")) libraries.push_back(clean);
  };
  // (the first one with the game ends the search: a library further down may be on a drive that sleeps, is unplugged or is
  // failing, and even asking whether it is there can hold the start up)
  auto found = [&] { return !libraries.empty() && HasGame(libraries.back() + kGameBelowLibrary); };
  for (const std::string& steam : steams) {
    if (steam.empty()) continue;
    if (add(steam); found()) return libraries;
    for (const char* list : {"/steamapps/libraryfolders.vdf", "/config/libraryfolders.vdf"})
      if (const auto text = hostfs::ReadFile(steam + list))
        for (const std::string& library : LibrariesIn(*text))
          if (add(library); found()) return libraries;
  }
  return libraries;
}

PlainGame FindPlainGame(const std::string& named, const std::string& faf, const std::string& home, const std::vector<std::string>& libraries) {
  if (!named.empty()) {
    const std::string folder = WithHome(named, home);
    if (HasGame(folder)) return {folder, "install.cfg names it", ""};
    return {"", "", folder};
  }
  std::string written;
  if (const auto lua = hostfs::ReadFile(faf + "/fa_path.lua"); lua && ReadLuaPath(*lua, "fa_path", &written)) {
    if (HasGame(written)) return {written, "FAF's fa_path.lua names it", ""};
    if (written[0] == '/' && HasGame(home + written)) return {home + written, "FAF's fa_path.lua names it without the home folder", ""};
    if (const std::string there = WineWholeDisk(written); HasGame(there)) return {there, "FAF's fa_path.lua names it as Wine does", ""};
  }
  for (const std::string& library : libraries)
    if (HasGame(library + kGameBelowLibrary)) return {library + kGameBelowLibrary, "in a Steam library", ""};
  return {};
}

std::vector<std::string> PlayerFolders(const std::string& documents, const std::vector<std::string>& libraries) {
  const std::string below = "/My Games/Gas Powered Games/Supreme Commander Forged Alliance";
  std::vector<std::string> folders = {hostfs::CleanPath(documents) + below};
  // (9420 is Forged Alliance's number at Steam; older Protons call the folder My Documents, and may link one to the other)
  for (const std::string& library : libraries)
    for (const char* name : {"/Documents", "/My Documents"}) {
      const std::string folder = library + "/steamapps/compatdata/9420/pfx/drive_c/users/steamuser" + name + below;
      if (!hostfs::IsDirectory(folder)) continue;
      folders.push_back(folder);
      break;
    }
  return folders;
}

std::string PlainMounts(const std::string& game, const std::vector<std::string>& playerFolders) {
  std::string list;
  auto add = [&list](const std::string& folder, const std::string& place) {
    if ((folder + place).find_first_of("\t\n*") == std::string::npos) list += folder + "\t" + place + "\n";  // (signs of the list's own)
  };
  auto packed = [](const std::string& name, const char* ending) {
    return name.size() > 4 && hostfs::ToLower(name.substr(name.size() - 4)) == ending;
  };
  for (const std::string& player : playerFolders)
    for (const std::string kind : {"/maps", "/mods"})
      for (const std::string& name : hostfs::ListDirectory(player + kind)) {
        const std::string one = player + kind + "/" + name, place = kind + "/" + hostfs::ToLower(name);
        // (one is a folder, or a packed file that stands for the folder of its name)
        const bool folder = hostfs::IsDirectory(one);
        if (!folder && !packed(name, ".scd") && !packed(name, ".zip")) continue;
        const std::string point = folder ? place : place.substr(0, place.size() - 4);
        if (hostfs::CleanPath(point).rfind(kind + "/", 0) == 0) add(one, point);  // (a name of dots alone is no folder's)
      }
  for (const std::string& name : hostfs::ListDirectory(game + "/gamedata"))
    if (packed(name, ".scd")) add(game + "/gamedata/" + name, "/");
  add(game, "/");
  return list;
}

FoundGame FindGame(const std::string& faf, const std::string& home, const std::string& dataHome) {
  FoundGame found;
  found.faf = faf.empty() ? DefaultFafFolder(home) : WithHome(faf, home);
  // (FAF makes its bin folder for a game; a replay of another game version gets one of its own in replaydata, whole:
  // its init file, game files and fa_path.lua. Only replays watched: that one.)
  if (!hostfs::IsFile(found.faf + "/bin/init_faf.lua") && hostfs::IsFile(found.faf + "/replaydata/bin/init_faf.lua"))
    found.faf += "/replaydata", found.fafHow = "only its replays' copy, replaydata";
  if (!hostfs::IsFile(found.faf + "/bin/init_faf.lua")) {
    found.problem = "FA Remastered needs Forged Alliance Forever (FAF) on this PC, started at least once, and did not find it in\n" + found.faf +
                    "\n\nInstall FAF (faforever.com) and open any game or replay in it once, so that it fetches its game files, then start FA Remastered again."
                    " If FAF lies in another folder, name that folder in the file install.cfg beside the program, in a line\nfaf = <folder>"
                    "\n\nTo play without FAF, write the line\nfiles = plain\nthere.";
    return found;
  }
  std::string written;
  const auto lua = hostfs::ReadFile(found.faf + "/fa_path.lua");
  if (!lua || !ReadLuaPath(*lua, "fa_path", &written)) {
    found.problem = "FAF's file " + found.faf + "/fa_path.lua, which names the game's folder, is missing or empty.\n\nStart FAF and open any game or replay in it once, then start FA Remastered again.";
    return found;
  }
  if (!HasPackedFiles(found.faf + "/gamedata")) {
    found.problem = "FAF's folder " + found.faf + "/gamedata has no game files (.nx2).\n\nStart FAF and open any game or replay in it once, so that it fetches them, then start FA Remastered again.";
    return found;
  }

  if (HasGame(written)) {
    found.game = written;
    found.how = "fa_path.lua names it";
  } else if (written[0] == '/' && HasGame(home + written)) {
    found.game = home + written;
    found.how = "fa_path.lua names it without the home folder";
  } else if (HasGame(WineWholeDisk(written))) {
    found.game = WineWholeDisk(written);
    found.how = "fa_path.lua names it as Wine does";
  } else {
    for (const std::string& library : SteamLibraries(home, dataHome))
      if (HasGame(library + kGameBelowLibrary)) {
        found.game = library + kGameBelowLibrary;
        found.how = "in a Steam library; fa_path.lua names " + written + ", which is not here";
        break;
      }
  }
  // (a path that holds the game's own folder, FAF's or the home folder cannot stand for another one: all that lies in it
  // would be looked for there)
  auto mapped = [&](const std::string& from, const std::string& to) {
    if (from == to) return true;
    if (Holds(from, to) || Holds(from, found.faf) || Holds(from, home)) return false;
    found.maps.emplace_back(from, to);
    return true;
  };
  if (!found.game.empty() && !mapped(written, found.game)) {
    found.problem = "FAF's file fa_path.lua names the folder\n" + written + "\nas the game's, and the game is in\n" + found.game +
                    "\n\nChoose that folder in FAF's settings and open any game or replay in FAF once, then start FA Remastered again.";
    found.game.clear();
    return found;
  }
  if (found.game.empty()) {
    found.problem = "Forged Alliance was not found. FAF's file fa_path.lua names the folder\n" + written +
                    "\nwhich has no game in it, and no Steam library of yours has the game.\n\nInstall Supreme Commander: Forged Alliance, "
                    "choose its folder in FAF's settings and open any game or replay in FAF once, then start FA Remastered again.";
    return found;
  }
  std::string vault;
  if (ReadLuaPath(*lua, "custom_vault_path", &vault) && vault[0] == '/' && !hostfs::IsDirectory(vault) && hostfs::IsDirectory(home + vault))
    mapped(vault, home + vault);
  return found;
}

std::string FafFilesProblem(const std::string& faf) {
  const std::string again = "\n\nStart FAF and open any game or replay in it once, then start FA Remastered again."
                            " To play without FAF, run the FA Remastered installer again and choose it there.";
  const auto lua = hostfs::ReadFile(faf + "/fa_path.lua");
  if (!lua || lua->find_first_not_of(" \t\r\n") == std::string::npos)
    return "FAF's file " + faf + "/fa_path.lua, which names the game's folder, is empty or cannot be read." + again;
  if (!HasPackedFiles(faf + "/gamedata")) return "FAF's folder " + faf + "/gamedata has no game files (.nx2)." + again;
  std::string written;
  if (ReadLuaPath(*lua, "fa_path", &written) && !written.empty() && !HasGame(written))
    return "Forged Alliance was not found. FAF's file fa_path.lua names the folder\n" + written +
           "\nand there is no game in it (gamedata with its .scd files).\n\nInstall Supreme Commander: Forged Alliance, or choose its folder in FAF's settings." + again;
  return "";
}

namespace {

// The packed files of a folder with this ending: their names in small letters, without it, and where each lies.
std::map<std::string, std::string> PackedFiles(const std::string& folder, const std::string& ending) {
  std::map<std::string, std::string> out;
  for (const std::string& name : hostfs::ListDirectory(folder)) {
    const std::string lower = hostfs::ToLower(name);
    if (lower.size() > ending.size() && lower.compare(lower.size() - ending.size(), ending.size(), ending) == 0)
      out.emplace(lower.substr(0, lower.size() - ending.size()), folder + "/" + name);
  }
  return out;
}

// What is wrong with one of them: `file` is not there, or is there and cannot be opened (a download cut short); "" for none.
// (a folder of that name, a packed file unpacked by hand, is taken as it is)
std::string Fault(const std::map<std::string, std::string>& there, const std::string& name, const std::string& file) {
  const auto at = there.find(name);
  if (at == there.end()) return file;
  return hostfs::IsDirectory(at->second) || moho::ZipArchive::Open(hostfs::Resolve(at->second)) ? "" : file + " (damaged)";
}

}  // namespace

std::vector<std::string> MissingGameFiles(const std::string& game, bool withFaf) {
  const std::map<std::string, std::string> there = PackedFiles(game + "/gamedata", ".scd");
  std::vector<std::string> out;
  if (there.empty()) return out;
  auto look = [&](const std::string& name) {
    if (const std::string fault = Fault(there, name, name + ".scd"); !fault.empty()) out.push_back(fault);
  };
  // (ambience.scd and skins.scd are empty; editor.scd, mods.scd and objects.scd hold nothing a match asks for)
  for (const char* name : {"effects", "env", "meshes", "projectiles", "props", "textures", "units"}) look(name);
  if (withFaf) return out;
  for (const char* name : {"lua", "mohodata", "moholua", "schook"}) look(name);  // (FAF has its own of these)
  // (the texts: one language is enough, whichever)
  std::string texts = "loc_US.scd";
  for (auto it = there.lower_bound("loc_"); it != there.end() && it->first.rfind("loc_", 0) == 0 && !texts.empty(); ++it)
    texts = Fault(there, it->first, it->second.substr(it->second.find_last_of('/') + 1));
  if (!texts.empty()) out.push_back(texts);
  return out;
}

std::vector<std::string> MissingFafFiles(const std::string& faf) {
  const std::map<std::string, std::string> there = PackedFiles(faf + "/gamedata", ".nx2");
  std::vector<std::string> out;
  const auto init = hostfs::ReadFile(faf + "/bin/init_faf.lua");
  if (there.empty() || !init) return out;
  const std::string named = hostfs::ToLower(*init);
  for (const char* name : {"effects", "env", "lua", "meshes", "projectiles", "textures", "units"}) {
    const std::string file = std::string(name) + ".nx2";
    if (named.find('"' + file + '"') == std::string::npos) continue;
    if (const std::string fault = Fault(there, name, file); !fault.empty()) out.push_back(fault);
  }
  return out;
}

}  // namespace moho::ui
