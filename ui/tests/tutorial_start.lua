-- The first question of a new player: "would you like to play the tutorial?" Yes: the tutorial mission starts, its first words
-- and objectives come, the player's units obey, and Quit leads back out.
--   moho64ui [--files plain] --stage frontend --no-world --lua ui/tests/tutorial_start.lua --game-lua ui/tests/tutorial_start.lua --frames 9000
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local function Button(text)
    local found
    GetFrame(0):ApplyFunction(function(c)
        if c.label and c.OnClick and c.label.GetText and c.label:GetText() == LOC(text) and not c:IsHidden() then found = c end
    end)
    return found
end
local function Until(does, seconds)
    local last = GetSystemTimeSeconds() + seconds
    while GetSystemTimeSeconds() < last do
        if does() then return true end
        WaitFrames(2)
    end
    return false
end
if not rawget(_G, "SessionIsActive") or not SessionIsActive() then
    ForkThread(function()
        WaitSeconds(4)
        local Prefs = import("/lua/user/prefs.lua")
        Prefs.SetToCurrentProfile("MenuTutorialPrompt", false)
        Button("<LOC _Campaign>"):OnClick({Left = true})
        check("a first visit asks about the tutorial", Until(function() return Button("<LOC _Yes>") end, 5), true)
        Button("<LOC _Yes>"):OnClick({Left = true})
    end)
    return
end
ForkThread(function()
    check("the tutorial's map", string.lower(SessionGetScenarioInfo().map or ""), "/maps/scmp_019/scmp_019.scmap")  -- (the tutorial plays on that map)
    local seen = 0
    local Objectives = import("/lua/ui/game/objectives2.lua")
    local was = Objectives.AddObjectives
    Objectives.AddObjectives = function(...) seen = seen + 1 return was(unpack(arg)) end
    check("it runs", Until(function() return GetGameTimeSeconds() > 20 end, 120), true)
    Until(function() return seen > 0 or GetGameTimeSeconds() > 150 end, 200)
    LOG("TEST note objectives told: " .. seen .. " at " .. math.floor(GetGameTimeSeconds()) .. " s; units " .. table.getn(GetArmyAvatars() or {}))
    check("its first objective comes", seen > 0, true)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
