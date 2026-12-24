-- A game whose interface does not come up: an interface mod with a mistake in it (suite/broken_mod.sh plants it). The player comes back
-- to the main menu, which says why, and a new game starts from there.
--   --stage setup --session <with the mod> --lua ui/tests/broken_mod.lua --lua-again --game-lua ui/tests/broken_mod.lua
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what) return end
    failed = failed + 1
    LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
end
local function Finish() LOG("TEST done: " .. failed .. " failed") ExitApplication() end
if rawget(_G, "SessionIsActive") and SessionIsActive() then
    ForkThread(function()
        WaitFrames(5)
        check("a game without the mod starts after it", GetPreference('broken_mod_test'), 'second')
        Finish()
    end)
    return
end
if not GetPreference('broken_mod_test') then
    SetPreference('broken_mod_test', 'first')
    ForkThread(function()  -- (the front end from before the game stands still while one runs: this thread ends with it)
        WaitSeconds(60)
        LOG("TEST FAIL no game and no menu came")
    end)
    return
end
ForkThread(function()
    WaitSeconds(0.5)
    local main = import("/lua/ui/menus/main.lua")
    local all = table.concat(main.RemasterMenuNotice.texts, " ")
    LOG("TEST note the menu says: " .. all)
    check("the menu is there and says that the game could not start", string.find(all, "could not start", 1, true) ~= nil, true)
    check("and that a mod may be why", string.find(all, "mod", 1, true) ~= nil, true)
    check("no game is left behind", SessionIsActive(), false)
    SetPreference('broken_mod_test', 'second')
    local scenario = import("/lua/ui/maputil.lua").LoadScenario("/maps/X1CA_001/X1CA_001_scenario.lua")
    LaunchSinglePlayerSession(import("/lua/singleplayerlaunch.lua").SetupCampaignSession(scenario, 2, 1,
        {opKey = "X1CA_001", campaignID = "uef", difficulty = 2}, false))
end)
