-- Transports and land units selected together, the unload button and a click on the ground: the transports fly the land units
-- there (AssistMove, docs/engine-answers.md of 2026-12-24; ui/user/user_units.cpp, the unload at a place). Checked: which order
-- the script hears, who gets it and who does not (an air scout in the same selection), the tanks carried and set down at the
-- place, apart from each other; and that transports alone still get the plain unload.
-- Units made in the simulation by ui/tests/orders_sim.lua (cheats on). Run it like orders_air.lua:
--   . ./env.sh; game airlift session_ai_cheats.lua airlift 9000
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
    for _, zoom in {70, 90, 120, 160, 220, 300, 400} do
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
local function attached(transport)
    return table.getn(GetAttachedUnitsList({transport}) or {})
end


ForkThread(function()
    WaitSeconds(6)
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local army = GetFocusArmy()
    local c = GetArmyAvatars()[1]:GetPosition()
    ExecLuaInSim("dofile", "ui/tests/orders_sim.lua")
    -- (away from the edge of the map: toward its middle)
    local size = SessionGetScenarioInfo().size
    local dx, dz = size[1] / 2 - c[1], size[2] / 2 - c[3]
    local far = math.sqrt(dx * dx + dz * dz)
    dx, dz = dx / far, dz / far
    local function make(bp, along, side, key) return unitOf(ask("OrdersMake", {army, bp, c[1] + dx * along - dz * side, c[3] + dz * along + dx * side, key}, key)) end
    local function ground(key, along)
        local x, z = c[1] + dx * along, c[3] + dz * along
        return {x, tonumber(ask("OrdersHeight", {key, x, z}, "height_" .. key)) or c[2], z}
    end
    local transport = make("uea0107", 20, 0, "transport")
    local scout = make("uea0101", 20, 14, "scout")
    local tanks = {}
    for i = 1, 4 do table.insert(tanks, make("uel0201", 28, i * 3 - 7, "tank" .. i)) end
    check("a transport, a scout and four tanks are made", (transport and 1 or 0) .. " " .. (scout and 1 or 0) .. " " .. table.getn(tanks), "1 1 4")
    if not (transport and scout and table.getn(tanks) == 4) then return done() end
    local P = ground("place", 130)
    check("the place lies in the picture", frame(view, {transport:GetPosition(), P}), true)

    local function unload(units)  -- the unload button and a click on the place; the orders the script heard
        selectNow(units)
        commandmode.StartCommandMode("order", {name = "RULEUCC_Transport"})
        WaitSeconds(0.2)
        local before = table.getn(issued)
        hover(view, P)
        click(view, "Left", P)
        commandmode.EndCommandMode(true)
        return table.getn(issued) - before
    end
    unload({transport})
    check("a transport alone: the plain unload", lastIssued().CommandType, "TransportUnloadUnits")
    IssueCommand("Stop")
    WaitSeconds(1)
    local factory = make("ueb0101", 45, 25, "factory")
    unload({transport, factory})
    check("with a land factory beside it: the plain unload too", lastIssued().CommandType, "TransportUnloadUnits")
    SelectUnits({transport})
    IssueCommand("Stop")
    WaitSeconds(1)

    local all = {transport, scout}
    for _, t in tanks do table.insert(all, t) end
    check("with the tanks beside it: one order", unload(all), 1)
    check("AssistMove", lastIssued().CommandType, "AssistMove")
    check("to the transport and the tanks, not to the scout", table.getn(lastIssued().Units or {}), 5)
    check("the transport has it", headType(transport), "AssistMove")
    check("a tank has it", headType(tanks[1]), "AssistMove")
    check("the scout has none", headType(scout), "none")
    check("at the place clicked", near((head(transport) or {}).position, P[1], P[3], 3), true)
    local most = 0
    local function there()
        most = math.max(most, attached(transport))
        local n = 0
        for _, t in tanks do
            if not IsDestroyed(t) and near(t:GetPosition(), P[1], P[3], 16) then n = n + 1 end
        end
        return n
    end
    local waited = waitFor(110, function() return there() == 4 and attached(transport) == 0 end)
    LOG("TEST note: after " .. waited .. " s: at the place " .. there() .. ", on board at most " .. most .. ", the transport's queue: " .. queueText(transport))
    check("the transport carried them", most >= 2, true)
    check("all four stand at the place", there(), 4)
    WaitSeconds(4)
    local closest = 1000
    for i = 1, 4 do
        for k = i + 1, 4 do
            local a, b = tanks[i]:GetPosition(), tanks[k]:GetPosition()
            closest = math.min(closest, math.sqrt((a[1] - b[1]) * (a[1] - b[1]) + (a[3] - b[3]) * (a[3] - b[3])))
        end
    end
    LOG(string.format("TEST note: the nearest two stand %.2f apart", closest))
    check("apart from each other", closest > 0.65, true)  -- (a tank is 0.7 wide: 0.73 side by side without FAF, 1.07 with it)
    waitFor(30, function() return headType(transport) == "none" end)
    check("nobody has an order left", headType(transport) .. " " .. headType(tanks[1]) .. " " .. headType(tanks[4]), "none none none")
    done()
end)
