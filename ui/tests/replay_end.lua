-- A replay watched to its end: the original's player ends the game itself when the file has no more (0x53d63d: EndGame
-- and one more beat), and the interface says "Replay over." once (uimain.NoteGameOver, 0x895491). READ 2026-12-24. Then
-- a jump back with the timeline: the game is not over there, and its end is said again when it comes.
-- Run after replay_record.lua with the same preferences folder:
--   moho64ui --stage frontend --lua ui/tests/replay_end.lua --game-lua ui/tests/replay_end.lua --frames 9000 ...
if not rawget(_G, "SessionIsActive") or not SessionIsActive() then
    SetPreference("moho64ui_test_replay_end", { phase = 1, tick = 0, failed = 0 })
    SavePreferences()
    local profile = import("/lua/user/prefs.lua").GetCurrentProfile().Name
    LOG("TEST note launched: " .. tostring(LaunchReplaySession(GetSpecialFilePath(profile, "moho64_test", "Replay"))))
    return
end
local note = GetPreference("moho64ui_test_replay_end")
local failed = note.failed
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
ForkThread(function()
    local main, score = import("/lua/ui/uimain.lua"), import("/lua/ui/game/score.lua")
    local real, announce, times, words = main.NoteGameOver, score.ArmyAnnounce, 0, nil
    main.NoteGameOver = function() times = times + 1 return real() end
    score.ArmyAnnounce = function(army, text, ...) words = text return announce(army, text, unpack(arg)) end
    WaitSeconds(2)
    check("a replay", SessionIsReplay(), true)
    check("which is not over at its start", SessionIsGameOver(), false)
    if note.phase == 1 then
        SetFocusArmy(1)
    end
    local waited = 0
    while not SessionIsGameOver() and waited < 300 do WaitSeconds(0.5) waited = waited + 0.5 end
    check("at its end the game is over", SessionIsGameOver(), true)
    WaitSeconds(2)
    local tick = GameTick()
    check("which is said once", times, 1)
    check("with the replay's words", words and string.find(words, "Replay over") ~= nil, true)
    check("and every army is seen", GetFocusArmy(), -1)
    WaitSeconds(2)
    check("the game stands there", GameTick(), tick)
    check("and nothing is said again", times, 1)
    if note.phase == 1 then
        local s = moho64ui_ReplayTimeline()
        LOG("TEST note the end at beat " .. tick .. " of " .. tostring(s and s.ticks))
        local back = math.max(10, tick - 100)
        SetPreference("moho64ui_test_replay_end", { phase = 2, tick = tick, failed = failed })
        SavePreferences()
        local ok, why = import("/moho64ui/lua/timeline.lua").Seek(back)
        check("a jump back from the end is taken", ok, true)
        if not ok then LOG("TEST note " .. tostring(why)) LOG("TEST done: " .. failed .. " failed") ConExecute("exit") end
        return
    end
    check("the same end as before the jump", tick, note.tick)
    LOG("TEST done: " .. failed .. " failed")
    ConExecute("exit")
end)
