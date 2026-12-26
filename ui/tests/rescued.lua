-- The game saved as the program had to close (savedgame.lua, RescueFile; ui::RescueGame): after device_lost.lua's case
-- "fail", in the same player's folder, the next start loads it from the main menu and plays on.
--   moho64ui ... --stage frontend --lua ui/tests/rescued.lua --game-lua ui/tests/rescued.lua --frames 20000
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
local function Finish()
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end
local name = "Rescued Game"
local function Profile() return import('/lua/user/prefs.lua').GetCurrentProfile().Name end

if not rawget(_G, "SessionIsActive") or not SessionIsActive() then
    ForkThread(function()
        WaitSeconds(0.5)
        local listed = false
        for profile, files in GetSpecialFiles('SaveGame').files do
            for _, file in files do
                if profile == Profile() and file == name then listed = true end
            end
        end
        check("the load window lists it", listed, true)
        local ok, code, text = LoadSavedGame(GetSpecialFilePath(Profile(), name, 'SaveGame'))
        check("it loads", ok and true or tostring(code) .. " " .. tostring(text), true)
        if not ok then Finish() end
    end)
else
    ForkThread(function()
        for i = 1, 20000 do
            if GameTick() > 0 then break end
            WaitFrames(1)
        end
        local from = GameTick()
        LOG("TEST note: it goes on at beat " .. from)
        check("it goes on where it was, not at its start", from > 10, true)
        check("the player's own units are there", table.getn(GetArmyAvatars() or {}) > 0, true)
        for i = 1, 20000 do
            if GameTick() >= from + 100 then break end
            WaitFrames(1)
        end
        check("and plays on", GameTick() >= from + 100, true)
        Finish()
    end)
end
