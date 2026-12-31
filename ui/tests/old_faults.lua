-- The original's own old faults in its interface scripts, mended for a game without FAF (ui/data/plain/hook; found 2026-12-24
-- by reading the plain game's files): each done as a player does it, or through the game's own function that failed.
-- A launched game with cheats (session_ai_cheats.lua), --files plain; --frames 12000.
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
-- (a part of its own thread, so that a script error ends that part alone)
local function part(what, does, seconds)
    local ended = false
    ForkThread(function() does() ended = true end)
    local last = GetSystemTimeSeconds() + (seconds or 25)
    while not ended and GetSystemTimeSeconds() < last do WaitFrames(1) end
    check(what .. ": to its end", ended, true)
end
local UI = "/lua/ui/game/"
ForkThread(function()
    WaitSeconds(6)
    local me = GetFocusArmy()
    local view = import(UI .. "worldview.lua").viewLeft
    local at = GetArmyAvatars()[1]:GetPosition()
    local function make(bp, dx, dz)
        GetCamera("WorldCamera"):SnapTo({at[1] + dx, at[2], at[3] + (dz or 0)}, nil, 100)
        WaitSeconds(0.3)
        ConExecuteSave("CreateUnit " .. bp .. " " .. me - 1 .. " " .. math.floor(view.Left() + view.Width() / 2) .. " " .. math.floor(view.Top() + view.Height() / 2))
        WaitSeconds(0.5)
    end
    local function all(category)
        UISelectionByCategory(category, false, false, false, false)
        return GetSelectedUnits() or {}
    end
    local Orders, Mode = import(UI .. "orders.lua"), import(UI .. "commandmode.lua")

    part("order button", function()
        SelectUnits(GetArmyAvatars())
        WaitSeconds(0.5)
        local button
        GetFrame(0):ApplyFunction(function(c) if c._order == "RULEUCC_Move" and c.IsChecked then button = c end end)
        check("the Move button is there", button ~= nil, true)
        button:OnClick({Left = true})
        check("it stays lit while the order waits", button:IsChecked(), true)
        button:OnClick({Left = true})
        check("a second click takes the order back", Mode.GetCommandMode()[1], false)
        check("and the light off", button:IsChecked(), false)
    end)

    for i = 1, 2 do make("uel0304", 10 * i, 12) end
    part("attack circle", function()
        check("two artillery", table.getn(all("ARTILLERY TECH3 MOBILE")), 2)
        WaitSeconds(0.3)
        local invalid, _, size = import("/lua/ui/controls/worldview.lua").AttackDecalFunc()
        check("the circle is there for two", not invalid and size[1] > 0, true)
    end)

    make("uel0401", 30)
        local Selection = import(UI .. "selection.lua")
    part("groups", function()
        check("one Fatboy", table.getn(all("EXPERIMENTAL")), 1)
        Selection.AddCurrentSelectionSet("2")
        SelectUnits(nil)
        all("ARTILLERY TECH3 MOBILE")
        Selection.AppendSetToSelection(2)
        WaitSeconds(0.2)
        check("Shift and 2 adds the Fatboy", table.getn(GetSelectedUnits() or {}), 3)
        all("ARTILLERY TECH3 MOBILE")
        Selection.AddCurrentSelectionSet("1")
        WaitSeconds(0.2)
        local groups = import(UI .. "controlgroups.lua").controls.groups
        local below = groups["2"].Top()
        ConExecute("DestroySelectedUnits")
        WaitSeconds(3)
        check("the dead group is gone", groups["1"], nil)
        check("the other one moved up", groups["2"].Top() < below, true)
    end)

    make("ueb0101", -14)
    local Construction = import(UI .. "construction.lua")
    part("build mode", function()
        check("one factory", table.getn(all("FACTORY STRUCTURE")), 1)
        WaitSeconds(0.5)
        check("a key without a template", Construction.HandleBuildModeKey(1), false)
        -- (only a template has a key: one that does nothing stands in for it)
        table.insert(Construction.controls.choices.Items, {BuildKey = 2, Data = {type = 'none'}})
        check("a key with one is taken", Construction.HandleBuildModeKey(2), true)
        table.remove(Construction.controls.choices.Items)
        local was = Construction.controls.extraBtn1:IsChecked()
        Construction.ToggleInfinateMode()
        check("the repeat key turns repeat over", Construction.controls.extraBtn1:IsChecked(), not was)
        local function unit(id, fuel)
            return {GetBlueprint = function() return {BlueprintId = id} end, IsInCategory = function() return true end, GetFuelRatio = function() return fuel end}
        end
        local shown = Construction.FormatData({unit("uea0103", 1), unit("uea0102", .1)}, "selection")
        check("the selection's list has both kinds", table.getn(shown), 2)
        check("the low one last", shown[2].lowFuel, true)
        shown = Construction.FormatData({unit("uea0103", 1), unit("uea0102", 1)}, "selection")
        check("two full kinds: as before", table.getn(shown), 2)
        shown = Construction.FormatData({unit("uea0102", .1)}, "selection")
        check("only a low one: as before", table.getn(shown), 1)
    end)

    make("ueb2108", -30)
    part("missiles' count", function()
        check("one launcher", table.getn(all("TACTICALMISSILEPLATFORM")), 1)
        WaitSeconds(0.5)
        local button
        GetFrame(0):ApplyFunction(function(c) if c._order == "RULEUCC_Tactical" and c.buttonText then button = c end end)
        check("its button has a count", button ~= nil, true)
        local colour
        local gameColour = button.buttonText.SetColor
        button.buttonText.SetColor = function(self, now) colour = now return gameColour(self, now) end
        WaitSeconds(0.5)
        check("none: orange", colour, "ffff7f00")
        local unit = GetSelectedUnits()[1]
        local info = unit:GetMissileInfo()
        info.tacticalSiloStorageCount = 1
        unit.GetMissileInfo = function() return info end  -- (one made, in the time a test has)
        WaitSeconds(0.3)
        unit.GetMissileInfo = nil
        check("one: white", colour, "ffffffff")
    end)

    part("map options", function()
        local MFD = import(UI .. "multifunction.lua")
        local button = MFD.GetButton("mapoptions")
        button:SetCheck(true)
        MFD.CloseMapDialog()
        check("the map options' button is up again", button:IsChecked(), false)
        button:SetCheck(true)
        check("the next click opens the box", button.Dropout and true, true)
        MFD.CloseMapDialog()
        local military = MFD.GetButton("military")
        military:SetCheck(false)
        MFD.PreNIS() MFD.PostNIS()
        check("an overlay switched off stays off after a cinematic", military:IsChecked(), false)
        military:SetCheck(true)
        local on = military:IsChecked()
        MFD.PreNIS() MFD.PostNIS()
        check("one that is on comes back", military:IsChecked(), on)
    end)

    part("minimap", function()
        local Prefs = import("/lua/user/prefs.lua")
        Prefs.SetToCurrentProfile("MiniMap_resource_icons", true)
        local Minimap = import(UI .. "minimap.lua")
        Minimap.CreateMinimap(GetFrame(0))
        WaitSeconds(0.5)
        check("the minimap keeps its resources", Minimap.controls.miniMap:IsResourceRenderingEnabled(), true)
    end)

    part("announcements", function()
        local done = {}
        local Announce = import(UI .. "announcement.lua").CreateAnnouncement
        local goal = import(UI .. "score.lua").controls.time
        for i = 1, 3 do
            local n = i
            Announce("Number " .. n, goal, nil, function() table.insert(done, n) end)
        end
        WaitSeconds(11)
        check("three at once: each had its turn", table.concat({tostring(done[1]), tostring(done[2]), tostring(done[3]), tostring(done[4])}, " "), "1 2 3 nil")

        -- an objective is announced as it is made, before it has its place in the row: the box starts from the middle above
        -- (the values it asked for could not be worked out), and goes back into the objective when that has its place by then
        local late, ended, back = import('/lua/maui/group.lua').Group(GetFrame(0)), false, nil
        late:DisableHitTest()
        Announce("Without a place", late, nil, function() ended = true end)
        local seen, good = 0, 0
        for i = 1, 60 do
            WaitFrames(1)
            GetFrame(0):ApplyFunction(function(c)
                if c.CloseSoundPlayed == nil or not c.time or c.time <= 0 or c.time >= 0.2 then return end
                seen = seen + 1
                local known, left, right = pcall(function() return c.Left(), c.Right() end)
                local middle = GetFrame(0).Width() / 2
                if known and left <= middle + 1 and right >= middle - 1 then good = good + 1 end
            end)
        end
        check("announced before it has its place: the box comes out of the middle, its place known in every picture", seen > 0 and good == seen, true)
        late.Left:Set(40) late.Top:Set(300) late.Width:Set(20) late.Height:Set(20)
        local waited = 0
        while not ended and waited < 6 do
            GetFrame(0):ApplyFunction(function(c)
                if c.CloseSoundPlayed ~= nil and c.time and c.time > 3.5 then back = c.Left() end
            end)
            WaitFrames(1)
            waited = waited + 0.016
        end
        check("it ends", ended, true)
        check("and goes back to the place it got", back ~= nil and back < GetFrame(0).Width() / 2 - 100, true)
        late:Destroy()

        -- what is said, in its order: the texts of the boxes as they come (the largest text of each)
        local Tabs, said, last = import(UI .. "tabs.lua"), {}, nil
        local watching = true
        ForkThread(function()
            while watching do
                local now
                GetFrame(0):ApplyFunction(function(c)
                    if c.CloseSoundPlayed ~= nil then
                        c:ApplyFunction(function(t) if t.GetText and not now then now = t:GetText() end end)
                    end
                end)
                if now and now ~= last and now ~= LOC("<LOC objui_0000>Objective Added") and not string.find(now, "Objective") then table.insert(said, now) end
                last = now
                WaitFrames(1)
            end
        end)
        local function Say(does)
            said, last = {}, nil
            does()
            WaitSeconds(10)
            return table.concat(said, ", ")
        end
        local paused, resumed = LOC("<LOC pause_0002>Game Paused"), LOC("<LOC pause_0001>Game Resumed")
        check("paused four times quickly: the first and the last are said", Say(function()
            for i = 1, 4 do Tabs.OnPause(math.mod(i, 2) == 1, nil, 3, true) WaitSeconds(0.1) end
        end), paused .. ", " .. resumed)
        check("paused, resumed, paused at once: said once", Say(function()
            for i = 1, 3 do Tabs.OnPause(math.mod(i, 2) == 1, nil, 3, true) WaitSeconds(0.1) end
        end), paused)
        check("the player's own result goes before the others'", Say(function()
            Announce("One", goal) Announce("Two", goal) Announce("Three", goal)
            Tabs.TabAnnouncement("main", "Mine")
        end), "Mine, One, Two, Three")
        local gone = import("/lua/maui/group.lua").Group(GetFrame(0))
        for side, at in {Left = 300, Top = 300, Width = 20, Height = 20} do gone[side]:Set(at) end
        check("without a place, and with one that goes away: both said", Say(function()
            Announce("Nowhere", nil)
            Announce("Gone", gone, nil, function() error("a test's own error") end)
            Announce("After", goal)
            ForkThread(function() WaitSeconds(2.5) gone:Destroy() end)
        end), "Nowhere, Gone, After")
        watching = false

        -- an objective's icon that gets its place only after a film scene: the box goes to it once it is there
        local late, first, final = import("/lua/maui/group.lua").Group(GetFrame(0)), nil, nil
        check("(the icon has no place yet)", (pcall(late.Top)), false)
        Announce("Late", late)
        for i = 1, 2000 do
            local box
            GetFrame(0):ApplyFunction(function(c) if c.CloseSoundPlayed ~= nil then box = c end end)
            if box then
                first = first or box.time
                final = box.Top()
                if box.time > 1.5 and not late.placed then
                    late.placed = true
                    for side, at in {Left = 300, Top = 900, Width = 20, Height = 20} do late[side]:Set(at) end
                end
            elseif first then
                break
            end
            WaitFrames(1)
        end
        check("a goal placed late: the box ends at its place", final ~= nil and final > 600 and final <= 900, true)
        late:Destroy()
    end, 80)

    part("score arrow", function()
        local Score = import(UI .. "score.lua")
        local arrow = Score.controls.collapseArrow
        Score.controls.bg:Hide()
        arrow:Show()
        Score.Contract()
        check("the arrow goes with the interface", arrow:IsHidden(), true)
        Score.Expand()
        check("and comes back", arrow:IsHidden(), false)
        Score.controls.bg:Show()
        Score.Contract()
        Score.Expand()
        check("an open panel: both back", Score.controls.bg:IsHidden() or arrow:IsHidden(), false)
    end)

    part("alliances of others", function()
        local Diplomacy = import(UI .. "diplomacy.lua")
        local said, was = {}, Diplomacy.Announce
        Diplomacy.Announce = function(text) table.insert(said, text) end
        Diplomacy.AnnouncementHandler({{Action = "accept", From = 1, To = 2}, {Action = "break", From = 1, To = 2}})
        Diplomacy.Announce = was
        check("both are told", table.getn(said), 2)
        LOG("TEST note " .. tostring(said[1]) .. " | " .. tostring(said[2]))
    end)

    part("window", function()
        local frame = GetFrame(0)
        import("/lua/user/prefs.lua").SetToCurrentProfile("old_faults_window", {top = 500, left = 900, bottom = 500 + frame.Height() + 300, right = 900 + frame.Width() + 300})
        local window = import("/lua/maui/window.lua").Window(frame, "Test", false, false, false, false, false, "old_faults_window")
        check("a larger screen's window has its title here", window.Top() >= frame.Top() and window.Left() >= frame.Left(), true)
        window:Destroy()
        -- windows that get their place only after they are made
        local Chat = import(UI .. "chat.lua")
        Chat.CreateConfigWindow()
        check("the chat's options open", Chat.GUI.config and not IsDestroyed(Chat.GUI.config) and Chat.GUI.config.Width() > 100, true)
        Chat.CloseChatConfig()
        local before = 0
        local function Titled() local n = 0 frame:ApplyFunction(function(c) if c.GetText and c:GetText() == LOC("<LOC console_0000>Console Config") then n = n + 1 end end) return n end
        import("/lua/ui/dialogs/console.lua").ConfigWindow(frame)
        check("and the console's", Titled(), 1)
    end)

    part("idle tabs", function()
        SelectUnits(nil)
        local Avatars = import(UI .. "avatars.lua")
        WaitSeconds(1)
        check("the idle factory's tab is there", Avatars.controls.idleFactories and true, true)
        local list = Avatars.CreateIdleFactoryList(Avatars.controls.idleFactories, all("FACTORY STRUCTURE"))
        local function held()
            local n = 0
            for _, icons in list.icons do for _, icon in icons do if icon.units then n = n + 1 end end end
            return n
        end
        check("its list holds the factory", held(), 1)
        list:Update({})
        check("no idle one: a click selects none", held(), 0)
        list:Destroy()
        ConExecute("SetFocusArmy -1")
        WaitSeconds(1.5)
        check("an observer now", GetFocusArmy(), -1)
        check("the idle tabs are gone", Avatars.controls.idleFactories or Avatars.controls.idleEngineers or false, false)
    end)

    part("objectives", function()
        local Objectives = import(UI .. "objectives2.lua")
        if not Objectives.controls.bg then Objectives.CreateUI(GetFrame(0)) end  -- (a campaign's only)
        local function one(tag) return {tag = tag, type = "primary", title = tag, description = tag, targets = {}, complete = "incomplete"} end
        Objectives.AddObjectives({units = one("units"), place = one("place")})
        local updates = {}
        for i = 1, 3 do table.insert(updates, {tag = "units", updateField = "target", updateData = {Type = "Position", TargetTag = i, Value = {100 * i, 0, 100 * i}}}) end
        table.insert(updates, {tag = "place", updateField = "target", updateData = {Type = "Area", TargetTag = 1, Value = Rect(300, 100, 360, 160)}})
        Objectives.UpdateObjectivesTable(updates)
        local function click(tag)
            Objectives.controls.objItems[tag]:HandleEvent({Type = "ButtonPress", Modifiers = {Left = true}})
            WaitSeconds(1.5)
            local focus = GetCamera("WorldCamera"):SaveSettings().Focus
            return math.floor(focus[1] / 10 + 0.5) * 10 .. " " .. math.floor(focus[3] / 10 + 0.5) * 10
        end
        check("three places: the first", click("units"), "100 100")
        check("the second", click("units"), "200 200")
        check("the third", click("units"), "300 300")
        check("the first again", click("units"), "100 100")
        check("an area", click("place"), "330 130")
    end)

    part("a mission lost after it was won", function()
        local Campaign = import("/lua/ui/campaign/campaignmanager.lua")
        local function ends(won) Campaign.OperationVictory({success = won, opKey = "X1CA_001", campaignID = "uef", difficulty = 2, allPrimary = won, allSecondary = won}, true) end
        ends(false)
        check("lost: not won", Campaign.IsOperationFinished("uef", "X1CA_001", 2), false)
        ends(true)
        ends(false)
        check("won, then lost: won", Campaign.IsOperationFinished("uef", "X1CA_001", 2), true)
    end)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
