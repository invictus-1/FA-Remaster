-- A factory's queue through the construction panel itself, as an outside report has it (2026-12-24, without FAF): 15
-- units asked for by clicks all come, one after another; an upgrade queued offers the next stage's units and the next
-- upgrade behind it, and all of it is made. The panel's own click handler with its own buttons' data.
-- A launched game with cheats (session_ai_cheats.lua), with --files plain and with FAF; --frames 60000.
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function all(bp)
    UISelectionByCategory("ALLUNITS", false, false, false, false)
    local found = {}
    for _, u in GetSelectedUnits() or {} do
        if u:GetBlueprint().BlueprintId == bp then table.insert(found, u) end
    end
    SelectUnits(nil)
    return found
end
ForkThread(function()
    WaitSeconds(6)
    local army = GetFocusArmy()
    local p = GetArmyAvatars()[1]:GetPosition()
    local size = SessionGetScenarioInfo().size
    local sx, sz = p[1] > size[1] / 2 and -1 or 1, p[3] > size[2] / 2 and -1 or 1
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    GetCamera("WorldCamera"):SnapTo({p[1] + sx * 34, p[2], p[3] + sz * 44}, nil, 160)
    WaitSeconds(0.5)
    -- (the console's CreateUnit at a place on the screen: there without FAF too)
    local function spawn(bp, dx, dz)
        local s = view:Project({p[1] + sx * dx, p[2], p[3] + sz * dz})
        ConExecuteSave("CreateUnit " .. bp .. " " .. (army - 1) .. " " .. math.floor(s.x + view.Left()) .. " " .. math.floor(s.y + view.Top()))
    end
    -- (income enough that no stage waits for it)
    for i = 0, 3 do spawn("ueb1303", 30 + i * 4, 50) spawn("ueb1301", 30 + i * 10, 62) end
    spawn("ueb0101", 14, 34)
    spawn("ueb0101", 34, 34)
    spawn("ueb0101", 54, 34)
    spawn("ueb0101", 14, 48)
    for i = 0, 7 do spawn("uel0301", 12 + i * 4, 20) end  -- (help for the upgrades: the enemy comes after nine minutes)
    WaitSeconds(3)
    local made = all("ueb0101")
    check("four factories", table.getn(made), 4)
    local one, two, three, four = made[1], made[2], made[3], made[4]
    local panel = import("/lua/ui/game/construction.lua")
    -- the choices the panel shows on all its stages' pages, and a click on one
    local function offered(id)
        local _, _, set = GetUnitCommandData(GetSelectedUnits() or {})
        for _, bp in EntityCategoryGetUnitList(set) do if bp == id then return true end end
        return false
    end
    local function click(id, mods)
        mods = mods or {}
        mods.Left = true
        panel.OnClickHandler({Data = {type = 'item', id = id}}, mods)
        WaitSeconds(0.3)
    end
    local function queue(u)
        local s = ""
        for _, q in SetCurrentFactoryForQueueDisplay(u) or {} do s = s .. q.id .. "x" .. q.count .. " " end
        return s
    end
    SelectUnits({one})
    WaitSeconds(0.5)
    for i = 1, 3 do click("uel0201", {Shift = true}) end
    check("three clicks with Shift: 15 in the queue", queue(one), "uel0201x15 ")

    SelectUnits({two})
    WaitSeconds(0.5)
    check("a T1 factory offers its upgrade", offered("ueb0201"), true)
    check("and no T2 tank yet", offered("uel0202"), false)
    click("ueb0201")
    check("the upgrade asked for: the T2 tank is offered", offered("uel0202"), true)
    check("and the next upgrade", offered("ueb0301"), true)
    check("and not the same one again", offered("ueb0201"), false)
    click("uel0202")
    click("uel0202")
    click("ueb0301")
    check("the next upgrade asked for: the T3 bot is offered", offered("uel0303"), true)
    click("uel0303", {Shift = true})
    LOG("TEST note the queue: " .. queue(two))
    check("all of it is in the queue", queue(two), "ueb0201x1 uel0202x2 ueb0301x1 uel0303x5 ")
    -- less and more on an entry of single orders, two at once in one tick (the original's: one order each)
    DecreaseBuildCountInQueue(4, 1)
    DecreaseBuildCountInQueue(4, 1)
    WaitSeconds(0.5)
    check("two taken away, one after the other", queue(two), "ueb0201x1 uel0202x2 ueb0301x1 uel0303x3 ")
    IncreaseBuildCountInQueue(4, 2)
    WaitSeconds(0.5)
    check("two more", queue(two), "ueb0201x1 uel0202x2 ueb0301x1 uel0303x5 ")
    IncreaseBuildCountInQueue(2, 2)  -- (in the middle: before the second upgrade)
    WaitSeconds(0.5)
    check("two more tanks in their place", queue(two), "ueb0201x1 uel0202x4 ueb0301x1 uel0303x5 ")
    -- one click for two factories: each builds them all
    SelectUnits({three, four})
    WaitSeconds(0.5)
    click("uel0106", {Shift = true})
    check("one Shift click, two factories: five for the first", queue(three), "uel0106x5 ")
    check("and five for the second", queue(four), "uel0106x5 ")
    SelectUnits({four})
    DecreaseBuildCountInQueue(1, 2)
    WaitSeconds(0.5)
    check("two fewer in the second", queue(four), "uel0106x3 ")
    check("the first keeps its five", queue(three), "uel0106x5 ")
    ClearCurrentFactoryForQueueDisplay()
    SelectUnits(all("uel0301"))
    local at = view:Project(two:GetPosition())
    local x, y = math.floor(at.x + view.Left()), math.floor(at.y + view.Top())
    moho64ui_MouseMove(x, y)
    WaitSeconds(0.3)
    moho64ui_MouseButton("Right", true, x, y)
    moho64ui_MouseButton("Right", false, x, y)
    WaitSeconds(0.3)
    SelectUnits(nil)

    SetGameSpeed(10)
    local waited, tanks, bots, t2, bots1, shown = 0, 0, 0, 0, 0, ""
    while waited < 600 and (tanks < 15 or bots < 5 or bots1 < 8 or t2 < 4) do
        WaitSeconds(2)
        waited = waited + 2
        tanks, t2 = math.max(tanks, table.getn(all("uel0201"))), math.max(t2, table.getn(all("uel0202")))
        bots = math.max(bots, table.getn(all("uel0303")))
        bots1 = math.max(bots1, table.getn(all("uel0106")))
        local s = tanks .. " T1 tanks, " .. t2 .. " T2 tanks, " .. bots .. " T3 bots"
        if s ~= shown then LOG("TEST note tick " .. GameTick() .. ": " .. s) shown = s end
    end
    check("the 15 T1 tanks came", tanks, 15)
    check("the 4 T2 tanks", t2, 4)
    check("and the 5 T3 bots", bots, 5)
    check("5 and 3 T1 bots from the two factories of one click", bots1, 8)
    check("the factory is a T3 factory now", table.getn(all("ueb0301")), 1)
    -- the panels' pictures read ahead (gamemain.lua; found as the screen was made, asked again here: a script error would say so)
    check("the pictures of the panels, the orders and the faction's icons are found", import("/lua/ui/game/gamemain.lua").RemasterPanelPicturesAhead() > 200, true)
    LOG("TEST done: " .. failed .. " failed")
    ConExecute("exit")
end)
