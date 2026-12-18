-- The main menu's film (Backdrop::Mode::Film, draw/film.h; Chris 2026-12-18 "Yes, video + still"): a looped video
-- behind the main menu, its first frame shown at once as a still, no map opened. A live window only (the film is the
-- window's picture's):
--   MOHO64UI_MENU_FILM_DIR=<a folder with menu_1080.mp4 + menu_1080.jpg>
--   moho64ui --init <init.lua> --prefs <a copy, remaster_menu_background = "film"> --stage frontend --window
--            --size 1600x900 --lua ui/tests/menu_film.lua --frames 2000000 --log out.log -- /exit 1
-- `-- /filmcase missing` with a folder holding no film: the background falls back to the flight (Dusk without the flight's
-- map, as in this run without --maps), said why.
-- Every check logs "TEST ok ..." or "TEST FAIL ..."; the last line is "TEST done: <n> failed". It ends the program.
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function info() return moho64ui_MenuFlight() or {} end
-- (until `test` holds, at most `seconds` of the PC's clock: a live window's frames go at its own rate)
local function waitFor(seconds, test)
    local untilAt = moho64ui_WallSeconds() + seconds
    while moho64ui_WallSeconds() < untilAt do
        if test() then return true end
        WaitFrames(1)
    end
    return test()
end
local case = (GetCommandLineArg("/filmcase", 1) or {})[1] or "film"

ForkThread(function()
    if case == "missing" then
        -- (the flight, or Dusk where the flight's map is not there: the test's run has no --maps)
        check("no film there: the background falls back as the flight's does", waitFor(10, function() return info().mode == "flight" or info().mode == "dusk" end), true)
        check("and says why", string.find(info().filmMissing or "", "no film in", 1, true) ~= nil, true)
        check("no film player", info().filmPlayer, false)
        LOG("TEST done: " .. failed .. " failed")
        ExitApplication()
        return
    end
    local t0 = moho64ui_WallSeconds()
    check("the menu's background is the film from the start", info().mode, "film")
    check("the film shows within 2 s of the menu's script", waitFor(2, function() return info().filmShown end), true)
    local f = info()
    LOG(string.format("TEST note the film showed %.2f s after the menu's script began (its still %dx%d, the video %dx%d at %.2f a second, %.2f s long)",
        moho64ui_WallSeconds() - t0, f.filmStillW or -1, f.filmStillH or -1, f.filmW or -1, f.filmH or -1, f.filmRate or -1, f.filmDuration or -1))
    check("its still was read", (f.filmStillW or 0) > 0, true)
    check("the video plays: its pictures shown", waitFor(5, function() return (info().filmFrames or 0) > 0 end), true)
    check("no map opened for it (the window's picture shows no world)", info().worldShows, "none")
    check("no map begun behind", info().mapsBegun or 0, 0)
    -- it plays on and starts again from its first picture (the test's video is 2 s long)
    local frames0 = info().filmFrames or 0
    check("it loops: again from its start twice within 6 s", waitFor(6, function() return (info().filmLoops or 0) >= 2 end), true)
    f = info()
    local shown = (f.filmFrames or 0) - frames0
    LOG(string.format("TEST note the film: %d pictures decoded, %d shown (%d in the last stretch), %d passed over, %d loops, the clock waited %d times; " ..
        "the longest decode %.1f ms, start again %.1f ms", f.filmDecoded or -1, f.filmFrames or -1, shown, f.filmSkipped or -1, f.filmLoops or -1,
        f.filmSlowed or -1, f.filmDecodeMs or -1, f.filmSeekMs or -1))
    check("pictures keep coming (more than 60 in the last stretch)", shown > 60, true)
    check("the film never failed", f.filmWhy or "", "")
    -- the option changed live: the flight (its map begun), and back to the film (its map not needed: the world hidden)
    ConExecute("remaster_menu_background flight")
    check("the option to the flight: the flight's mode (Dusk: no --maps here)", waitFor(3, function() return info().mode == "flight" or info().mode == "dusk" end), true)
    check("the film's player ended", waitFor(3, function() return info().filmPlayer == false end), true)
    check("the flight's map begun", waitFor(5, function() return (info().mapsBegun or 0) >= 1 end), true)
    ConExecute("remaster_menu_background film")
    check("back to the film", waitFor(3, function() return info().mode == "film" and info().filmShown end), true)
    check("its pictures again", waitFor(5, function() return (info().filmFrames or 0) > 30 end), true)
    LOG("TEST note the test took " .. string.format("%.1f", moho64ui_WallSeconds() - t0) .. " s")
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
