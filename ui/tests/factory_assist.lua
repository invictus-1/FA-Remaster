-- A factory selected and a right click on another factory: it helps it, building from the other's queue (issue 40: the
-- order went out as the factory's rally order, so only what it built went to guard the other, and it did nothing itself).
-- guard_orders.lua looks at the orders heard; this looks at what the factories do. With FAF and without (the lab's
-- plain sessions); a launched game with cheats (session_ai_cheats.lua), --no-world, --frames 9000.
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
ForkThread(function()
    WaitSeconds(6)
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local commandmode = import("/lua/ui/game/commandmode.lua")
    local p = GetArmyAvatars()[1]:GetPosition()
    local army = GetFocusArmy()
    local faf = __blueprints.zeb9501 ~= nil  -- (a support factory: FAF's)
    local places = {}
    local function spawn(name, bp, dx, dz)
        places[name] = {bp, p[1] + dx, p[3] + dz}
        SimCallback({Func = "CheatSpawnUnit", Args = {army = army, pos = {p[1] + dx, p[2], p[3] + dz}, bpId = bp, count = 1, yaw = 0}})
    end
    spawn("land", "ueb0101", 30, 0)
    spawn("land2", "ueb0101", 30, 20)
    spawn("land3", "ueb0101", 30, 40)
    spawn("land4", "ueb0101", 30, -20)
    spawn("air", "ueb0102", 50, 0)
    spawn("air2", "ueb0102", 50, 20)
    spawn("rally", "ueb0101", 50, 40)
    spawn("engineer", "uel0105", 15, 10)
    for i = 0, 2 do spawn("power" .. i, "ueb1301", -40, i * 20 - 20) spawn("mass" .. i, "ueb1303", -20, i * 20 - 20) end
    if faf then spawn("hq", "ueb0201", 70, 0) spawn("support", "zeb9501", 70, 20) end
    WaitSeconds(3)
    local units = {}
    for _, category in {"STRUCTURE", "ENGINEER"} do
        UISelectionByCategory(category, false, false, false, false)
        for _, u in GetSelectedUnits() or {} do
            local q = u:GetPosition()
            for name, at in places do
                if u:GetBlueprint().BlueprintId == at[1] and math.abs(q[1] - at[2]) < 3 and math.abs(q[3] - at[3]) < 3 then units[name] = u end
            end
        end
    end
    SelectUnits(nil)
    for name in places do
        if not units[name] then
            check(name .. " is made", false, true)
            LOG("TEST done: " .. failed .. " failed")
            return
        end
    end
    GetCamera("WorldCamera"):SnapTo({p[1] + 40, p[2], p[3] + 10}, nil, 160)
    WaitSeconds(0.5)
    local function build(name, bp, count)
        SelectUnits({units[name]})
        units[name]:ProcessInfo('SetRepeatQueue', 'true')
        IssueBlueprintCommand("UNITCOMMAND_BuildFactory", bp, count)
    end
    local function click(names, x, y, button, modifiers)
        local chosen = {}
        for _, name in names do table.insert(chosen, units[name]) end
        SelectUnits(chosen)
        moho64ui_MouseMove(x, y)
        WaitSeconds(0.2)
        moho64ui_MouseButton(button or "Right", true, x, y, modifiers)
        moho64ui_MouseButton(button or "Right", false, x, y, modifiers)
        WaitSeconds(0.3)
    end
    local function on(names, target, button, modifiers)
        local s = view:Project(units[target]:GetPosition())
        click(names, s.x, s.y, button, modifiers)
    end
    -- (a factory's GetCommandQueue is its rally orders)
    local function queue(name) local q = units[name]:GetCommandQueue() or {} return q[1] and q[1].type or "nothing" end
    -- the most its work got to in so many seconds: 0 = it built nothing
    local function works(name, seconds)
        local most, t = 0, 0
        while t < seconds do most = math.max(most, units[name]:GetWorkProgress() or 0) WaitSeconds(0.2) t = t + 0.2 end
        return most > 0
    end
    build("land", "uel0201", 5)
    build("air", "uea0102", 5)
    WaitSeconds(1)
    check("the land factory builds", works("land", 3), true)
    check("the air factory builds", works("air", 3), true)
    check("the second land factory does nothing at first", works("land2", 2), false)

    on({"land2"}, "land")
    check("a land factory told to help a land factory builds from its queue", works("land2", 10), true)
    check("and what it builds is not sent to guard the other: no rally order", queue("land2") ~= "Guard", true)
    check("the one helped goes on", works("land", 3), true)
    on({"air2"}, "air")
    check("an air factory helps an air factory", works("air2", 10), true)
    -- (not another kind: nothing it could build stands in that queue)
    on({"land3"}, "air")
    check("a land factory told to help an air factory builds nothing", works("land3", 8), false)
    -- the same by the order's button, with an engineer beside it
    SelectUnits({units.land4, units.engineer})
    commandmode.StartCommandMode("order", {name = "RULEUCC_Guard"})
    local s = view:Project(units.land:GetPosition())
    moho64ui_MouseMove(s.x, s.y)
    WaitSeconds(0.2)
    moho64ui_MouseButton("Left", true, s.x, s.y)
    moho64ui_MouseButton("Left", false, s.x, s.y)
    WaitSeconds(0.3)
    commandmode.EndCommandMode(true)
    check("by the order's button, a factory and an engineer together: the engineer helps", queue("engineer"), "Guard")
    check("and the factory", works("land4", 10), true)
    if faf then
        build("hq", "uel0202", 5)
        WaitSeconds(1)
        on({"support"}, "hq")
        check("a support factory helps its headquarters", works("support", 12), true)
    end

    -- a right click on the ground stays the factory's rally point, and its own queue is left alone
    local there = {p[1] + 40, p[2], p[3] + 60}
    SelectUnits({units.rally})
    IssueBlueprintCommand("UNITCOMMAND_BuildFactory", "uel0201", 1)
    WaitSeconds(0.5)
    local g = view:Project(there)
    click({"rally"}, g.x, g.y)
    check("a right click on the ground is the factory's rally point", queue("rally"), "Move")
    check("and it builds on", works("rally", 3), true)
    LOG("TEST note " .. (faf and "with FAF" or "without FAF"))
    LOG("TEST done: " .. failed .. " failed")
end)
