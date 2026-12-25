// How a player's copy finds FAF and the game off Windows (ui/app/find_game.h), in home folders made up for each case.
//   find_game_test <an empty folder it may write in>
// Built and run on Linux by ui/tests/find_game_test.sh, after ./build.sh. Prints "ok ..." / "FAIL ..." lines and ends with
// "find_game_test: <n> failed".
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "app/find_game.h"
#include "core/hostfs.h"

namespace fs = std::filesystem;
using namespace moho;

namespace {

int failed = 0;
void Check(const std::string& what, bool ok, const std::string& got = "") {
  if (!ok) ++failed;
  std::printf("%s %s%s\n", ok ? "ok  " : "FAIL", what.c_str(), ok || got.empty() ? "" : (": got " + got).c_str());
}

void Write(const std::string& file, const std::string& text) {
  fs::create_directories(fs::path(file).parent_path());
  std::ofstream(file) << text;
}

const std::string kGame = "/steamapps/common/Supreme Commander Forged Alliance";

// A home folder with FAF in it: `faPath` is fa_path.lua's text ("": no such file).
std::string Home(const std::string& root, const std::string& name, const std::string& faPath, bool packed = true) {
  const std::string home = root + "/" + name;
  Write(home + "/.faforever/bin/init_faf.lua", "-- \n");
  if (!faPath.empty()) Write(home + "/.faforever/fa_path.lua", faPath);
  if (packed) Write(home + "/.faforever/gamedata/lua.nx2", "x");
  return home;
}
std::string Line(const std::string& path) { return "fa_path = \"" + path + "\"\nGameType = \"faf\"\n"; }
void Game(const std::string& folder) { Write(folder + "/gamedata/units.scd", "x"); }

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) return 2;
  const std::string root = fs::absolute(argv[1]).string();
  const std::string windowsForm = "C:/Program Files (x86)/Steam/steamapps/common/Supreme Commander Forged Alliance";
  std::string out;

  // fa_path.lua read as text
  Check("a double-quoted line", ui::ReadLuaPath("-- fa_path = \"/no\"\r\nfa_path = \"/a b/c\"\r\n", "fa_path", &out) && out == "/a b/c", out);
  Check("single quotes, local, no spaces", ui::ReadLuaPath("local fa_path='/x'", "fa_path", &out) && out == "/x", out);
  Check("long brackets", ui::ReadLuaPath("fa_path = [[/y z]]", "fa_path", &out) && out == "/y z", out);
  Check("another name that begins the same is not it", !ui::ReadLuaPath("fa_path_old = \"/x\"", "fa_path", &out));
  Check("never closed, empty, no value: none", !ui::ReadLuaPath("fa_path = \"/x\nfa_path = \"\"\nfa_path =\nfa_path", "fa_path", &out));

  Check("a byte-order mark first", ui::ReadLuaPath("\xEF\xBB\xBF" "fa_path = \"/x\"", "fa_path", &out) && out == "/x", out);

  // ~ and $HOME
  Check("~ and $HOME", ui::WithHome("~/.faforever", "/h") == "/h/.faforever" && ui::WithHome("$HOME/f", "/h") == "/h/f" &&
                           ui::WithHome("${HOME}/f", "/h") == "/h/f" && ui::WithHome("~", "/h") == "/h");
  Check("only in front, only the whole word", ui::WithHome("/a/~/b", "/h") == "/a/~/b" && ui::WithHome("~x/b", "/h") == "~x/b" &&
                                                  ui::WithHome("$HOMER/b", "/h") == "$HOMER/b");

  // the list of libraries, today's form and the one until 2021
  const auto now = ui::LibrariesIn("\"libraryfolders\"\n{\n\t\"0\"\n\t{\n\t\t\"path\"\t\t\"/a/Steam\"\n\t\t\"label\"\t\t\"\"\n\t\t\"apps\"\n\t\t{\n"
                                   "\t\t\t\"9420\"\t\t\"123\"\n\t\t}\n\t}\n\t\"1\"\n\t{\n\t\t\"path\"\t\t\"/mnt/My \\\"Games\\\"\"\n\t}\n}\n");
  Check("libraryfolders.vdf", now.size() == 2 && now[0] == "/a/Steam" && now[1] == "/mnt/My \"Games\"", std::to_string(now.size()));
  const auto old = ui::LibrariesIn("\"LibraryFolders\"\n{\n\t\"TimeNextStatsReport\"\t\"1600000000\"\n\t\"1\"\t\t\"/mnt/b\"\n}\n");
  Check("libraryfolders.vdf, the old form", old.size() == 1 && old[0] == "/mnt/b", std::to_string(old.size()));
  Check("a file cut short", ui::LibrariesIn("\"libraryfolders\" { \"0\" { \"path\" \"/a").size() <= 1);

  {  // the whole path
    const std::string game = root + "/whole games/FA";
    Game(game);
    const auto f = ui::FindGame("", Home(root, "whole", Line(game)), "");
    Check("the whole path", f.problem.empty() && f.game == game && f.maps.empty(), f.game + f.problem);
  }
  {  // the home folder cut off the front, the maps' folder too
    const std::string home = Home(root, "cut", "fa_path = \"/.local/share/Steam" + kGame + "\"\ncustom_vault_path = \"/My Games/FA\"\n");
    Game(home + "/.local/share/Steam" + kGame);
    Write(home + "/My Games/FA/maps/m/m_scenario.lua", "x");
    const auto f = ui::FindGame("~/.faforever", home, "");
    Check("home cut off the front", f.problem.empty() && f.game == home + "/.local/share/Steam" + kGame, f.game + f.problem);
    Check("  both paths stand for their folders", f.maps.size() == 2 && f.maps[0].first == "/.local/share/Steam" + kGame && f.maps[1].first == "/My Games/FA" &&
                                                     f.maps[1].second == home + "/My Games/FA", std::to_string(f.maps.size()));
    for (const auto& [from, to] : f.maps) hostfs::MapPrefix(from, to);
    Check("  the init file's own paths then lead there", hostfs::IsDirectory("/.local/share/Steam" + kGame + "/gamedata") && hostfs::IsDirectory("/My Games/FA/maps"));
  }
  const struct { const char* name; const char* steam; } places[] = {
      {"native", "/.local/share/Steam"}, {"link", "/.steam/steam"},
      {"flatpak", "/.var/app/com.valvesoftware.Steam/.local/share/Steam"}, {"snap", "/snap/steam/common/.local/share/Steam"}};
  for (const auto& p : places) {
    const std::string home = Home(root, p.name, Line(windowsForm)), steam = home + p.steam;
    Game(steam + kGame);
    const auto f = ui::FindGame("", home, "");
    Check(std::string("Windows' form, Steam ") + p.name, f.problem.empty() && f.game == steam + kGame && f.maps.size() == 1 && f.maps[0].first == windowsForm,
          f.game + f.problem);
  }
  {  // a second library, its folders written in small letters; Steam reached by two names
    // (a path of its own: hostfs keeps what it is told to the program's end, and the cases below want theirs unknown)
    const std::string games = "D:/Games/Forged Alliance", home = Home(root, "second", Line(games)), steam = home + "/.local/share/Steam", more = root + "/disk two/SteamLibrary";
    Write(steam + "/steamapps/libraryfolders.vdf", "\"libraryfolders\"\n{\n\"0\"\n{\n\"path\" \"" + steam + "\"\n}\n\"1\"\n{\n\"path\" \"" + more + "\"\n}\n}\n");
    fs::create_directories(home + "/.steam");
    fs::create_directory_symlink(steam, home + "/.steam/steam");
    Game(more + "/steamapps/common/supreme commander forged alliance");
    const auto libraries = ui::SteamLibraries(home, home + "/.local/share");
    Check("each library once", libraries.size() == 2, std::to_string(libraries.size()));
    const auto f = ui::FindGame("", home, "");
    Check("a second library, other letter case", f.problem.empty() && f.game == more + kGame, f.game + f.problem);
    for (const auto& [from, to] : f.maps) hostfs::MapPrefix(from, to);
    Check("  Windows' path then leads there", hostfs::IsFile(games + "/gamedata/units.scd"));
  }
  {  // the path as Wine writes it; a folder left behind by a game taken off again
    const std::string game = root + "/wine games/FA", home = Home(root, "wine", Line("Z:" + game));
    Game(game);
    auto f = ui::FindGame("", home, "");
    Check("Wine's form", f.problem.empty() && f.game == game && f.maps.size() == 1, f.game + f.problem);
    const std::string left = root + "/left/FA", other = Home(root, "leftover", Line(left));
    fs::create_directories(left + "/gamedata");
    Game(other + "/.local/share/Steam" + kGame);
    f = ui::FindGame("", other, "");
    Check("an empty gamedata is no game", f.problem.empty() && f.game == other + "/.local/share/Steam" + kGame, f.game + f.problem);
  }
  {  // $XDG_DATA_HOME
    const std::string home = Home(root, "xdg", Line(windowsForm));
    Game(root + "/data/Steam" + kGame);
    const auto f = ui::FindGame("", home, root + "/data");
    Check("Steam below $XDG_DATA_HOME", f.problem.empty() && f.game == root + "/data/Steam" + kGame, f.game + f.problem);
  }
  {  // nothing found; FAF not started; no FAF
    auto f = ui::FindGame("", Home(root, "none", Line(windowsForm)), "");
    Check("no game: said, with the path", f.game.empty() && f.maps.empty() && f.problem.find(windowsForm) != std::string::npos, f.problem);
    const std::string unstarted = Home(root, "unstarted", "");
    Game(unstarted + "/.local/share/Steam" + kGame);
    f = ui::FindGame("", unstarted, "");
    Check("fa_path.lua missing: open a game in FAF once, no search", f.game.empty() && f.problem.find("open any game or replay in it once") != std::string::npos, f.problem);
    f = ui::FindGame("", Home(root, "nopacked", Line(root + "/whole games/FA"), false), "");
    Check("no .nx2 files: open a game in FAF once", f.problem.find(".nx2") != std::string::npos, f.problem);
    f = ui::FindGame("", root + "/nofaf", "");
    Check("no FAF: said, with its folder here", f.problem.find(root + "/nofaf/.faforever") != std::string::npos && f.problem.find("C:") == std::string::npos, f.problem);
  }
  {  // only replays watched in FAF: its own whole copy in replaydata; once FAF has a game's, that one
    const std::string game = root + "/replay games/FA", home = root + "/replays";
    Game(game);
    Write(home + "/.faforever/replaydata/bin/init_faf.lua", "-- \n");
    Write(home + "/.faforever/replaydata/fa_path.lua", Line(game));
    Write(home + "/.faforever/replaydata/gamedata/lua.nx2", "x");
    auto f = ui::FindGame("", home, "");
    Check("only replays: replaydata", f.problem.empty() && f.game == game && f.faf == home + "/.faforever/replaydata" && !f.fafHow.empty(), f.faf + f.problem);
    Write(home + "/.faforever/bin/init_faf.lua", "-- \n");
    Write(home + "/.faforever/fa_path.lua", Line(game));
    Write(home + "/.faforever/gamedata/lua.nx2", "x");
    f = ui::FindGame("", home, "");
    Check("  a game's own folder first", f.problem.empty() && f.faf == home + "/.faforever" && f.fafHow.empty(), f.faf + f.problem);
  }
  for (const std::string& wide : {std::string("/"), std::string("/wide"), root}) {  // a path that holds the rest may not be made to stand for the game
    const std::string home = Home(root, "wide/" + std::to_string(wide.size()), Line(wide));
    Game(home + "/.local/share/Steam" + kGame);
    const auto f = ui::FindGame("", home, "");
    const bool holds = wide == "/" || wide == root;
    Check("fa_path \"" + std::string(wide == root ? "<the test's folder>" : wide) + "\"", holds ? f.maps.empty() && !f.problem.empty() : f.maps.size() == 1,
          std::to_string(f.maps.size()));
  }
  {  // Windows with FAF's files: what is wrong with them, before anything is mounted
    const std::string home = root + "/fafproblem", faf = home + "/faf", game = home + "/game";
    Game(game);
    Write(faf + "/gamedata/lua.nx2", "x");
    Check("no fa_path.lua", !ui::FafFilesProblem(faf).empty());
    for (const char* cut : {"", "  \r\n\n"}) {
      Write(faf + "/fa_path.lua", cut);
      Check("an empty fa_path.lua", ui::FafFilesProblem(faf).find("is empty") != std::string::npos);
    }
    Write(faf + "/fa_path.lua", Line(game));
    Check("all there: no problem", ui::FafFilesProblem(faf).empty(), ui::FafFilesProblem(faf));
    Write(faf + "/fa_path.lua", Line(home + "/gone"));
    Check("a folder without the game is named", ui::FafFilesProblem(faf).find(home + "/gone") != std::string::npos);
    Write(faf + "/fa_path.lua", "-- another form\nfa_path = Somewhere()\n");
    Check("a line it cannot read is no reason", ui::FafFilesProblem(faf).empty());
    Write(home + "/bare/fa_path.lua", Line(game));
    Check("no game files of FAF's", ui::FafFilesProblem(home + "/bare").find("gamedata") != std::string::npos);
  }
  {  // some of the packed files gone, or cut short
    const std::string packed = "PK\5\6" + std::string(18, '\0');  // (a packed file with nothing in it, whole)
    const std::string home = root + "/missing", game = home + "/game", faf = home + "/faf";
    auto text = [](const std::vector<std::string>& list) {
      std::string all;
      for (const std::string& name : list) all += name + " ";
      return all;
    };
    Check("no files at all: another message's", ui::MissingGameFiles(game, false).empty() && ui::MissingFafFiles(faf).empty());
    for (const char* name : {"Effects", "env", "lua", "meshes", "mohodata", "moholua", "projectiles", "props", "schook", "textures", "loc_DE"})
      Write(game + "/gamedata/" + name + ".SCD", packed);
    Check("one of the game's is named", text(ui::MissingGameFiles(game, false)) == "units.scd ", text(ui::MissingGameFiles(game, false)));
    Write(game + "/gamedata/units.scd", packed);
    Check("all of them, in another language", ui::MissingGameFiles(game, false).empty(), text(ui::MissingGameFiles(game, false)));
    Write(game + "/gamedata/env.SCD", "PK\3\4 the first half of a file");
    Write(game + "/gamedata/lua.SCD", "");
    Check("a file cut short and an empty one", text(ui::MissingGameFiles(game, false)) == "env.scd (damaged) lua.scd (damaged) ", text(ui::MissingGameFiles(game, false)));
    Check("with FAF its own scripts do for the empty one", text(ui::MissingGameFiles(game, true)) == "env.scd (damaged) ", text(ui::MissingGameFiles(game, true)));
    Write(game + "/gamedata/env.SCD", packed), Write(game + "/gamedata/lua.SCD", packed);
    Write(game + "/gamedata/loc_DE.SCD", "half");
    Check("the only language damaged", text(ui::MissingGameFiles(game, false)) == "loc_DE.SCD (damaged) ", text(ui::MissingGameFiles(game, false)));
    Write(game + "/gamedata/loc_US.scd", packed);
    Check("another one is whole", ui::MissingGameFiles(game, false).empty(), text(ui::MissingGameFiles(game, false)));
    Write(home + "/unpacked/gamedata/units.scd/units/one.txt", "x");
    Check("a folder of a packed file's name is taken", text(ui::MissingGameFiles(home + "/unpacked", true)).find("units") == std::string::npos,
          text(ui::MissingGameFiles(home + "/unpacked", true)));
    Write(home + "/few/gamedata/units.scd", packed);
    for (const char* name : {"effects", "env", "meshes", "projectiles", "props", "textures"}) Write(home + "/few/gamedata/" + name + ".scd", packed);
    Check("with FAF its own scripts do", ui::MissingGameFiles(home + "/few", true).empty(), text(ui::MissingGameFiles(home + "/few", true)));
    Check("without FAF they are missing", text(ui::MissingGameFiles(home + "/few", false)) == "lua.scd mohodata.scd moholua.scd schook.scd loc_US.scd ",
          text(ui::MissingGameFiles(home + "/few", false)));
    Write(faf + "/gamedata/lua.nx2", packed);
    Write(faf + "/bin/init_faf.lua", "allowed[\"lua.nx2\"] = true\nallowed[\"Units.nx2\"] = true\n");
    Check("of FAF's what its init file names", text(ui::MissingFafFiles(faf)) == "units.nx2 ", text(ui::MissingFafFiles(faf)));
    Write(faf + "/gamedata/units.nx2", "half"), Write(faf + "/gamedata/env.nx2", "half");
    Check("a damaged one too, one it does not name not", text(ui::MissingFafFiles(faf)) == "units.nx2 (damaged) ", text(ui::MissingFafFiles(faf)));
  }
  // ---- a game without FAF
  {  // install.cfg, one reader for the program and the installer
    auto c = ui::ReadInstallConfig("\xEF\xBB\xBF" "# files = plain\r\nFAF = \"C:/a b\"\r\n");
    Check("install.cfg of before the choice: FAF", c.faf == "C:/a b" && c.files.empty() && c.Choice() == "faf", c.Choice());
    c = ui::ReadInstallConfig("faf=/f\nfiles = \"Plain\"\ngame=/g\n");
    Check("the choice, in capitals and quotes", c.Choice() == "plain" && c.game == "/g", c.Choice());
    c = ui::ReadInstallConfig("faf = /f\nfiles = nonsense");
    Check("another word is no choice", c.files.empty() && c.Choice() == "faf", c.files);
    Check("an empty file: nothing chosen", ui::ReadInstallConfig("").Choice().empty() && ui::ReadInstallConfig("\n=\n = \n#\nfaf =\n").Choice().empty());
  }
  {  // where the game is
    const std::string home = root + "/plain", named = home + "/named", library = home + "/lib";
    Game(named);
    Game(library + kGame);
    auto g = ui::FindPlainGame("~/named", home + "/nofaf", home, {library});
    Check("the folder install.cfg names", g.game == named, g.game);
    g = ui::FindPlainGame("~/gone", home + "/nofaf", home, {library});
    Check("a named folder without the game: no other taken", g.game.empty() && g.emptied == home + "/gone", g.game + g.emptied);
    g = ui::FindPlainGame("", home + "/nofaf", home, {home + "/empty", library});
    Check("else a Steam library's", g.game == library + kGame, g.game);
    Write(home + "/faf/fa_path.lua", Line("Z:" + named));
    g = ui::FindPlainGame("", home + "/faf", home, {library});
    Check("else FAF's fa_path.lua, as Wine writes it", g.game == named, g.game);
    Check("nowhere: nothing", ui::FindPlainGame("", home + "/nofaf", home, {}).game.empty());
    // Windows: Steam's list is read up to the first library with the game, no folder behind it is asked for.
    std::filesystem::create_directories(home + "/steam/steamapps");
    std::filesystem::create_directories(home + "/later/steamapps");
    Write(home + "/steam/steamapps/libraryfolders.vdf", "\"0\" { \"path\" \"" + home + "/steam\" }\n\"1\" { \"path\" \"" + library + "\" }\n\"2\" { \"path\" \"" + home + "/later\" }\n");
    auto l = ui::WindowsSteamLibraries({"", home + "/steam", home + "/later"});
    Check("the search ends with the game", l.size() == 2 && l[0] == home + "/steam" && l[1] == library, std::to_string(l.size()));
    l = ui::WindowsSteamLibraries({library, home + "/steam"});
    Check("Steam's own folder has it: no list is read", l.size() == 1 && l[0] == library, std::to_string(l.size()));
    l = ui::WindowsSteamLibraries({home + "/later", home + "/none"});
    Check("no game anywhere: all that are there", l.size() == 1, std::to_string(l.size()));
  }
  {  // what is mounted, and in which order
    const std::string home = root + "/mounts", library = home + "/lib", below = "/My Games/Gas Powered Games/Supreme Commander Forged Alliance";
    const std::string own = home + "/Documents" + below, proton = library + "/steamapps/compatdata/9420/pfx/drive_c/users/steamuser/My Documents" + below;
    const std::string game = library + kGame;
    Game(game);
    Write(own + "/maps/My Map.v0001/My Map_scenario.lua", "x");
    Write(own + "/maps/readme.txt", "x");
    Write(own + "/mods/Packed.SCD", "x");
    for (const char* dots : {"/mods/...scd", "/mods/..scd", "/maps/...zip"}) Write(own + dots, "x");  // (names of dots alone: left out)
    Write(proton + "/maps/theirs/theirs_scenario.lua", "x");
    const auto folders = ui::PlayerFolders(home + "/Documents/", {home + "/empty", library});
    Check("the player's folders: the documents, and Proton's", folders.size() == 2 && folders[0] == own && folders[1] == proton, std::to_string(folders.size()));
    const std::string want = own + "/maps/My Map.v0001\t/maps/my map.v0001\n" + own + "/mods/Packed.SCD\t/mods/packed\n" + proton + "/maps/theirs\t/maps/theirs\n" +
                             game + "/gamedata/units.scd\t/\n" + game + "\t/\n";
    const std::string got = ui::PlainMounts(game, folders);
    Check("the mounts: maps, mods, the packed files, the game's folder", got == want, got);
  }
  std::printf("find_game_test: %d failed\n", failed);
  return failed ? 1 : 0;
}
