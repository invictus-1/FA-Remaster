-- "Open a Report" (ours; /moho64ui/lua/reportopen.lua, the host's moho64ui_ReportFile in ui/user/report.cpp, the main
-- menu's line of ui/data/hook/lua/ui/menus/main.lua, the replay's start in ui/data/hook/lua/ui/game/gamemain.lua; the
-- debugger's step C, Chris 2026-11-28). Three runs with one "Desktop" (MOHO64UI_REPORT_FOLDER), the case after "--":
--   game:  a game (--stage setup --session session_ai.lua --seed 7 --game-lua ui/tests/report_open.lua --frames 6000
--          -- /reportopencase game): at 50 s of game time a report by hand is written with a note (report.lua's Write,
--          what the question's Enter does), then the run ends itself
--   menu:  the front end (--stage frontend --lua ui/tests/report_open.lua --game-lua ui/tests/report_open.lua --frames
--          6000 -- /reportopencase menu), its own preferences: a report made at the main menu; the list (newest first:
--          the menu's with replay = false, the game's with its note, its asked time and replay = true); "open" refuses
--          a name that is no report's, a report that is not there and the menu's report ("no game in it"), and takes
--          the game's record out (a file that begins "Supreme Commander v1.50"); the menu's line "Open a Report" right
--          of "Report a Problem"; its click lists both, the menu's report greyed and not clickable; Escape closes the
--          box; a click on the game's report launches its replay. In the replay: the host names it once, the replay
--          pauses at 30 s before the asking (beat 200) and stays there; the log's line "moho64ui: a report opened:
--          <name>, at 0:20 (the player asked at 0:50)" is read by the runner. The run ends itself.
--   small: the front end at 1280x720 (--frames 300 -- /reportopencase small): both lines inside the screen, on one line,
--          clear of "What's new"
-- Every check logs "TEST ok ..." or "TEST FAIL ..."; the last line is "TEST done: <n> failed".
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function WaitFor(cond, frames)
    for i = 1, frames do
        if cond() then return true end
        WaitFrames(1)
    end
    return cond() and true or false
end
local function up(control) return control and not IsDestroyed(control) and true or false end
local case = (GetCommandLineArg("/reportopencase", 1) or {})[1]
local gameNote = "the test's note: open me"
local menuNote = "the menu's note"
local ESC = 27
local failedKey = "moho64ui_test_report_open_failed"

if rawget(_G, "SessionIsActive") and SessionIsActive() then
    if not SessionIsReplay() then
        -- the game: a report by hand at 50 s of game time
        ForkThread(function()
            check("a case is named (game)", case, "game")
            check("the game runs to 50 s", WaitFor(function() return GameTick() >= 500 end, 5400), true)
            local Report = import("/moho64ui/lua/report.lua")
            local file = Report.Write(gameNote, GetGameTimeSeconds())
            check("the report is written", type(file) == 'string' and string.find(file, "remaster_report_", 1, true) ~= nil, true)
            check("its note with the time of the asking", Report.State.note, gameNote .. " [asked at game time 0:50]")
            LOG("TEST note the game's report: " .. tostring(file))
            LOG("TEST done: " .. failed .. " failed")
            ExitApplication()
        end)
        return
    end
    -- the replay of the opened report (the front end's failures counted in)
    failed = GetPreference(failedKey) or 0
    SetPreference(failedKey, nil)
    ForkThread(function()
        local Open = import("/moho64ui/lua/reportopen.lua")
        check("the replay is the opened report", WaitFor(function() return Open.State.opened ~= false end, 60), true)
        local opened = Open.State.opened or {}
        check("the host named it: the report's name", string.find(opened.name or "", "^remaster_report_.*%.zip$") ~= nil, true)
        check("and its time of the asking", opened.asked, 50)
        check("it arrives", WaitFor(function() return Open.State.arrived ~= false end, 3000), true)
        local arrived = Open.State.arrived or {}
        check("at 30 s before the asking: beat 200", arrived.tick, 200)
        check("its target was beat 200", arrived.target, 200)
        check("the replay is paused there", SessionIsPaused(), true)
        WaitFrames(60)
        check("and stays there", GameTick(), 200)
        check("the timeline's jump is over", moho64ui_ReplayTimeline().seeking, false)
        check("the host names it only once", moho64ui_ReportFile("opened"), nil)
        LOG("TEST done: " .. failed .. " failed")
        ExitApplication()
    end)
    return
end

-- the front end
local main = import("/lua/ui/menus/main.lua")
local function layout()
    local frame = GetFrame(0)
    local report, open, news = main.RemasterMenuReport.link, main.RemasterMenuOpenReport.link, main.RemasterMenuBuild.link
    check("the main menu has the line Open a Report", up(open), true)
    check("its text", main.RemasterMenuOpenReport.text, "Open a Report")
    if up(open) and up(report) then
        LOG("TEST note Report a Problem: " .. report.Left() .. "," .. report.Top() .. " to " .. report.Right() .. "," .. report.Bottom() ..
            "; Open a Report: " .. open.Left() .. "," .. open.Top() .. " to " .. open.Right() .. "," .. open.Bottom() ..
            (up(news) and ("; What's new: " .. news.Left() .. " to " .. news.Right()) or "") .. " of " .. frame.Right() .. "x" .. frame.Bottom())
        check("on the line of Report a Problem, to its right", open.Top() == report.Top() and open.Bottom() == report.Bottom() and open.Left() > report.Right(), true)
        check("inside the screen", open.Left() >= 0 and open.Right() <= frame.Right() and open.Bottom() <= frame.Bottom() and open.Top() > frame.Bottom() * 0.9, true)
        check("clear of What's new", not up(news) or open.Right() < news.Left(), true)
    end
end

ForkThread(function()
    WaitSeconds(1)
    if case == "small" then
        layout()
        LOG("TEST done: " .. failed .. " failed")
        ExitApplication()
        return
    end
    check("a case is named (menu)", case, "menu")
    local Report = import("/moho64ui/lua/report.lua")
    local Open = import("/moho64ui/lua/reportopen.lua")
    -- a report at the main menu: no game in it
    local menuFile = Report.Write(menuNote)
    check("a report at the main menu is written", type(menuFile), "string")
    if up(Report.Controls.told) then Report.Controls.told:Close() end
    WaitFrames(2)

    -- the list: newest first
    local list = moho64ui_ReportFile("list") or {}
    check("two reports listed", table.getn(list), 2)
    local menuOne, gameOne = list[1] or {}, list[2] or {}
    for _, t in { Open.RowText({ name = "remaster_report_2026-01-01_00-00-00.zip", when = menuOne.when, note = string.rep("a long note ", 12), replay = false }), Open.RowText({ name = "remaster_report_2026-01-01_00-00-00.zip", when = menuOne.when, note = string.rep("a long note ", 12), replay = true }) } do
        check("a row with a long note: 106 letters at most", string.len(t) <= 106, true)
    end
    LOG("TEST note the list: " .. tostring(menuOne.name) .. " (" .. tostring(menuOne.when) .. ") / " .. tostring(gameOne.name) .. " (" .. tostring(gameOne.when) .. ")")
    check("the newest first: the menu's", menuOne.note, menuNote)
    check("the menu's: no time of the asking", menuOne.asked, nil)
    check("the menu's: no game in it", menuOne.replay, false)
    check("the game's: its note, the time taken off", gameOne.note, gameNote)
    check("the game's: its time of the asking", gameOne.asked, 50)
    check("the game's: its game in it", gameOne.replay, true)
    check("each with its time", type(menuOne.when) == 'string' and string.find(menuOne.when, "^%d%d%d%d%-%d%d%-%d%d %d%d:%d%d$") ~= nil, true)

    -- open: what is refused
    local file, why = moho64ui_ReportFile("open", "../t.prefs")
    check("a name that is no report's: refused", tostring(file) .. " " .. tostring(why), "nil not a report's name")
    file, why = moho64ui_ReportFile("open", "remaster_report_..\\..\\t.zip")
    check("a report's name with a way out: refused", tostring(file) .. " " .. tostring(why), "nil not a report's name")
    file, why = moho64ui_ReportFile("open", "remaster_report_1999-01-01_00-00-00.zip")
    check("a report that is not there: refused", tostring(file) .. " " .. tostring(why), "nil there is no such report on the Desktop")
    file, why = moho64ui_ReportFile("open", menuOne.name or "")
    check("the menu's report: refused, no game in it", file == nil and string.find(tostring(why), "^no game in it") ~= nil, true)
    check("nothing to find in a replay after a refusal", moho64ui_ReportFile("opened"), nil)

    -- open: the game's record taken out
    file, why = moho64ui_ReportFile("open", gameOne.name or "")
    check("the game's report opens", type(file), "string")
    LOG("TEST note opened into: " .. tostring(file) .. (why and (" (" .. tostring(why) .. ")") or ""))
    local stem = string.sub(gameOne.name or "", 1, -5)
    check("into the preferences' reports/opened, the zip's name", type(file) == 'string' and
        string.lower(string.gsub(string.sub(file, -(string.len("reports/opened/" .. stem .. ".SCFAReplay"))), "\\", "/")) == string.lower("reports/opened/" .. stem .. ".SCFAReplay"), true)
    local f = type(file) == 'string' and io.open(file, "rb")
    local head = f and f:read(23)
    if f then f:close() end
    check("the file is the game's replay", head, "Supreme Commander v1.50")
    local again = moho64ui_ReportFile("open", gameOne.name or "")
    check("opened again: the same file, written over", again, file)
    check("the front end finds nothing to go to (not a replay)", moho64ui_ReportFile("opened"), nil)

    -- the menu's line
    layout()
    local link = main.RemasterMenuOpenReport.link
    if up(link) then
        link:HandleEvent({ Type = 'MouseEnter' })
        link:HandleEvent({ Type = 'ButtonPress' })
    end
    WaitFrames(2)
    local box = Open.Controls.box
    check("a click on it: the box of reports", up(box), true)
    check("both reports shown", box and table.getn(box.rows or {}), 2)
    check("the menu's row says so", box and box.rows[1] and box.rows[1]:GetText(), menuOne.name .. " (" .. menuOne.when .. ") - " .. menuNote .. " - no game in it")
    check("the game's row with its note", box and box.rows[2] and box.rows[2]:GetText(), gameOne.name .. " (" .. gameOne.when .. ") - " .. gameNote)
    check("only the game's can be clicked", box and table.getn(box.links or {}), 1)
    moho64ui_Key(ESC)
    WaitFrames(3)
    check("Escape closes the box", up(box), false)
    check("and its Escape is no longer named", import("/lua/ui/uimain.lua").RemasterEscapeCount(), 0)
    check("the main menu still stands", up(link), true)

    -- the game's report clicked: its replay starts
    link:HandleEvent({ Type = 'ButtonPress' })
    WaitFrames(2)
    box = Open.Controls.box
    local row = box and box.links and box.links[1]
    check("the box again, its game's row", up(row), true)
    -- (the front end's failures carried into the replay's interface, a new Lua state, which ends the run)
    SetPreference(failedKey, failed)
    if row then row:HandleEvent({ Type = 'ButtonPress' }) end
    check("the replay is launched", Open.State.launched, true)
    LOG("TEST note the replay launched: " .. tostring(Open.State.last))
    if not Open.State.launched then
        SetPreference(failedKey, nil)
        LOG("TEST done: " .. failed .. " failed")
        ExitApplication()
    end
    -- (the front end goes; the replay's interface goes on in the branch above)
end)
