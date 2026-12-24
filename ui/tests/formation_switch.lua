-- The next formation: the left button pressed while the right one holds an order (READ 2026-12-24: CUIWorldView::
-- HandleEvent 0x870cbc -> CFormation::LuaFinalize 0x838a80). The order goes as one held (FormMove) with the next of the
-- formations /lua/formations.lua has for the selection, and so does every later order until the next switch. What the
-- simulation laid out is told by its own copy of that script (SimLua), through the beat's Sync.
-- A launched game with cheats (session_ai_cheats.lua), with FAF and with --files plain; --frames 9000.
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function made(bp)
    UISelectionByCategory("ALLUNITS", false, false, false, false)
    local found = {}
    for _, u in GetSelectedUnits() or {} do
        if u:GetBlueprint().BlueprintId == bp then table.insert(found, u) end
    end
    SelectUnits(nil)
    return found
end
local function names(list)
    local t = {}
    for _, n in list do table.insert(t, tostring(n)) end
    return table.concat(t, " ")
end

local laid = {}  -- (the formations the simulation laid out since the last look)
local onSync = OnSync
OnSync = function()
    for _, n in Sync.TestForms or {} do table.insert(laid, n) end
    return onSync()
end
local issued = {}
local commandmode = import("/lua/ui/game/commandmode.lua")
local onIssued = commandmode.OnCommandIssued
commandmode.OnCommandIssued = function(command)
    table.insert(issued, command.CommandType)
    return onIssued(command)
end

ForkThread(function()
    WaitSeconds(6)
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local p = GetArmyAvatars()[1]:GetPosition()
    local size = SessionGetScenarioInfo().size
    local sx, sz = p[1] > size[1] / 2 and -1 or 1, p[3] > size[2] / 2 and -1 or 1  -- (toward the map's middle)
    local function screen(dx, dz)
        local s = view:Project({p[1] + sx * dx, p[2], p[3] + sz * dz})
        return math.floor(s.x + view.Left()), math.floor(s.y + view.Top())
    end
    ConExecuteSave([[SimLua "local f = import('/lua/formations.lua') for _, n in {'AttackFormation', 'GrowthFormation'} do local old, name = f[n], n f[n] = function(units) Sync.TestForms = Sync.TestForms or {} table.insert(Sync.TestForms, name) return old(units) end end"]])
    GetCamera("WorldCamera"):SnapTo({p[1] + sx * 20, p[2], p[3] + sz * 16}, nil, 110)
    WaitSeconds(0.5)
    local function make(bp, dx, dz)
        local x, y = screen(dx, dz)
        ConExecuteSave("CreateUnit " .. bp .. " 0 " .. x .. " " .. y)
    end
    for i = 0, 5 do make("uel0201", 8 + 2 * i, 10) end
    for i = 0, 2 do make("uea0102", 10 + 3 * i, 20) end
    WaitSeconds(3)
    local tanks, planes = made("uel0201"), made("uea0102")
    check("six tanks and three planes are made", table.getn(tanks) .. " " .. table.getn(planes), "6 3")

    -- a right click at a place, with `lefts` presses of the left button while it is down
    local function order(dx, dz, lefts, hold)
        laid, issued = {}, {}
        local x, y = screen(dx, dz)
        moho64ui_MouseMove(x, y)
        WaitSeconds(0.1)
        moho64ui_MouseButton("Right", true, x, y)
        for i = 1, lefts do
            moho64ui_MouseButton("Left", true, x, y)
            moho64ui_MouseButton("Left", false, x, y)
        end
        if hold then WaitSeconds(hold) end
        moho64ui_MouseButton("Right", false, x, y)
        WaitSeconds(1.5)
        return names(issued), names(laid)
    end
    local function both(what, wantOrder, wantForm, dx, dz, lefts, hold)
        local o, f = order(dx, dz, lefts, hold)
        check(what .. ": the order", o, wantOrder)
        check(what .. ": the formation", f, wantForm)
    end

    SelectUnits(tanks)
    both("a click", "Move", "AttackFormation", 20, 20, 0)
    both("a click held", "FormMove", "AttackFormation", 24, 16, 0, 0.8)
    both("the left button while the right is down", "FormMove", "GrowthFormation", 28, 20, 1)
    check("the selection is untouched", table.getn(GetSelectedUnits() or {}), 6)
    both("the next click keeps it", "Move", "GrowthFormation", 20, 14, 0)
    both("twice comes back to the same", "FormMove", "GrowthFormation", 26, 22, 2)
    SelectUnits(planes)
    both("planes have it too", "Move", "GrowthFormation", 20, 20, 0)
    both("once more: the first again", "FormMove", "AttackFormation", 28, 14, 1)
    SelectUnits(tanks)
    both("and it stays for the tanks", "Move", "AttackFormation", 24, 20, 0)
    -- a left press alone is a selection as ever
    local x, y = screen(38, 30)
    moho64ui_MouseMove(x, y)
    moho64ui_MouseButton("Left", true, x, y)
    moho64ui_MouseButton("Left", false, x, y)
    WaitSeconds(0.5)
    check("a left click beside them alone clears the selection", table.getn(GetSelectedUnits() or {}), 0)

    LOG("TEST done: " .. failed .. " failed")
    ConExecute("exit")
end)
