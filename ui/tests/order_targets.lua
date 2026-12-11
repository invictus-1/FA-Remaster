-- What an order chosen by its button goes to when the left button is clicked: the unit under the mouse, or the place
-- (the cases of SCommandModeData::HandleEvent, FA exe 0x81fcd0; the orders real replays hold agree):
-- NOTHING over empty ground for Repair, Capture, Overcharge and Call Transport, and the button's mode stays;
-- TELEPORT: the place, with a unit of ours under the mouse too;
-- GUARD over empty ground: a Guard of the place, for the mobile units selected (a factory selected with them gets none);
-- UNLOAD with one of two tanks picked in the construction panel (AddToSessionExtraSelectList, what the buttons of the
--   units on board do): TransportUnloadSpecificUnits, that tank alone is set down; then the other by a plain unload;
-- FERRY: one click gives the route's two ends, where the transport is and the place; with Shift, one point more; only
--   the transport gets it, not a tank selected with it.
-- Units made in the simulation by ui/tests/orders_sim.lua (cheats on). From the suite folder:
--   . ./env.sh; game order_targets session_ai_cheats.lua order_targets 9000
-- Every check logs "TEST ok ..." or "TEST FAIL ..."; the last line is "TEST done: <n> failed".
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function done()
    LOG("TEST done: " .. failed .. " failed")
end

-- the simulation's answers ("ORDERS <key> <value>" lines of ui/tests/orders_sim.lua)
local facts = {}
AddConsoleOutputReciever(function(text)
    local _, _, k, v = string.find(text, "^ORDERS (%S+) (.*)$")
    if k then facts[k] = v end
end)
local function ask(fn, arg, key, timeout)
    facts[key] = nil
    ExecLuaInSim(fn, arg)
    local waited = 0
    while facts[key] == nil and waited < (timeout or 3) do
        WaitSeconds(0.1)
        waited = waited + 0.1
    end
    return facts[key]
end
local function words(s)
    local t = {}
    for w in string.gfind(s or "", "%S+") do table.insert(t, w) end
    return t
end
-- the orders as the game's script hears of them (commandmode.OnCommandIssued)
local issued = {}
local commandmode = import("/lua/ui/game/commandmode.lua")
local onIssued = commandmode.OnCommandIssued
commandmode.OnCommandIssued = function(command)
    table.insert(issued, command)
    return onIssued(command)
end
local function lastIssued() return issued[table.getn(issued)] or {CommandType = "none", Target = {}} end
local function lastTarget() return tostring((lastIssued().Target or {}).EntityId) end

local function unitOf(id)  -- (a unit made in the simulation reaches the interface with the next sync)
    local u, waited = nil, 0
    while not u and waited < 5 do
        u = id and GetUnitById(id)
        if not u then WaitSeconds(0.1) end
        waited = waited + 0.1
    end
    return u
end
local function selectNow(units)  -- (a unit just made, or a commander still arriving, cannot be selected at once)
    SelectUnits(units)
    local waited = 0
    while table.getn(GetSelectedUnits() or {}) < table.getn(units) and waited < 10 do
        WaitSeconds(0.5)
        waited = waited + 0.5
        SelectUnits(units)
    end
    return table.getn(GetSelectedUnits() or {})
end
local function head(u)
    local q = u and u:GetCommandQueue() or {}
    return q[1]
end
local function headType(u) return (head(u) or {}).type or "none" end
local function near(p, x, z, within)
    return p ~= nil and math.abs(p[1] - x) <= within and math.abs(p[3] - z) <= within
end
local function queueText(u)
    local t = {}
    for _, c in (u and u:GetCommandQueue() or {}) do
        table.insert(t, c.type .. (c.position and string.format("@%.0f,%.0f", c.position[1], c.position[3]) or ""))
    end
    return table.concat(t, " ")
end
-- the camera over all the places given, near enough that each lies inside the picture
local function frame(view, points)
    local cx, cz, n = 0, 0, 0
    for _, p in points do
        cx, cz, n = cx + p[1], cz + p[3], n + 1
    end
    cx, cz = cx / n, cz / n
    for _, zoom in {70, 90, 120, 160, 220} do
        GetCamera("WorldCamera"):SnapTo({cx, points[1][2], cz}, nil, zoom)
        WaitSeconds(0.4)
        local inside = true
        for _, p in points do
            local s = view:Project(p)
            if not (s.x > view.Left() + 40 and s.x < view.Right() - 40 and s.y > view.Top() + 40 and s.y < view.Bottom() - 200) then inside = false end
        end
        if inside then return true end
    end
    return false
end
local function click(view, button, p)
    local s = view:Project(p)
    moho64ui_MouseMove(s.x, s.y)
    WaitSeconds(0.3)
    moho64ui_MouseButton(button, true, s.x, s.y)
    moho64ui_MouseButton(button, false, s.x, s.y)
    WaitSeconds(0.5)
end
local function hover(view, p)
    local s = view:Project(p)
    moho64ui_MouseMove(s.x, s.y)
    WaitSeconds(0.4)
    local m = GetMouseWorldPos()
    LOG(string.format("TEST note: the mouse at %.0f %.0f on the screen, %.2f %.2f %.2f in the world (aimed at %.2f %.2f %.2f)", s.x, s.y, m[1], m[2], m[3], p[1], p[2], p[3]))
end
local function waitFor(seconds, test)
    local waited = 0
    while not test() and waited < seconds do
        WaitSeconds(1)
        waited = waited + 1
    end
    return waited
end
local function clickHeld(view, p, mod)  -- a left click with a key held down (Shift: 306), as a player holds it
    local s = view:Project(p)
    moho64ui_MouseMove(s.x, s.y)
    WaitSeconds(0.3)
    moho64ui_MouseButton("Left", true, s.x, s.y, mod)
    moho64ui_MouseButton("Left", false, s.x, s.y, mod)
    WaitSeconds(0.5)
end
local function attached(transport)
    return table.getn(GetAttachedUnitsList({transport}) or {})
end

ForkThread(function()
    WaitSeconds(6)
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local army = GetFocusArmy()
    local acu = GetArmyAvatars()[1]
    local c = acu:GetPosition()
    LOG(string.format("TEST note: army %d, commander at %.1f %.1f", army, c[1], c[3]))
    ExecLuaInSim("dofile", "ui/tests/orders_sim.lua")
    local function make(bp, dx, dz, key) return unitOf(ask("OrdersMake", {army, bp, c[1] + dx, c[3] + dz, key}, key)) end
    local function ground(key, dx, dz)
        local x, z = c[1] + dx, c[3] + dz
        return {x, tonumber(ask("OrdersHeight", {key, x, z}, "height_" .. key)) or c[2], z}
    end
    local function mode(name)
        commandmode.StartCommandMode("order", {name = "RULEUCC_" .. name})
        WaitSeconds(0.2)
    end
    local function modeNow() return tostring((commandmode.GetCommandMode()[2] or {}).name) end
    local function heardSince(n)
        local t = {}
        for i = n + 1, table.getn(issued) do table.insert(t, issued[i].CommandType) end
        return table.concat(t, " ")
    end
    local function points(u)
        local t = {}
        for _, q in u:GetCommandQueue() or {} do table.insert(t, q) end
        return t
    end

    local transport = make("uea0107", 20, -20, "transport")
    local tanks = {make("uel0201", 28, -14, "tank1"), make("uel0201", 30, -18, "tank2")}
    local factory = make("ueb0101", -22, 16, "factory")
    local E = ground("empty", 8, -30)
    check("the units are made", (transport and 1 or 0) + table.getn(tanks) + (factory and 1 or 0), 4)

    -- 1. nothing over empty ground
    frame(view, {c, E, tanks[1]:GetPosition()})
    selectNow({acu})
    for _, name in {"Repair", "Capture", "Overcharge", "CallTransport"} do
        mode(name)
        local n = table.getn(issued)
        click(view, "Left", E)
        check(name .. " over empty ground: no order", heardSince(n), "")
        check(name .. ": the mode stays", modeNow(), "RULEUCC_" .. name)
        commandmode.EndCommandMode(true)
    end
    check("the commander has no order", headType(acu), "none")

    -- 2. Teleport: the place, over a unit too
    local n = table.getn(issued)
    mode("Teleport")
    click(view, "Left", tanks[1]:GetPosition())
    check("Teleport over a tank: the order", heardSince(n), "Teleport")
    check("Teleport over a tank: at the place", tostring((lastIssued().Target or {}).Type), "Position")
    commandmode.EndCommandMode(true)

    -- 3. Guard of a place, with a factory selected beside the tanks
    frame(view, {E, tanks[1]:GetPosition(), tanks[2]:GetPosition()})
    selectNow({tanks[1], tanks[2], factory})
    mode("Guard")
    n = table.getn(issued)
    click(view, "Left", E)
    check("Guard over empty ground: the order", heardSince(n), "Guard")
    check("Guard: at the place", tostring((lastIssued().Target or {}).Type), "Position")
    check("Guard: for the two tanks, not the factory", table.getn(lastIssued().Units or {}), 2)
    check("Guard: both tanks' queues", headType(tanks[1]) .. " " .. headType(tanks[2]), "Guard Guard")
    check("Guard: near the place clicked", near((head(tanks[1]) or {}).position, E[1], E[3], 8), true)
    commandmode.EndCommandMode(true)
    local waited = waitFor(40, function() return near(tanks[1]:GetPosition(), E[1], E[3], 10) and near(tanks[2]:GetPosition(), E[1], E[3], 10) end)
    LOG("TEST note: the tanks at the place after " .. waited .. " s")
    check("Guard: the tanks go there", near(tanks[1]:GetPosition(), E[1], E[3], 10) and near(tanks[2]:GetPosition(), E[1], E[3], 10), true)

    -- 4. one of two tanks on board set down, then the other (loaded by the Call Transport button this time)
    frame(view, {transport:GetPosition(), tanks[1]:GetPosition(), tanks[2]:GetPosition()})
    selectNow(tanks)
    mode("CallTransport")
    n = table.getn(issued)
    click(view, "Left", transport:GetPosition())
    check("Call Transport on the transport: the order", heardSince(n), "TransportLoadUnits")
    commandmode.EndCommandMode(true)
    waited = waitFor(60, function() return attached(transport) >= 2 end)
    LOG("TEST note: loaded " .. attached(transport) .. " after " .. waited .. " s")
    check("both tanks are on board", attached(transport), 2)
    local P = ground("first", -14, -32)
    local Q = ground("second", 30, -34)
    frame(view, {transport:GetPosition(), P, Q})
    selectNow({transport})
    AddToSessionExtraSelectList(tanks[1])
    mode("Transport")
    n = table.getn(issued)
    click(view, "Left", P)
    check("unload with one tank picked: the order", heardSince(n), "TransportUnloadSpecificUnits")
    check("unload: for the transport and the tank", table.getn(lastIssued().Units or {}), 2)
    commandmode.EndCommandMode(true)
    waited = waitFor(45, function() return attached(transport) == 1 and near(tanks[1]:GetPosition(), P[1], P[3], 10) end)
    WaitSeconds(3)
    LOG(string.format("TEST note: after %d s on board %d, tank 1 at %.1f %.1f", waited, attached(transport), tanks[1]:GetPosition()[1], tanks[1]:GetPosition()[3]))
    check("the tank picked stands at the place", near(tanks[1]:GetPosition(), P[1], P[3], 10), true)
    check("the other is still on board", attached(transport), 1)
    ClearSessionExtraSelectList()
    frame(view, {transport:GetPosition(), P, Q})
    selectNow({transport})
    mode("Transport")
    n = table.getn(issued)
    click(view, "Left", Q)
    check("unload with none picked: the order", heardSince(n), "TransportUnloadUnits")
    commandmode.EndCommandMode(true)
    waitFor(45, function() return attached(transport) == 0 and near(tanks[2]:GetPosition(), Q[1], Q[3], 10) end)
    check("the other tank stands at the second place", near(tanks[2]:GetPosition(), Q[1], Q[3], 10), true)

    -- 5. the ferry route
    WaitSeconds(2)
    local A = ground("ferryA", 0, 26)
    local B = ground("ferryB", 24, 22)
    frame(view, {transport:GetPosition(), A, B})
    selectNow({transport, tanks[2]})
    mode("Ferry")
    n = table.getn(issued)
    local T = transport:GetPosition()
    click(view, "Left", A)
    check("Ferry: the order", heardSince(n), "Ferry")
    check("Ferry: for the transport, not the tank", table.getn(lastIssued().Units or {}), 1)
    local q = points(transport)
    LOG("TEST note: the transport at " .. T[1] .. " " .. T[3] .. ", its queue " .. queueText(transport))
    check("Ferry: one click, two points", table.getn(q), 2)
    check("Ferry: where the transport is, and the place", tostring(near((q[1] or {}).position, T[1], T[3], 4)) .. " " .. tostring(near((q[2] or {}).position, A[1], A[3], 3)), "true true")
    mode("Ferry")
    moho64ui_Key(306, "Shift", "down")
    clickHeld(view, B, "Shift")
    moho64ui_Key(306, "", "up")
    WaitSeconds(0.3)
    q = points(transport)
    check("Ferry: with Shift one more point", table.getn(q), 3)
    check("Ferry: the third at the place", near((q[3] or {}).position, B[1], B[3], 3), true)
    mode("Ferry")
    click(view, "Left", B)
    q = points(transport)
    check("Ferry: a new route without Shift has two points", table.getn(q), 2)

    commandmode.EndCommandMode(true)
    SelectUnits(nil)
    done()
end)
