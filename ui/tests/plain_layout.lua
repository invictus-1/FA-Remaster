-- A screen of the game without FAF opened by its buttons and left up, for the lab's layout check (--dump-ui; suite/plain_round.sh):
-- `-- /screen lobby` the skirmish lobby, `gameoptions` its Game Options, `campaign` the list of missions, `briefing` the first
-- mission's briefing, `load` the campaign's load dialog, `profile` the profile dialog.
--   moho64ui --files plain --stage frontend --no-world --lua ui/tests/plain_layout.lua --frames 1500 --dump-ui -- /screen lobby
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local function Button(text)
    local found
    GetFrame(0):ApplyFunction(function(c)
        if not IsDestroyed(c) and c.label and c.OnClick and c.label.GetText and c.label:GetText() == LOC(text) and not c:IsHidden() then found = c end
    end)
    return found
end
local function Up(text)  -- (the menu slides away first, then the screen comes: up to 10 seconds)
    for i = 1, 100 do
        if Button(text) then return true end
        WaitSeconds(0.1)
    end
    return false
end
local function Press(text, now)
    if not now and not Up(text) then return false end
    local button = Button(text)
    if button then button:OnClick({Left = true}) WaitSeconds(1) end
    return button ~= nil
end
local screen = (GetCommandLineArg("/screen", 1) or {})[1] or "lobby"
ForkThread(function()
    WaitSeconds(4)
    local Prefs = import("/lua/user/prefs.lua")
    if not Prefs.ProfilesExist() then Prefs.CreateProfile("Tester") end
    Prefs.SetToCurrentProfile("ViewedTimeline", true)
    if screen == "lobby" or screen == "gameoptions" then
        check("Skirmish", Press("<LOC _Skirmish>"), true)
        Press("<LOC _No>", true)  -- (the tutorial's question)
        check("the lobby is up", Up("<LOC map_sel_0000>Game Options"), true)
        if screen == "gameoptions" then check("Game Options", Press("<LOC map_sel_0000>Game Options"), true) end
    elseif screen == "profile" then
        import("/lua/ui/dialogs/profile.lua").CreateDialog(function() end)
        WaitSeconds(1)
        check("the profile dialog", Up("<LOC PROFILE_0004>Create"), true)
    else
        check("Campaign", Press("<LOC _Campaign>"), true)
        Press("<LOC _No>", true)
        check("the missions' list", Up("<LOC sel_campaign_0015>Select"), true)
        if screen == "briefing" then
            check("Select", Press("<LOC sel_campaign_0015>Select"), true)
            check("the briefing", Up("<LOC opbrief_0003>Launch"), true)
        elseif screen == "load" then check("Load", Press("<LOC sel_campaign_0014>Load"), true) end
    end
    LOG("TEST done: " .. failed .. " failed")
end)
