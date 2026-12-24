-- Two things the game's scripts are told, as the original tells them (READ 2026-12-24): gamemain.lua OnUserPause(pause),
-- when this player asks for a pause or a resume (0x8942b0 / 0x894330), and tracking.lua OnTrackUnit(camera, tracking),
-- when a camera begins or ends to follow units (0x7a8640 and the others), which shows "Tracking" under the clock.
-- A launched game with cheats (session_ai_cheats.lua), with FAF and with --files plain; --frames 5000.
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
ForkThread(function()
    WaitSeconds(6)
    local told = {}
    local function take() local t = table.concat(told, ", ") told = {} return t end
    local main, tracking = import("/lua/ui/game/gamemain.lua"), import("/lua/ui/game/tracking.lua")
    local onPause, onTrack = main.OnUserPause, tracking.OnTrackUnit
    main.OnUserPause = function(pause) table.insert(told, "pause " .. tostring(pause)) return onPause(pause) end
    tracking.OnTrackUnit = function(camera, on) table.insert(told, camera .. " " .. tostring(on)) return onTrack(camera, on) end

    SessionRequestPause()
    check("a pause is told at once", take(), "pause true")
    WaitSeconds(1)
    check("the game is paused", SessionIsPaused(), true)
    -- (WLD_SingleStep: one beat of the paused game; FAF's key "debug_pause_single_step")
    local stood = GetGameTick()
    WaitSeconds(0.5)
    check("it stands", GetGameTick(), stood)
    ConExecute("WLD_SingleStep")
    WaitSeconds(0.5)
    check("a single step: one beat", GetGameTick() - stood, 1)
    check("and paused again", SessionIsPaused(), true)
    SessionResume()
    check("and the resume", take(), "pause false")
    WaitSeconds(1)
    check("the game goes on", SessionIsPaused(), false)
    -- (wld_RunWithTheWind, as FAF's chat command /to-tick uses it: the beats as fast as they go, then a pause there)
    local tick = GetGameTick()
    ConExecute("wld_RunWithTheWind 1")
    WaitSeconds(2)
    ConExecute("wld_RunWithTheWind 0")
    local ran, gone = GetGameTick() - tick, GetGameTick()
    check("with the wind: many times the usual 20 beats in 2 s", ran > 60, true)
    WaitSeconds(2)
    check("then at the usual speed again", GetGameTick() - gone <= 26, true)
    LOG("TEST note with the wind " .. ran .. " beats in 2 s, after it " .. (GetGameTick() - gone))

    local tabs = import("/lua/ui/game/tabs.lua")
    local cam, cdr = GetCamera("WorldCamera"), GetArmyAvatars()[1]
    check("no word at first", tostring(tabs.controls.modeDisplay or false), "false")
    cam:TrackEntities({cdr:GetEntityId()}, 60, 0)
    WaitSeconds(0.5)
    check("a camera that follows a unit is told of", take(), "WorldCamera true")
    check("the word is shown", tabs.controls.modeDisplay and true or false, true)
    cam:TrackEntities({cdr:GetEntityId()}, 80, 0)
    WaitSeconds(0.5)
    check("told again when it is asked to again", take(), "WorldCamera true")
    cam:SnapTo(cdr:GetPosition(), nil, 80)
    WaitSeconds(0.5)
    check("and its end", take(), "WorldCamera false")
    check("the word is gone", tabs.controls.modeDisplay and true or false, false)
    LOG("TEST done: " .. failed .. " failed")
    ConExecute("exit")
end)
