-- The next formation: the left button pressed while the right one holds an order (READ 2026-12-24: CUIWorldView::
-- HandleEvent 0x870cbc -> CFormation::LuaFinalize 0x838a80). The order goes as one held (FormMove) with the next of the
-- formations /lua/formations.lua has for the selection, and so does every later order until the next switch. The
-- number is read from the order as it is sent to the simulation (moho64ui_SentMessages).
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
local function byte(s, at) return string.byte(s, at) or 0 end
local function u32(s, at) return byte(s, at) + byte(s, at + 1) * 256 + byte(s, at + 2) * 65536 + byte(s, at + 3) * 16777216 end
-- the formation's number in each order sent since the last look (the stream's IssueCommand: the units, id, coordinated
-- with, type, before which, two targets, then the formation; ffffffff: none)
local function sentForms()
    local out = {}
    for _, m in moho64ui_SentMessages() do
        if m.type == 12 then
            local at = 1 + 4 + 4 * u32(m.payload, 1) + 4 + 4 + 1 + 4
            for i = 1, 2 do
                local kind = byte(m.payload, at)
                at = at + 1 + (kind == 1 and 4 or kind == 2 and 12 or 0)
            end
            table.insert(out, tostring(u32(m.payload, at)))
        end
    end
    return table.concat(out, " ")
end
local function names(list)
    local t = {}
    for _, n in list do table.insert(t, tostring(n)) end
    return table.concat(t, " ")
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
    GetCamera("WorldCamera"):SnapTo({p[1] + sx * 24, p[2], p[3] + sz * 22}, nil, 160)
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
        issued = {}
        sentForms()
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
        return names(issued), sentForms()
    end
    local function both(what, wantOrder, wantForm, dx, dz, lefts, hold)
        local o, f = order(dx, dz, lefts, hold)
        check(what .. ": the order", o, wantOrder)
        check(what .. ": the formation", f, wantForm)
    end

    SelectUnits(tanks)
    both("a click", "Move", "0", 34, 20, 0)
    both("a click held", "FormMove", "0", 36, 26, 0, 0.8)
    both("the left button while the right is down", "FormMove", "1", 34, 32, 1)
    check("the selection is untouched", table.getn(GetSelectedUnits() or {}), 6)
    both("the next click keeps it", "Move", "1", 40, 22, 0)
    both("twice comes back to the same", "FormMove", "1", 38, 30, 2)
    SelectUnits(planes)
    both("planes have it too", "Move", "1", 18, 36, 0)
    both("once more: the first again", "FormMove", "0", 24, 40, 1)
    SelectUnits(tanks)
    both("and it stays for the tanks", "Move", "0", 42, 26, 0)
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
