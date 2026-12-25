-- The game without FAF: the map played last is not here any more (a map taken away, or one of FAF's: both ways to play share the
-- profile). Skirmish then opens with the game's own first map, and the map that is here stays the one chosen.
--   moho64ui --files plain --stage frontend --no-world --lua ui/tests/plain_lost_map.lua --frames 3000
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
ForkThread(function()
    WaitSeconds(0.5)
    local Prefs = import("/lua/user/prefs.lua")
    if not Prefs.ProfilesExist() then Prefs.CreateProfile("Tester") end
    local lobby = import("/lua/ui/lobby/lobby.lua")
    local first = import("/lua/ui/uiutil.lua").defaultScenario
    local here = "/maps/scmp_009/scmp_009_scenario.lua"
    for _, c in {{"/maps/no_such_map/no_such_map_scenario.lua", first, "a map that is gone"}, {here, here, "a map that is here"}} do
        Prefs.SetToCurrentProfile("LastScenario", c[1])
        lobby.CreateLobby("None", 0, "Tester", nil, nil, GetFrame(0), function() end)
        lobby.HostGame("Tester's Skirmish", c[1], true)
        WaitSeconds(1.5)
        check(c[3] .. ": the lobby's map", string.lower(tostring(Prefs.GetFromCurrentProfile("LastScenario"))), string.lower(c[2]))
        lobby.ReturnToMenu()
        WaitSeconds(0.5)
    end
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
