-- The held formation's places (READ 2026-12-24: CFormation 0x8382a0, RenderMeshPreviews 0x8599d0): while the right button
-- holds an order for half a second and longer, each selected unit's place is handed to the picture; the next formation
-- (a left press) and a turn change them; the order given then sends each unit to the place shown.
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
local function places()
    local out, n = {}, 0
    for _, g in moho64ui_HandedGhosts() do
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
    WaitSeconds(25)
    local near, far = 0, 0
    for _, u in units do
        local g, q = turned[u:GetEntityId()], u:GetPosition()
        local d = g and math.sqrt((g.x - q[1]) * (g.x - q[1]) + (g.z - q[3]) * (g.z - q[3])) or 999
        if d < 2 then near = near + 1 else far = far + 1 LOG("TEST note " .. u:GetEntityId() .. " stands " .. d .. " from its place") end
    end
    check("each unit went to the place shown", near .. " " .. far, "8 0")
    LOG("TEST done: " .. failed .. " failed")
    ConExecute("exit")
end)
