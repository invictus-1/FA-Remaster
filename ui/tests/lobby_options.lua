-- One value of one lobby option at a time, in a launched game with the game's own files and scripts (--files plain): does
-- the game do what the lobby promises? suite/plain_options.sh writes the session (the player and one "AI: Easy" on
-- Seton's Clutch) and names the value: -- /opt <option> <value>. Without FAF only. The simulation runs fast while the test waits.
local opt = GetCommandLineArg("/opt", 2) or {}
local option, value = opt[1], opt[2]
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function note(what, v) LOG("TEST note " .. what .. ": " .. tostring(v)) end
local scores, ended, results = nil, 0, {}

ForkThread(function()
    WaitSeconds(6)
    local me = GetFocusArmy()
    local armies = GetArmiesTable().armiesTable
    local ai, civilian
    for i, a in armies do
        if a.civilian then if a.name ~= "NEUTRAL_CIVILIAN" then civilian = i end elseif i ~= me then ai = i end
    end
    local Score = import("/lua/ui/game/score.lua")
    local Accum = import("/lua/ui/game/scoreaccum.lua")
    local update = Accum.UpdateScoreData
    Accum.UpdateScoreData = function(new) scores = new return update(new) end
    local Results = import("/lua/ui/game/gameresult.lua")
    local result = Results.DoGameResult
    Results.DoGameResult = function(army, text) table.insert(results, army .. " " .. text) return result(army, text) end
    local Main = import("/lua/ui/uimain.lua")
    local over = Main.NoteGameOver
    Main.NoteGameOver = function() ended = ended + 1 return over() end
    local options = SessionGetScenarioInfo().Options
    check("the option arrived", tostring(options[option]), value)

    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local function place(name)
        local env = {}
        doscript("/lua/dataInit.lua", env)
        doscript(SessionGetScenarioInfo().save, env)
        return env.Scenario.MasterChain["_MASTERCHAIN_"].Markers[name].position
    end
    local function under(at)  -- the unit the pointer finds there
        GetCamera("WorldCamera"):SnapTo(at, nil, 60)
        WaitSeconds(0.5)
        local found
        for dx = -2, 2 do
            for dy = -2, 2 do
                local s = view:Project(at)
                moho64ui_MouseMove(math.floor(s.x + view.Left()) + dx * 8, math.floor(s.y + view.Top()) + dy * 8)
                WaitSeconds(0)
                WaitSeconds(0)
                local info = GetRolloverInfo()
                if info and info.blueprintId and info.blueprintId ~= "unknown" then found = info.blueprintId end
            end
        end
        return found
    end
    local function look(army)  -- (cheats: the watched army is changed)
        ConExecute("SetFocusArmy " .. army - 1)
        for i = 1, 200 do
            if GetFocusArmy() == army then break end
            WaitSeconds(0)
        end
        WaitSeconds(0.3)
    end
    local function count(category)
        UISelectionByCategory(category, false, false, false, false)
        local list = GetSelectedUnits() or {}
        SelectUnits(nil)
        return table.getn(list)
    end
    local function destroy(category)
        UISelectionByCategory(category, false, false, false, false)
        if GetSelectedUnits() then ConExecute("DestroySelectedUnits") end
        WaitSeconds(0.4)
        SelectUnits(nil)
    end
    local function create(bp, army, dx)
        local at = GetArmyAvatars()[1]:GetPosition()
        GetCamera("WorldCamera"):SnapTo({at[1] + dx, at[2], at[3]}, nil, 100)
        WaitSeconds(0.3)
        ConExecuteSave("CreateUnit " .. bp .. " " .. army - 1 .. " " .. math.floor(view.Left() + view.Width() / 2) .. " " .. math.floor(view.Top() + view.Height() / 2))
        WaitSeconds(0.5)
    end
    local start = SessionGetScenarioInfo().Configurations.standard.teams[1].armies[ai]
    note("me, the computer, the civilians", me .. " " .. tostring(ai) .. " " .. tostring(civilian) .. " at " .. tostring(start))

    if option == "UnitCap" then
        WaitSeconds(6)
        check("scores come", scores ~= nil and scores[me] ~= nil, true)
        if scores then
            check("my cap", scores[me].general.currentcap.count, tonumber(value))
            check("the computer's cap", scores[ai].general.currentcap.count, tonumber(value))
        end
        if value == "250" then  -- (to its brim: no unit more is begun)
            local at = GetArmyAvatars()[1]:GetPosition()
            create("ueb0101", me, 30)
            create("ueb1301", me, -30)
            create("ueb1105", me, 0)
            for i = 1, 260 do create("uel0201", me, 14 + math.mod(i, 12) * 2) end
            WaitSeconds(6)
            note("units now", scores[me].general.currentunits.count)
            UISelectionByCategory("FACTORY", false, false, false, false)
            local factory = GetSelectedUnits()
            check("a factory", factory ~= nil, true)
            if factory then
                IssueBlueprintCommand("UNITCOMMAND_BuildFactory", "uel0201", 3)
                local before = scores[me].general.currentunits.count
                WaitSeconds(40)
                note("units after three tanks were ordered", scores[me].general.currentunits.count)
                check("none above the cap", scores[me].general.currentunits.count <= math.max(before, 250), true)
            end
        end
    elseif option == "FogOfWar" then
        local seen = under(place(start))
        check("the computer's commander is seen", seen ~= nil, value == "none")
        note("seen there", seen)
    elseif option == "GameSpeed" then
        check("the speed at the start", GetGameSpeed(), value == "fast" and 4 or 0)
        Main.IncreaseGameSpeed()
        WaitSeconds(0.5)
        Main.IncreaseGameSpeed()
        WaitSeconds(0.5)
        check("after two keys for faster", GetGameSpeed(), value == "fast" and 4 or value == "adjustable" and 2 or 0)
        Main.DecreaseGameSpeed()
        WaitSeconds(0.5)
        check("after one for slower", GetGameSpeed(), value == "fast" and 4 or value == "adjustable" and 1 or 0)
        ConExecute("WLD_GameSpeed 5")
        WaitSeconds(0.5)
        check("by the slider", GetGameSpeed(), value == "fast" and 4 or value == "adjustable" and 5 or 0)
        ConExecute("WLD_ResetSimRate")
        WaitSeconds(0.5)
        note("after the reset key", GetGameSpeed())
    elseif option == "CheatsEnabled" then
        local before = count("MOBILE LAND")
        create("uel0201", me, 14)
        WaitSeconds(1)
        check("a unit by the console", count("MOBILE LAND") - before, value == "true" and 1 or 0)
        look(ai)
        check("another army looked through", GetFocusArmy() == ai, value == "true")
    elseif option == "CivilianAlliance" then
        check("civilians in the game", civilian ~= nil, true)
        if civilian then
            check("enemies", IsEnemy(me, civilian), value ~= "neutral")  -- (the game's own rule: "removed" is enemies without units)
            check("neutral", IsNeutral(me, civilian), value == "neutral")
            note("allies", IsAlly(me, civilian))
            ConExecute("SetFocusArmy " .. civilian - 1)
            WaitSeconds(1)
            local n = GetFocusArmy() == civilian and count("ALLUNITS")
            check("their units stand there", n and n > 0, value ~= "removed")
            note("how many", n)
        end
    elseif option == "PrebuiltUnits" then
        local n = count("ALLUNITS")
        note("my units", n)
        check("more than the commander", n > 1, value == "On")
        look(ai)
        n = count("STRUCTURE")
        note("the computer's buildings", n)
        if value == "On" then check("the computer has some too", n > 0, true) end
    elseif option == "NoRushOption" then
        local label = Score.controls.time:GetText()
        note("the clock's text", label)
        check("the clock counts down", string.find(label, value == "Off" and "^00:00:" or string.format("^00:%02d:", tonumber(value) - 1)) ~= nil, true)
        SelectUnits(GetArmyAvatars())
        local at = GetArmyAvatars()[1]:GetPosition()
        local size = SessionGetScenarioInfo().size
        local far = {size[1] / 2, 0, size[2] / 2}
        local function send()
            moho64ui_SentMessages()
            GetCamera("WorldCamera"):SnapTo(far, nil, 60)
            WaitSeconds(0.5)
            local x, y = math.floor(view.Left() + view.Width() / 2), math.floor(view.Top() + view.Height() / 2)
            moho64ui_MouseMove(x, y)
            moho64ui_MouseButton("Right", true, x, y)
            moho64ui_MouseButton("Right", false, x, y)
            WaitSeconds(0.5)
            for _, m in moho64ui_SentMessages() do
                if m.type == 12 then return true end
            end
            return false
        end
        check("an order beyond the ring is given", send(), true)
        local wait = value == "5" and 330 or 60
        WaitSeconds(wait)
        local now = GetArmyAvatars()[1]:GetPosition()
        local gone = math.sqrt((now[1] - at[1]) * (now[1] - at[1]) + (now[3] - at[3]) * (now[3] - at[3]))
        note("the commander went", gone)
        note("the map's ring", SessionGetScenarioInfo().norushradius)
        if value == "Off" then
            check("he left", gone > 60, true)
        else
            check("he stays within the ring", gone <= (SessionGetScenarioInfo().norushradius or 100) * 2 + 5, true)
            if value == "5" then
                note("the clock's text after it", Score.controls.time:GetText())
                SelectUnits(GetArmyAvatars())
                send()
                WaitSeconds(60)
                local later = GetArmyAvatars()[1]:GetPosition()
                local more = math.sqrt((later[1] - now[1]) * (later[1] - now[1]) + (later[3] - now[3]) * (later[3] - now[3]))
                check("after the five minutes he goes on", more > 40, true)
            end
        end
    elseif option == "Victory" then
        -- (the computer gets a tank and a factory; then what the condition counts goes, last the tank)
        look(ai)
        create("ueb0101", ai, 24)
        create("uel0201", ai, 12)
        check("the computer has them", count("STRUCTURE") >= 1 and count("MOBILE LAND") >= 2, true)
        destroy("COMMAND")
        local function wait(seconds, category)
            for i = 1, seconds do
                if ended > 0 then return end
                if category and GetFocusArmy() == ai then
                    destroy(category)
                end
                WaitSeconds(1)
            end
        end
        wait(25)
        check("over without its commander", ended > 0, value == "demoralization")
        if value ~= "demoralization" then
            wait(25, "STRUCTURE, ENGINEER")
            wait(6, "ENGINEER")
            check("over without buildings and engineers", ended > 0, value == "domination")
        end
        if value == "eradication" or value == "sandbox" then
            wait(30, "ALLUNITS")
            check("over without a unit", ended > 0, value == "eradication")
        end
        for _, r in results do note("result", r) end
        note("the end said", ended)
        if value ~= "sandbox" then
            WaitSeconds(2)
            check("the end is said once", ended, 1)
            local won = false
            for _, r in results do if string.find(r, "^" .. me .. " victory") then won = true end end
            check("the victory is mine", won, true)
        end
    elseif option == "TeamLock" then
        local Diplomacy = import("/lua/ui/game/diplomacy.lua")
        local parent = import("/lua/maui/group.lua").Group(GetFrame(0))
        parent.Width:Set(400)
        parent.Height:Set(600)
        import("/lua/maui/layouthelpers.lua").AtCenterIn(parent, GetFrame(0))
        Diplomacy.CreateContent(parent)
        WaitSeconds(0.5)
        local texts = {}
        parent:ApplyFunction(function(c)
            if c.GetText and c:GetText() ~= "" then table.insert(texts, c:GetText()) end
            if c.label and c.label.GetText then table.insert(texts, c.label:GetText()) end
        end)
        note("the window", table.concat(texts, " | "))
    end
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
