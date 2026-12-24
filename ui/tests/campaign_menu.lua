-- The campaign's own menus (with FAF and without), by their buttons: the first visit's film into the first briefing, Back,
-- the list of missions and films, every mission's briefing once all are won, every film started and left by Escape, Load.
--   moho64ui --files plain --stage frontend --no-world --lua ui/tests/campaign_menu.lua --frames 30000
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local function Walk(does)
    GetFrame(0):ApplyFunction(function(c) if not IsDestroyed(c) then does(c) end end)
end
local function Button(text)
    local found
    Walk(function(c)
        if c.label and c.OnClick and c.label.GetText and c.label:GetText() == LOC(text) and not c:IsHidden() then found = c end
    end)
    return found
end
local function Press(text)
    local button = Button(text)
    if button then button:OnClick({Left = true}) end
    return button ~= nil
end
local function Until(does, seconds)
    local last = GetSystemTimeSeconds() + (seconds or 10)
    while GetSystemTimeSeconds() < last do
        local got = does()
        if got then return got end
        WaitFrames(2)
    end
    return false
end
local function Shown(text)
    local found = false
    Walk(function(c) if c.GetText and not c.GetItemCount and c:GetText() == LOC(text) then found = true end end)
    return found
end
local BACK, SELECT, PLAY, LAUNCH, HEAD = "<LOC sel_campaign_0012>Back", "<LOC sel_campaign_0015>Select", "<LOC sel_campaign_0016>Play Movie",
    "<LOC opbrief_0003>Launch", "<LOC sel_campaign_0018>Select Operation"
local function Entries()  -- (the list's rows: title, event)
    local rows = {}
    Walk(function(c) if c.highlightBox and c.SetCheck then table.insert(rows, c) end end)
    table.sort(rows, function(a, b) return a.Top() < b.Top() end)
    return rows
end
ForkThread(function()
    WaitSeconds(4)  -- (the menu is folded out)
    local Prefs = import("/lua/user/prefs.lua")
    if not Prefs.ProfilesExist() then Prefs.CreateProfile("Tester") end
    Prefs.SetToCurrentProfile("ViewedTimeline", nil)
    local Select = import("/lua/ui/campaign/selectcampaign.lua")
    local function Movies()
        local n = 0
        Walk(function(c) if c.IsLoaded and c.GetNumFrames and c.soundsStarted then n = n + 1 end end)
        return n
    end
    check("the menu's Campaign", Press("<LOC _Campaign>"), true)
    if Until(function() return Button("<LOC _No>") end, 3) then
        LOG("TEST note the tutorial's question")
        Press("<LOC _No>")
    end
    check("the menu is gone, the first visit's film runs", Until(function() return not Button("<LOC _Campaign>") and Movies() > 0 end), true)
    WaitSeconds(1)
    moho64ui_Key(27)
    check("the first visit's film ends in the first briefing", Until(function() return Button(LAUNCH) end) and true, true)
    WaitSeconds(0.5)
    check("Back", Press("<LOC opbrief_0002>Back"), true)
    check("the list of missions", Until(function() return Shown(HEAD) end), true)
    local rows = Entries()
    LOG("TEST note " .. table.getn(rows) .. " rows")
    local won = {}
    for _, side in {"uef", "aeon", "cybran"} do
        won[side] = {}
        for i = 1, 6 do won[side]["X1CA_00" .. i] = {{allPrimary = true, allSecondary = true}, {allPrimary = true, allSecondary = true}, {allPrimary = true, allSecondary = true}} end
    end
    Prefs.SetToCurrentProfile("campaign", won)
    Press(BACK)
    check("Back to the main menu", Until(function() return Button("<LOC _Campaign>") end) and true, true)
    WaitSeconds(4)
    Press("<LOC _Campaign>")
    if Until(function() return Button("<LOC _No>") end, 3) then Press("<LOC _No>") end
    check("the list again, no film", Until(function() return Shown(HEAD) end), true)
    local n = table.getn(Entries())
    for i = 1, n do
        local row = Entries()[i]
        local at = i
        row:HandleEvent({Type = "ButtonPress", Modifiers = {Left = true}})
        WaitFrames(3)
        if Button(SELECT) then
            Press(SELECT)
            check("row " .. at .. ": a mission's briefing", Until(function() return Button(LAUNCH) end) and true, true)
            WaitSeconds(0.3)
            Press("<LOC opbrief_0002>Back")
        elseif Button(PLAY) then
            Press(PLAY)
            WaitSeconds(1.5)
            local chooser = Shown("<LOC sel_campaign_0025>Choose Your Faction")
            LOG("TEST note row " .. at .. ": a film" .. (chooser and ", by faction" or ""))
            if chooser then
                local button
                Walk(function(c) if c.faction == "uef" and c.cue then button = c end end)
                button:OnClick({Left = true})
                WaitSeconds(1.5)
            end
            check("row " .. at .. ": the film covers the list", Shown(HEAD), false)
            moho64ui_Key(27)
        else
            LOG("TEST note row " .. at .. ": the tutorial, " .. tostring(Button("<LOC sel_campaign_0017>Launch Tutorial") ~= nil))
        end
        check("row " .. at .. ": back at the list", Until(function() return Shown(HEAD) end), true)
        WaitSeconds(0.2)
    end
    -- a player whose films are gone: the list all the same, no black screen
    local found, films = DiskGetFileInfo, Movies()
    rawset(_G, "DiskGetFileInfo", function(file) if file == "/movies/timeline.sfd" then return false end return found(file) end)
    Select.TimelineFMV(true)
    rawset(_G, "DiskGetFileInfo", found)
    WaitSeconds(0.3)
    check("the film's file is not there: the list at once", Movies() == 2 * films and Shown(HEAD), true)  -- (a second list over the first, each with its moving background)
    check("Load opens", Press("<LOC sel_campaign_0014>Load"), true)
    WaitSeconds(0.5)
    check("and is left", Press("<LOC _Cancel>") or Press("<LOC uisaveload_0002>Cancel"), true)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
