// What the main menu tells the player in one line (ours; Chris's pick of 2026-11-09, the review's idea 1: "when a
// game, a map or a replay fails, the menu says so in a line"): a start that failed or fell back says why, and names
// the log. The original game says nothing on its menu; it has no such line.
#pragma once
#include <string>
#include <vector>

struct lua_State;

namespace moho::ui {

// One sentence for the player, kept until the menu has shown it (NoticesSeen). The same sentence twice is kept once.
// From any thread. The caller logs its own line; this is only the menu's. With `parts` the text has a %s for each of
// them, in their order: the menu translates the text (ui/data/loc) and what it knows of the parts, then puts them in;
// a cause in the system's own words stays as it is. Without parts the text stands as it is, a % in it too.
void AddMenuNotice(const std::string& text, std::vector<std::string> parts = {});
// The text with its parts in their places, in English.
std::string FilledNotice(const std::string& text, const std::vector<std::string>& parts);
// The run's log file, named under the menu's line ("" when the run writes none).
void SetMenuNoticeLog(const std::string& file);
// That file, as given ("" when the run writes none): the report's (report.cpp) log of this run.
std::string RunLogFile();
// moho64ui_Notices() -> { text, ..., log = file, formats = { { text with %s, part, ... }, ... } } | nil (the texts filled, in
// English; a formats entry of one text alone is not for string.format); moho64ui_NoticesSeen(): the menu showed them, they go;
// moho64ui_AddNoticeForTests(text, part, ...) (a run with a test script only).
void RegisterNoticeBindings(lua_State* L);

}  // namespace moho::ui
