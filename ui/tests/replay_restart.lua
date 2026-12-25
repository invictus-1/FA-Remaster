-- "Restart Replay" and "Load Replay" in the menu of a replay being watched: the replay starts from its beginning, the
-- one chosen is opened. The original launches it from the running game (0x876e50: the front end's own function, which
-- both menus call). Also for a replay the program was started with, which no dialog has noted ('replay_filename').
-- Run after replay_record.lua with the same preferences folder:
--   moho64ui --stage frontend --lua ui/tests/replay_restart.lua --game-lua ui/tests/replay_restart.lua --frames 9000 ...
local function Kept()
    return GetSpecialFilePath(import("/lua/user/prefs.lua").GetCurrentProfile().Name, "moho64_test", "Replay")
end
if not rawget(_G, "SessionIsActive") or not SessionIsActive() then
    local note = GetPreference("moho64ui_test_replay_restart")
    if note and note.phase > 1 then return end  -- (a front end on the way between two replays)
    SetPreference("moho64ui_test_replay_restart", { phase = 1, failed = 0 })
    SavePreferences()
    LOG("TEST note launched: " .. tostring(LaunchReplaySession(Kept())))
    return
end
local note = GetPreference("moho64ui_test_replay_restart")
local failed = note.failed
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function Done()
    LOG("TEST done: " .. failed .. " failed")
    SetPreference("moho64ui_test_replay_restart", nil)
    SavePreferences()
    ConExecute("exit")
end
ForkThread(function()
    WaitSeconds(1)
    check("phase " .. note.phase .. ": a replay", SessionIsReplay(), true)
    check("from its beginning", GameTick() < 60, true)
    check("the army of a player is looked at or all", GetFocusArmy() ~= nil, true)
    if note.phase == 3 then Done() return end
    while GameTick() < 80 do WaitSeconds(0.2) end
    SetPreference("moho64ui_test_replay_restart", { phase = note.phase + 1, failed = failed })
    SavePreferences()
    local tabs, UIUtil = import("/lua/ui/game/tabs.lua"), import("/lua/ui/uiutil.lua")
    if note.phase == 1 then
        check("a replay that is not there is refused", LaunchReplaySession(Kept() .. ".none"), false)
        WaitSeconds(1)
        check("and the one watched goes on", SessionIsReplay() and GameTick() > 80, true)
        local info, told = UIUtil.ShowInfoDialog, nil
        UIUtil.ShowInfoDialog = function(parent, text, ...) told = text return info(parent, text, unpack(arg)) end
        local noted, real, asked = GetFrontEndData("replay_filename"), UIUtil.QuickDialog, nil
        check("the replay watched is noted", noted, Kept())
        UIUtil.QuickDialog = function(parent, text, yes, call, ...) asked = call return real(parent, text, yes, call, unpack(arg)) end
        SetFrontEndData("replay_filename", Kept() .. ".none")
        tabs.RemasterMenuAction("RestartReplay")()
        asked()
        check("its file gone: the player is told", told and string.find(told, "moho64_test") ~= nil, true)
        UIUtil.ShowInfoDialog, asked = info, nil
        SetFrontEndData("replay_filename", noted)
        WaitSeconds(1)
        check("and the replay goes on", SessionIsReplay(), true)
        tabs.RemasterMenuAction("RestartReplay")()
        UIUtil.QuickDialog = real
        check("the question comes", asked ~= nil, true)
        local ok, why = pcall(asked)
        check("its Yes runs without an error", ok, true)
        if not ok then LOG("TEST note " .. tostring(why)) end
    else
        -- (the Replay dialog's own way: it takes the whole screen away once the replay is taken)
        tabs.RemasterMenuAction("LoadReplay")()
        WaitSeconds(1)
        local ok, why = pcall(import("/lua/ui/dialogs/replay.lua").DoReplayLaunch, Kept())
        check("the Replay dialog's launch runs without an error", ok, true)
        if not ok then LOG("TEST note " .. tostring(why)) end
        SetPreference("moho64ui_test_replay_restart", { phase = 3, failed = failed })
        SavePreferences()
    end
    WaitSeconds(20)
    check("the replay starts over", false, true)
    Done()
end)
