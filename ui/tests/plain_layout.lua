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
local function Press(text)
    local button = Button(text)
    if button then button:OnClick({Left = true}) WaitSeconds(2) end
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
        Press("<LOC _No>")  -- (the tutorial's question)
        if not Button("<LOC map_sel_0000>Game Options") then Press("<LOC _Create>Create") end
        check("the lobby is up", Button("<LOC map_sel_0000>Game Options") ~= nil, true)
        if screen == "gameoptions" then check("Game Options", Press("<LOC map_sel_0000>Game Options"), true) end
    elseif screen == "profile" then
        import("/lua/ui/dialogs/profile.lua").CreateDialog(function() end)
        WaitSeconds(1)
        check("the profile dialog", Button("<LOC PROFILE_0004>Create") ~= nil, true)
    else
        check("Campaign", Press("<LOC _Campaign>"), true)
        Press("<LOC _No>")
        check("the missions' list", Button("<LOC sel_campaign_0015>Select") ~= nil, true)
        if screen == "briefing" then
            check("Select", Press("<LOC sel_campaign_0015>Select"), true)
            check("the briefing", Button("<LOC opbrief_0003>Launch") ~= nil, true)
        elseif screen == "load" then check("Load", Press("<LOC sel_campaign_0014>Load"), true) end
    end
    LOG("TEST done: " .. failed .. " failed")
end)
