-- More and less on a factory queue's entries: behind an upgrade, a unit the factory cannot build yet gets single orders
-- (a raised count would be lost with the upgrade), every other entry the original's raised count; less takes both away,
-- one and five at a time; with repeat build the single orders come round again after the upgrade.
--   moho64ui [--files plain] --stage setup --session session_ai_cheats.lua --seed 7 --game-lua ui/tests/queue_counts.lua --frames 60000
local ISSUE, MORE, LESS = 12, 14, 15  -- (the stream's messages: IssueCommand, IncreaseCommandCount, DecreaseCommandCount)
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local function all(bp)
    UISelectionByCategory("ALLUNITS", false, false, false, false)
    local found = {}
    for _, u in GetSelectedUnits() or {} do if u:GetBlueprint().BlueprintId == bp then table.insert(found, u) end end
    SelectUnits(nil)
    return found
end
ForkThread(function()
    WaitSeconds(6)
    local army, p, size = GetFocusArmy(), GetArmyAvatars()[1]:GetPosition(), SessionGetScenarioInfo().size
    local sx, sz = p[1] > size[1] / 2 and -1 or 1, p[3] > size[2] / 2 and -1 or 1
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    GetCamera("WorldCamera"):SnapTo({p[1] + sx * 34, p[2], p[3] + sz * 44}, nil, 160)
    WaitSeconds(0.5)
    local function spawn(bp, dx, dz)
        local s = view:Project({p[1] + sx * dx, p[2], p[3] + sz * dz})
        ConExecuteSave("CreateUnit " .. bp .. " " .. (army - 1) .. " " .. math.floor(s.x + view.Left()) .. " " .. math.floor(s.y + view.Top()))
    end
    for i = 0, 3 do spawn("ueb1303", 30 + i * 4, 50) spawn("ueb1301", 30 + i * 10, 62) end
    spawn("ueb0101", 14, 34)
    spawn("ueb0101", 34, 34)
    for i = 0, 7 do spawn("uel0301", 12 + i * 4, 20) end
    WaitSeconds(3)
    local f, other = all("ueb0101")[1], all("ueb0101")[2]
    local function queue()
        local s = ""
        for _, q in SetCurrentFactoryForQueueDisplay(f) or {} do s = s .. q.id .. "x" .. q.count .. " " end
        return s
    end
    -- what `act` sends: single orders, raised counts, lowered counts
    local function sent(act)
        moho64ui_SentMessages()
        act()
        WaitSeconds(0.5)
        local n = {[ISSUE] = 0, [MORE] = 0, [LESS] = 0}
        for _, m in moho64ui_SentMessages() do if n[m.type] then n[m.type] = n[m.type] + 1 end end
        return n[ISSUE] .. " orders, " .. n[MORE] .. " more, " .. n[LESS] .. " less"
    end
    SelectUnits({f})
    WaitSeconds(0.3)
    IssueBlueprintCommand("UNITCOMMAND_BuildFactory", "uel0106", 1)
    WaitSeconds(0.5)
    queue()
    check("more on an entry without an upgrade before it: its count", sent(function() IncreaseBuildCountInQueue(1, 5) end), "0 orders, 1 more, 0 less")
    check("six bots", queue(), "uel0106x6 ")
    check("five taken", sent(function() DecreaseBuildCountInQueue(1, 5) end), "0 orders, 0 more, 1 less")
    IssueBlueprintCommand("UNITCOMMAND_Upgrade", "ueb0201", 1)
    IssueBlueprintCommand("UNITCOMMAND_BuildFactory", "uel0201", 1)
    IssueBlueprintCommand("UNITCOMMAND_BuildFactory", "uel0202", 1)
    WaitSeconds(0.5)
    check("the queue", queue(), "uel0106x1 ueb0201x1 uel0201x1 uel0202x1 ")
    check("behind the upgrade, a unit it can build now: its count", sent(function() IncreaseBuildCountInQueue(3, 5) end), "0 orders, 1 more, 0 less")
    check("and one it cannot: single orders", sent(function() IncreaseBuildCountInQueue(4, 6) end), "6 orders, 0 more, 0 less")
    check("the queue", queue(), "uel0106x1 ueb0201x1 uel0201x6 uel0202x7 ")
    check("one taken from the single orders", sent(function() DecreaseBuildCountInQueue(4, 1) end), "0 orders, 0 more, 1 less")
    check("the queue", queue(), "uel0106x1 ueb0201x1 uel0201x6 uel0202x6 ")
    check("five at once", sent(function() DecreaseBuildCountInQueue(4, 5) end), "0 orders, 0 more, 5 less")
    check("the queue", queue(), "uel0106x1 ueb0201x1 uel0201x6 uel0202x1 ")
    check("five from the raised count", sent(function() DecreaseBuildCountInQueue(3, 5) end), "0 orders, 0 more, 1 less")
    IncreaseBuildCountInQueue(4, 3)
    IncreaseBuildCountInQueue(4, 1)
    DecreaseBuildCountInQueue(4, 2)
    WaitSeconds(0.5)
    check("more, more and less in one moment", queue(), "uel0106x1 ueb0201x1 uel0201x1 uel0202x3 ")
    -- (the other factory, without repeat: a raised count behind its upgrade)
    SelectUnits({other})
    WaitSeconds(0.3)
    IssueBlueprintCommand("UNITCOMMAND_Upgrade", "ueb0201", 1)
    IssueBlueprintCommand("UNITCOMMAND_BuildFactory", "uel0101", 1)
    WaitSeconds(0.5)
    SetCurrentFactoryForQueueDisplay(other)
    check("the other factory: a scout's count raised behind the upgrade", sent(function() IncreaseBuildCountInQueue(2, 5) end), "0 orders, 1 more, 0 less")
    f:ProcessInfo("SetRepeatQueue", "true")
    WaitSeconds(0.5)
    ClearCurrentFactoryForQueueDisplay()
    SelectUnits(all("uel0301"))
    local at = view:Project(f:GetPosition())
    local x, y = math.floor(at.x + view.Left()), math.floor(at.y + view.Top())
    moho64ui_MouseMove(x, y)
    WaitSeconds(0.3)
    moho64ui_MouseButton("Right", true, x, y)
    moho64ui_MouseButton("Right", false, x, y)
    WaitSeconds(0.3)
    SetGameSpeed(10)
    local waited, tanks, light, scouts = 0, 0, 0, 0
    while waited < 500 and (tanks < 7 or light < 2 or scouts < 6 or waited < 60) do
        WaitSeconds(2)
        waited = waited + 2
        tanks, light = math.max(tanks, table.getn(all("uel0202"))), math.max(light, table.getn(all("uel0201")))
        scouts = math.max(scouts, table.getn(all("uel0101")))
    end
    LOG("TEST note tick " .. GameTick() .. ": " .. tanks .. " T2 tanks, " .. light .. " T1 tanks")
    check("with repeat the three single orders came round again (seven T2 tanks or more)", tanks >= 7, true)
    check("and the T1 tank too", light >= 2, true)
    check("the six scouts of the raised count came, no more and no fewer", scouts, 6)
    LOG("TEST done: " .. failed .. " failed")
    ConExecute("exit")
end)
