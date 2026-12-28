-- An evening in one run of the program (the deep bug check, 2026-12-28): eight games one after the other, on two maps, with four
-- factions, with a mod and without, by the menu, by a save loaded over a running game of another map, faction and mod, by
-- starting over, by a replay and by a save loaded out of that replay. In each: what belongs to it is there, and nothing of
-- the one before is left.
--   1 map A, no mod: saved              | 5 the match of 4 started over; then to the menu
--   2 map B, the mod on: saved          | 6 the replay of 5
--   3 the save of 1, loaded over 2      | 7 the save of 1, loaded out of the replay; then to the menu
--   4 the save of 2, loaded over 3      | 8 map A again, another faction, no mod
--   moho64ui --stage frontend --lua ui/tests/long_evening.lua --lua-again --game-lua ui/tests/long_evening.lua --no-world
--            --mods-folder <a folder with the test's mod> --prefs <a copy> --frames 200000 --log out.log [-- /second]
-- The test's mod (the runner writes it, suite/long_evening.sh): 77777 health for the UEF's commander, and a mark in gamemain.lua.
local kUid = "aaaaaaaa-0028-test-evening"
local kKey = "moho64ui_long_evening"
local Prefs = import('/lua/user/prefs.lua')
local inGame = rawget(_G, "SessionIsActive") and SessionIsActive()
local state = GetPreference(kKey, nil)
if type(state) ~= "table" then state = {game = 0, failed = 0} end
local A, B = "/maps/SCMP_009/SCMP_009_scenario.lua", "/maps/SCMP_012/SCMP_012_scenario.lua"
local f = {1, 3, 4}  -- (map A's faction, map B's, the last game's)
if HasCommandLineArg("/second") then  -- (the second round: other maps, other factions)
    A, B, f = "/maps/SCMP_019/SCMP_019_scenario.lua", "/maps/X1MP_002/X1MP_002_scenario.lua", {2, 4, 1}
end
local want = {
    {map = A, faction = f[1], mod = false}, {map = B, faction = f[2], mod = true}, {map = A, faction = f[1], mod = false, from = "a"},
    {map = B, faction = f[2], mod = true, from = "b"}, {map = B, faction = f[2], mod = true}, {map = B, faction = f[2], mod = true, replay = true},
    {map = A, faction = f[1], mod = false, from = "a"}, {map = A, faction = f[3], mod = false},
}
local function check(what, got, wanted)
    if got == wanted then
        LOG("TEST ok   game " .. state.game .. ": " .. what)
    else
        state.failed = state.failed + 1
        LOG("TEST FAIL game " .. state.game .. ": " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(wanted))
    end
end
local function Keep() SetPreference(kKey, state) SavePreferences() end
local function Finish()
    LOG("TEST done: " .. state.failed .. " failed")
    SetPreference(kKey, nil)
    SavePreferences()
    WaitSeconds(0.5)
    ExitApplication()
end
local function WaitFor(cond, frames)
    for i = 1, frames do
        if cond() then return true end
        WaitFrames(1)
    end
    return false
end
local function File(name, kind) return GetSpecialFilePath(Prefs.GetCurrentProfile().Name, name, kind or "SaveGame") end
local function Load(name)
    Keep()
    local ok, code, text = LoadSavedGame(File(name))
    if not ok then
        check(name .. " loads", tostring(code) .. " " .. tostring(text), "loads")
        Finish()
    end
end

if not inGame then
    ForkThread(function()
        WaitSeconds(1)
        if state.game > 0 then
            check("the menu is up again", WaitFor(function() return import('/lua/ui/menus/main.lua').ButtonSkirmish ~= nil end, 600), true)
            WaitSeconds(1)
        end
        state.game = state.game + 1
        if state.game == 6 then
            Keep()
            check("the replay starts", LaunchReplaySession(File("LastGame", "Replay")) and true, true)
            return
        end
        local w = want[state.game]
        local mods = {}
        if w.mod then mods = {import('/lua/mods.lua').AllMods()[kUid]} end
        check("the mods chosen are found", table.getn(mods), w.mod and 1 or 0)
        local launch = LaunchSinglePlayerSession
        rawset(_G, "LaunchSinglePlayerSession", function(session)
            session.scenarioMods = mods
            session.createReplay = true  -- (the plain game records none of a match started this way)
            for _, army in ipairs(session.teamInfo) do
                if army.Human then army.Faction = w.faction end
            end
            launch(session)
        end)
        Keep()
        import('/lua/SinglePlayerLaunch.lua').StartCommandLineSession(w.map, false)
    end)
    return
end

local function Us()
    local all = GetArmiesTable()
    return all.armiesTable[all.focusArmy] or {}
end
ForkThread(function()
    WaitFrames(5)
    -- (a game that came by a load, by starting over or out of the replay counts itself; one from the menu was counted there)
    if state.next then state.game, state.next = state.next, nil end
    local n = state.game
    local w = want[n]
    if not w then check("a game that belongs to the evening", n, "1 to 8") return Finish() end
    LOG("TEST note: game " .. n .. " begins at tick " .. GameTick())
    check("its map", string.lower(tostring(SessionGetScenarioInfo().map)), string.lower(string.gsub(w.map, "_scenario.lua", ".scmap")))
    check("a replay or not", SessionIsReplay() and true or false, w.replay or false)
    if not w.replay then check("its faction", (Us().faction or -1) + 1, w.faction) end
    local mods = 0
    for _, m in __active_mods or {} do if m.uid == kUid then mods = mods + 1 end end
    check("its mod", mods, w.mod and 1 or 0)
    check("the mod's change to a unit", __blueprints.uel0001.Defense.MaxHealth == 77777, w.mod)
    check("the mod's change to a script", rawget(import('/lua/ui/game/gamemain.lua'), "moho64_evening_mark") == true, w.mod)
    if w.from then
        check("it goes on where it was saved", GameTick() >= 60 and GameTick() < 200, true)
    else
        check("it begins at its beginning", GameTick() < 60, true)
        check("nothing is selected", table.getn(GetSelectedUnits() or {}), 0)
    end
    check("it is not paused", SessionIsPaused() and true or false, false)
    check("its speed is the ordinary one", GetGameSpeed(), 0)
    check("no order is in hand", import('/lua/ui/game/commandmode.lua').GetCommandMode()[1] or false, false)
    local function Groups()
        local groups = 0
        for _, set in import('/lua/ui/game/selection.lua').selectionSets do
            for _ in set do groups = groups + 1 break end
        end
        return groups
    end
    if w.from then WaitFor(function() return Groups() > 0 end, 2000) end  -- (they come once their units are known)
    check("its control groups", Groups(), w.from and 1 or 0)
    local units = 0
    if w.from then WaitSeconds(4) end  -- (the saved screen is put back first: a selection made under it is another case)
    if not w.replay then
        check("the own commander is there", WaitFor(function()
            UISelectionByCategory("COMMAND", false, false, false, false)
            units = table.getn(GetSelectedUnits() or {})
            return units > 0
        end, 3000), true)
        check("one commander", units, 1)
        local bp = GetSelectedUnits()[1]:GetBlueprint()
        check("of the own faction", tostring(bp.General.FactionName), ({"UEF", "Aeon", "Cybran", "Seraphim"})[w.faction])
        if not w.from then import("/lua/ui/game/selection.lua").AddCurrentSelectionSet("1") end
    end
    local start = GameTick()
    check("it runs", WaitFor(function() return GameTick() >= start + 65 end, 200000), true)
    -- left with something in hand each time: what is left over shows in the next one
    local function LeaveSomething()
        if w.replay then return end
        import('/lua/ui/game/commandmode.lua').StartCommandMode("order", {name = "RULEUCC_Move"})
        SetGameSpeed(3)
        WaitFrames(5)
    end
    if n == 1 or n == 2 then
        local said
        local name = n == 1 and "EveningA" or "EveningB"
        InternalSaveGame(File(name), name, function(worked) said = worked end)
        WaitFor(function() return said ~= nil end, 3000)
        check("it is saved", said and true or false, true)
    end
    LeaveSomething()
    if n == 1 or n == 5 or n == 7 then Keep() ExitGame() return end
    if n == 8 then return Finish() end
    state.next = n + 1
    if n == 2 or n == 6 then Load("EveningA")
    elseif n == 3 then Load("EveningB")
    elseif n == 4 then Keep() RestartSession() end
end)
