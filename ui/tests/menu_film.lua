-- The main menu's film (Backdrop::Mode::Film, draw/film.h; Chris 2026-12-18 "Yes, video + still"): a looped video
-- behind the main menu, its first frame shown at once as a still, no map opened. A live window only (the film is the
-- window's picture's):
--   MOHO64UI_MENU_FILM_DIR=<a folder with menu_1080.mp4 + menu_1080.jpg>
--   moho64ui --init <init.lua> --prefs <a copy, remaster_menu_background = "film"> --stage frontend --window
--            --size 1600x900 --lua ui/tests/menu_film.lua --frames 2000000 --log out.log -- /exit 1
-- `-- /filmcase missing` with a folder holding no film: the background falls back to the flight (Dusk without the flight's
-- map, as in this run without --maps), said why. The film is the default (2026-12-18): the film case also runs with a
-- profile that does not name the option (window_checks wc_film_default); `-- /filmcase flight` with a profile holding
-- remaster_menu_background = "flight" and the film there: the flight from the start, no film begun or shown.
-- `-- /filmcase builtin` with a folder holding no film and MOHO64UI_CARD_KIND=2 (graphics built into the processor): the
-- program's own picture stands behind the menu, no map is ever begun.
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

-- `-- /filmcase game` (with --game-lua this file and --lua-again): a skirmish launched from the film's menu, then back: in
-- the game no film plays; back on the menu the film shows again from its still, and no menus' map is begun.
if case == "game" and rawget(_G, "SessionIsActive") and SessionIsActive() then
    ForkThread(function()
        WaitSeconds(2)
        local data = GetFrontEndData('menu_film_test') or {}
        failed = data.failed or 0
        check("in the game no film plays (its player ended)", waitFor(5, function() return info().filmPlayer == false end), true)
        check("and none is shown", info().filmShown, false)
        data.failed = failed
        SetFrontEndData('menu_film_test', data)
        ExitGame()
    end)
    return
end
if case == "game" then
    local data = GetFrontEndData('menu_film_test') or { visit = 0 }
    data.visit = data.visit + 1
    SetFrontEndData('menu_film_test', data)
    ForkThread(function()
        failed = data.failed or 0
        check("visit " .. data.visit .. ": the film shows", waitFor(5, function() return info().filmShown end), true)
        check("visit " .. data.visit .. ": its pictures play", waitFor(5, function() return (info().filmFrames or 0) > 30 end), true)
        if data.visit == 1 then
            data.mapsBegun = info().mapsBegun or 0
            SetFrontEndData('menu_film_test', data)
            LOG("TEST note launching a skirmish on SCMP_009 from the film's menu")
            import('/lua/SinglePlayerLaunch.lua').StartCommandLineSession('/maps/SCMP_009/SCMP_009_scenario.lua', false)
            return
        end
        check("back from the game: only the game's map was begun, none for the menu", info().mapsBegun or 0, data.mapsBegun + 1)
        check("and the game's world let go of under the film (LetGoOfWorld)", waitFor(5, function() return info().worldShows == "none" end), true)
        check("the renderer holds no world either", waitFor(3, function() return info().worldBounceLight == nil end), true)
        LOG("TEST note back on the menu: the window's picture shows " .. tostring(info().worldShows) .. " " .. tostring(info().worldMap))
        LOG("TEST done: " .. failed .. " failed")
        ExitApplication()
    end)
    return
end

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
    if case == "flight" then
        -- a profile that holds the flight (as one saved before the film was the default): the film is there, but never
        -- begun nor shown, not even for a moment while the options are read (LookSettings' own default is the film)
        check("a profile that holds the flight: the flight's mode from the start (Dusk: no --maps here)", info().mode == "flight" or info().mode == "dusk", true)
        local shown, player, until3 = false, false, moho64ui_WallSeconds() + 3
        while moho64ui_WallSeconds() < until3 do
            local i = info()
            shown = shown or i.filmShown == true
            player = player or (i.filmPlayer ~= nil and i.filmPlayer ~= false)
            WaitFrames(1)
        end
        check("no film shown in its first 3 s", shown, false)
        check("no film player made", player, false)
        check("the flight's map begun", waitFor(5, function() return (info().mapsBegun or 0) >= 1 end), true)
        LOG("TEST done: " .. failed .. " failed")
        ExitApplication()
        return
    end
    if case == "builtin" then
        check("built-in graphics without a film: still the film's mode", info().mode, "film")
        check("a picture shows within 2 s", waitFor(2, function() return info().filmShown end), true)
        check("it is the program's own", (info().filmStillW or 0) .. "x" .. (info().filmStillH or 0), "1920x1080")
        waitFor(4, function() return false end)
        check("it stays", info().filmShown and info().mode, "film")
        check("no map begun", info().mapsBegun or 0, 0)
        check("the window's picture shows no world", info().worldShows, "none")
        LOG("TEST done: " .. failed .. " failed")
        ExitApplication()
        return
    end
    local t0 = moho64ui_WallSeconds()
    check("the menu's background is the film from the start", info().mode, "film")
    check("its film was found", info().filmMissing or "", "")
    check("the film shows within 2 s of the menu's script", waitFor(2, function() return info().filmShown end), true)
    local f = info()
    LOG(string.format("TEST note the film showed %.2f s after the menu's script began (its still %dx%d, the video %dx%d at %.2f a second, %.2f s long)",
        moho64ui_WallSeconds() - t0, f.filmStillW or -1, f.filmStillH or -1, f.filmW or -1, f.filmH or -1, f.filmRate or -1, f.filmDuration or -1))
    check("its still was read", (f.filmStillW or 0) > 0, true)
    check("and shown before the video's first picture", waitFor(2, function() return (info().filmFrames or 0) > 0 end) and info().filmStillTaken, true)
    check("the video decoded on the video card (this PC's)", waitFor(2, function() return info().filmHardware == true end), true)
    check("the video plays: its pictures shown", waitFor(5, function() return (info().filmFrames or 0) > 0 end), true)
    check("no map opened for it (the window's picture shows no world)", info().worldShows, "none")
    check("no map begun behind", info().mapsBegun or 0, 0)
    -- it plays on and starts again from its first picture (the test's video is 2 s long, 60 a second): over 5 s of the
    -- PC's clock nearly every menu frame gets a new picture (the menu runs at 60 at most), few are passed over, and the
    -- loops follow the clock (a film whose times did not count on over its loops would race through them)
    local f0, menuFrames, start = info(), 0, moho64ui_WallSeconds()
    local frames0, skipped0, loops0 = f0.filmFrames or 0, f0.filmSkipped or 0, f0.filmLoops or 0
    while moho64ui_WallSeconds() < start + 5 do
        WaitFrames(1)
        menuFrames = menuFrames + 1
    end
    f = info()
    local shown, passed, loops = (f.filmFrames or 0) - frames0, (f.filmSkipped or 0) - skipped0, (f.filmLoops or 0) - loops0
    LOG(string.format("TEST note in 5 s: %d menu frames, %d pictures shown, %d passed over, %d loops", menuFrames, shown, passed, loops))
    check("a new picture in nearly every menu frame (at least 80 %)", shown >= 0.8 * math.min(menuFrames, 5 * 60), true)
    check("few passed over (at most 10 % of those shown)", passed <= 0.1 * shown, true)
    check("the loops follow the clock (2 or 3 in 5 s of a 2 s film)", loops >= 2 and loops <= 3, true)
    LOG(string.format("TEST note the film: %d pictures decoded, %d shown (%d in the last stretch), %d passed over, %d loops, the clock waited %d times; " ..
        "the longest decode %.1f ms, start again %.1f ms", f.filmDecoded or -1, f.filmFrames or -1, shown, f.filmSkipped or -1, f.filmLoops or -1,
        f.filmSlowed or -1, f.filmDecodeMs or -1, f.filmSeekMs or -1))
    check("the film never failed", f.filmWhy or "", "")
    -- the option changed live: the flight (its map begun), and back to the film (its map not needed: the world hidden)
    ConExecute("remaster_menu_background flight")
    check("the option to the flight: the flight's mode (Dusk: no --maps here)", waitFor(3, function() return info().mode == "flight" or info().mode == "dusk" end), true)
    check("the film's player ended", waitFor(3, function() return info().filmPlayer == false end), true)
    check("the flight's map begun", waitFor(5, function() return (info().mapsBegun or 0) >= 1 end), true)
    check("and shown (the window's picture holds a world)", waitFor(30, function() return info().worldShows == "menu" end), true)
    ConExecute("remaster_menu_background film")
    check("back to the film", waitFor(3, function() return info().mode == "film" and info().filmShown end), true)
    check("its pictures again", waitFor(5, function() return (info().filmFrames or 0) > 30 end), true)
    check("the map shown meanwhile let go of (the renderer's LetGoOfWorld): the window's picture shows no world",
          waitFor(8, function() return info().worldShows == "none" end), true)
    check("the renderer holds no world either", waitFor(3, function() return info().worldBounceLight == nil end), true)
    LOG("TEST note the test took " .. string.format("%.1f", moho64ui_WallSeconds() - t0) .. " s")
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
