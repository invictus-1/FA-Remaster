-- The diplomacy window on the plain game: allies and enemies listed, the two switches, an alliance broken by its button and
-- told, giving to an ally (its stores emptied first: with "share resources" a full ally's surplus comes back), the news of others, the window made anew while it is open.
--   moho64ui --files plain --stage setup --no-world --session <a human, a computer ally, two enemies; TeamLock unlocked> --game-lua ...
if not rawget(_G, "GetFrame") then  -- (run by the simulation's state, below)
    local brain = GetArmyBrain(2)
    brain:TakeResource("MASS", brain:GetEconomyStored("MASS"))
    return
end
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
ForkThread(function()
    WaitSeconds(5)
    local Diplomacy, Tabs = import("/lua/ui/game/diplomacy.lua"), import("/lua/ui/game/tabs.lua")
    check("allied with the second", IsAlly(1, 2), true)
    check("not with the third", IsAlly(1, 3), false)
    Tabs.ToggleTab("diplomacy")
    WaitSeconds(2)
    local function Entries()
        local list = {}
        GetFrame(0):ApplyFunction(function(c) if c.Data and c.factionIcon and c.typeIcon then list[c.Data.armyIndex] = c end end)
        return list
    end
    local list = Entries()
    check("three others", list[2] and list[3] and list[4] and table.getsize(list), 3)
    if list[2] then
        check("the ally can be left", list[2].breakBtn ~= nil, true)
        list[2].name:SetText(list[2].name:GetText())
        local switches = {}
        GetFrame(0):ApplyFunction(function(c) if c.srCheck then switches.share = c.srCheck switches.victory = c.avCheck end end)
        for name, switch in switches do
            local was = switch:IsChecked()
            switch:SetCheck(not was)
            WaitSeconds(0.3)
            switch:SetCheck(was)
        end
        ExecLuaInSim("dofile", "ui/tests/plain_diplomacy.lua")
        WaitSeconds(0.2)
        local before = GetEconomyTotals().stored.MASS
        SimCallback({Func = "GiveResourcesToPlayer", Args = {From = 1, To = 2, Mass = 0.5, Energy = 0}})
        WaitSeconds(0.3)
        LOG("TEST note mass " .. before .. " -> " .. GetEconomyTotals().stored.MASS .. " of " .. GetEconomyTotals().maxStorage.MASS)
        check("half of the mass is given", GetEconomyTotals().stored.MASS < before * 0.7, true)
        SelectUnits(GetArmyAvatars())
        SimCallback({Func = "GiveUnitsToPlayer", Args = {From = 1, To = 2}}, true)
        WaitSeconds(1)
        LOG("TEST note the commander stays mine: " .. tostring(table.getn(GetArmyAvatars() or {})))
        list[2].breakBtn:OnClick({Left = true})
        WaitSeconds(3)
        check("the alliance is broken", IsAlly(1, 2), false)
        list = Entries()
        check("and still three in the window", table.getsize(list), 3)
        check("an AI enemy has no offer", list[2] and list[2].offerBtn, nil)
    end
    Diplomacy.ActionHandler({{Action = "offer", From = 3, To = 1}, {Action = "offer", From = 4, To = 1}})
    WaitSeconds(0.5)
    local function Button(text)
        local found
        GetFrame(0):ApplyFunction(function(c) if c.label and c.OnClick and c.label.GetText and c.label:GetText() == LOC(text) and not c:IsHidden() then found = c end end)
        return found
    end
    for i = 1, 2 do
        check("offer " .. i .. " asks", Button("<LOC _Never>") ~= nil, true)
        if Button("<LOC _Reject>") then Button("<LOC _Reject>"):OnClick({Left = true}) end
        WaitSeconds(0.5)
    end
    check("no question left", Button("<LOC _Never>"), nil)
    Diplomacy.ActionHandler({{Action = "accept", From = 3, To = 1}, {Action = "reject", From = 3, To = 1}, {Action = "never", From = 3, To = 1}, {Action = "break", From = 3, To = 1}})
    WaitSeconds(1)
    Tabs.ToggleTab("diplomacy")
    WaitSeconds(2)
    check("closed", table.getsize(Entries()), 0)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
