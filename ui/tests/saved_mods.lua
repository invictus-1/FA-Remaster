-- A saved game and a replay whose mod is not here as it was (GameSession::ReplayCannotStart, ui/data/lua/otherfiles.lua). The case after
-- "--" (/modcase): save (a game with the runner's own small mod: saved, the replay kept), then in the front end load, other (the mod's
-- uid is another now) and gone (its folder is not there). In the front end `load` ends in the loaded game.
local case = (GetCommandLineArg("/modcase", 1) or {})[1]
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what) return end
    failed = failed + 1
    LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
end
local function Finish() LOG("TEST done: " .. failed .. " failed") ExitApplication() end
local function File(name, kind) return GetSpecialFilePath(import('/lua/user/prefs.lua').GetCurrentProfile().Name, name, kind or "SaveGame") end
local function Tick(t) while GameTick() < t do WaitFrames(1) end end
local inGame = rawget(_G, "SessionIsActive") and SessionIsActive()

if inGame then
    ForkThread(function()
        if case == "load" then
            check("the save with its mod as it was goes on", GameTick() >= 100, true)
            return Finish()
        end
        Tick(100)
        local mods = 0
        for _, m in __active_mods or {} do if m.name == "Saved Mods Test" then mods = mods + 1 end end
        check("the game has the test's mod", mods, 1)
        local said
        InternalSaveGame(File("Modded"), "Modded", function(worked) said = worked end)
        for i = 1, 3000 do if said ~= nil then break end WaitFrames(1) end
        check("the game is saved", said and true or false, true)
        Finish()
    end)
else
    ForkThread(function()
        WaitSeconds(0.5)
        local ok, code, text = LoadSavedGame(File("Modded"))
        if case == "load" then
            check("the save loads", ok and true or tostring(code) .. " " .. tostring(text), true)
            if not ok then Finish() end
            return
        end
        check("the save is refused", ok and true or false, false)
        check("its code", code, "WrongVersion")
        LOG("TEST note the log's words: " .. tostring(text))
        local other = import("/moho64ui/lua/otherfiles.lua")
        local why = other.Reason()
        LOG("TEST note the player's words: " .. tostring(why))
        check("the player's words name the mod", why ~= nil and string.find(why, "Saved Mods Test", 1, true) ~= nil, true)
        check("told once", other.Reason(), nil)
        -- the game's own load dialog says it
        LoadSavedGame(File("Modded"))
        local said
        local real = {ShowInfoDialog = function(parent, message) said = message end}
        local box = other.WithReason(real)
        box.changeLayoutFunction = 7
        check("what a script writes into it reaches the game's own", real.changeLayoutFunction, 7)
        box.ShowInfoDialog(GetFrame(0), "Wrong version")
        check("a box after a refused load says it", said ~= nil and string.find(said, "Saved Mods Test", 1, true) ~= nil, true)
        box.ShowInfoDialog(GetFrame(0), "Saving game...")
        check("the next box says its own", said, "Saving game...")
        Finish()
    end)
end
