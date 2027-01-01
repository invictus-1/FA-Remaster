-- The held formation's places (READ 2026-12-24: CFormation 0x8382a0, RenderMeshPreviews 0x8599d0): while the right button
-- holds an order for half a second and longer, each selected unit's place is handed to the picture; the next formation
-- (a left press) and a turn change them; the order given then sends each unit to the place shown.
-- A launched game with cheats (session_ai_cheats.lua), with FAF and with --files plain; --frames 12000.
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function places()
    local out, n = {}, 0
    local ghosts = moho64ui_HandedGhosts()  -- (it gives more than one value, and a for would take the others as its own)
    for _, g in ghosts do
        if g.formation then out[g.formation] = g n = n + 1 end
    end
    return out, n
end
local function moved(a, b)
    local n = 0
    for id, g in a do
        if b[id] and (math.abs(b[id].x - g.x) > 0.5 or math.abs(b[id].z - g.z) > 0.5) then n = n + 1 end
    end
    return n
end
ForkThread(function()
    WaitSeconds(6)
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local cdr = GetArmyAvatars()[1]
    local p, size = cdr:GetPosition(), SessionGetScenarioInfo().size
    local sx, sz = p[1] > size[1] / 2 and -1 or 1, p[3] > size[2] / 2 and -1 or 1  -- (toward the map's middle)
    GetCamera("WorldCamera"):SnapTo({p[1] + sx * 16, p[2], p[3] + sz * 16}, nil, 100)
    WaitSeconds(0.5)
    local function at(dx, dz)
        local s = view:Project({p[1] + sx * dx, p[2], p[3] + sz * dz})
        return math.floor(s.x + view.Left()), math.floor(s.y + view.Top())
    end
    for i = 0, 7 do
        local x, y = at(8 + math.mod(i, 4) * 3, 6 + math.floor(i / 4) * 3)
        ConExecuteSave("CreateUnit uel0201 0 " .. x .. " " .. y)
    end
    WaitSeconds(2)
    UISelectionByCategory("ALLUNITS", false, false, false, false)
    local tanks = {}
    for _, u in GetSelectedUnits() or {} do
        if u:GetBlueprint().BlueprintId == "uel0201" then table.insert(tanks, u) end
    end
    SelectUnits(tanks)
    WaitSeconds(0.3)
    local units = GetSelectedUnits() or {}
    check("eight tanks selected", table.getn(units), 8)
    check("a unit's footprint", units[1] and units[1]:GetFootPrintSize() >= 1, true)
    check("nothing shown before", (function() local _, n = places() return n end)(), 0)

    local x, y = at(24, 24)
    moho64ui_MouseMove(x, y)
    moho64ui_MouseButton("Right", true, x, y)
    WaitSeconds(0.2)
    check("nor in the first half second", (function() local _, n = places() return n end)(), 0)
    WaitSeconds(0.6)
    local first, n = places()
    check("then a place for each", n, 8)
    moho64ui_MouseButton("Left", true, x, y)
    moho64ui_MouseButton("Left", false, x, y)
    WaitSeconds(0.2)
    local second, m = places()
    check("the next formation has eight too", m, 8)
    check("and other places", moved(first, second) > 0, true)
    local tx, ty = at(34, 24)
    moho64ui_MouseMove(tx, ty)
    WaitSeconds(0.2)
    local turned, k = places()
    check("turned: eight", k, 8)
    check("and other places again", moved(second, turned) > 0, true)
    moho64ui_MouseButton("Right", false, tx, ty)
    WaitSeconds(0.2)
    check("gone with the button", (function() local _, c = places() return c end)(), 0)
    local function arrived(what, shown)
        WaitSeconds(25)
        local near, far = 0, 0
        for _, u in units do
            local g, q = shown[u:GetEntityId()], u:GetPosition()
            local d = g and math.sqrt((g.x - q[1]) * (g.x - q[1]) + (g.z - q[3]) * (g.z - q[3])) or 999
            if d < 2 then near = near + 1 else far = far + 1 LOG("TEST note " .. u:GetEntityId() .. " stands " .. d .. " from its place") end
        end
        check(what, near .. " " .. far, "8 0")
    end
    arrived("each unit went to the place shown", turned)

    -- The facing is the press's (0x838713), also when the units drive past the place while the button is held.
    local ax, ay = at(8, 36)
    moho64ui_MouseMove(ax, ay)
    moho64ui_MouseButton("Right", true, ax, ay)
    WaitSeconds(0.1)
    moho64ui_MouseButton("Right", false, ax, ay)
    WaitSeconds(0.5)
    local bx, by = at(20, 27)
    moho64ui_MouseMove(bx, by)
    moho64ui_MouseButton("Right", true, bx, by)
    WaitSeconds(0.7)
    local before = places()
    WaitSeconds(4)
    local still, s = places()
    check("driving past: still eight", s, 8)
    check("and at the same places", moved(before, still), 0)
    moho64ui_MouseButton("Right", false, bx, by)
    WaitSeconds(0.2)
    -- (Units under way: which of them takes which place is settled as the order begins, by where they are then, so here
    -- it is the places that count: a tank on each.)
    WaitSeconds(25)
    local taken = 0
    for id, g in still do
        local best = 999
        for _, u in units do
            local q = u:GetPosition()
            best = math.min(best, math.sqrt((g.x - q[1]) * (g.x - q[1]) + (g.z - q[3]) * (g.z - q[3])))
        end
        if best < 2 then taken = taken + 1 else LOG("TEST note the place of " .. id .. ": the nearest tank " .. best .. " away") end
    end
    check("and a tank stands on each place shown", taken, 8)

    -- The same place again: worked out anew, from where they are now.
    moho64ui_MouseButton("Right", true, bx, by)
    WaitSeconds(0.8)
    local again, a = places()
    check("held there again: eight", a, 8)
    check("and other places", moved(still, again) > 0, true)
    moho64ui_MouseButton("Right", false, bx, by)

    -- One unit alone has its place too: the place itself.
    SelectUnits({units[1]})
    WaitSeconds(0.2)
    local ox, oy = at(24, 20)
    moho64ui_MouseMove(ox, oy)
    moho64ui_MouseButton("Right", true, ox, oy)
    WaitSeconds(0.8)
    local one, c = places()
    local mine = one[units[1]:GetEntityId()]
    check("one unit: one place", c, 1)
    check("where the pointer is", mine and math.abs(mine.x - (p[1] + sx * 24)) < 1 and math.abs(mine.z - (p[3] + sz * 20)) < 1, true)
    moho64ui_MouseButton("Right", false, ox, oy)
    WaitSeconds(0.2)
    LOG("TEST done: " .. failed .. " failed")
    ConExecute("exit")
end)
