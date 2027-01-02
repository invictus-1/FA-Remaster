-- Retreat to Repair (/moho64ui/lua/retreat.lua, ui/user/user_units.cpp "Retreat to Repair"): off, not one order; on, hurt
-- units go to the nearest engineering station or factory, or to the player's repair spot (one on land, one for ships), and
-- aircraft onto an air staging platform; what the player orders anew is left alone until it is whole; commanders and
-- engineers only when asked for; nobody else's units.
-- A launched game with cheats on a map with water (session_ai_cheats.lua), with FAF and with --files plain; --frames 40000.
local Prefs = import('/lua/user/prefs.lua')
local Retreat = import('/moho64ui/lua/retreat.lua')
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local heard = {}
AddConsoleOutputReciever(function(line)
    local _, _, key, value = string.find(line, "RETREAT (%S+) (%S+)")
    if key then heard[key] = value end
end)
local function option(share, who)
    local options = Prefs.GetFromCurrentProfile('options') or {}
    options.remaster_retreat, options.remaster_retreat_who = share, who
    Prefs.SetToCurrentProfile('options', options)
end
local function make(army, bp, x, z, key)
    ExecLuaInSim('RetreatMake', { army, bp, x, z, key })
    for i = 1, 50 do
        if heard[key] then break end
        WaitSeconds(0.1)
    end
    WaitSeconds(0.3)
    return GetUnitById(heard[key])
end
local function health(u, share)
    ExecLuaInSim('RetreatHealth', { u:GetEntityId(), share })
end
local function first(u)
    local queue = u:GetCommandQueue() or {}
    return queue[1]
end
local function kind(u)
    local order = first(u)
    return order and order.type or "none"
end
local function toward(u, x, z, within)
    local order = first(u)
    if not order or not order.position then return false end
    local dx, dz = order.position[1] - x, order.position[3] - z
    return math.sqrt(dx * dx + dz * dz) < within
end
local function apart(u, x, z)
    local p = u:GetPosition()
    return math.sqrt((p[1] - x) * (p[1] - x) + (p[3] - z) * (p[3] - z))
end
local function known(u)
    local unit = Retreat.State.units[type(u) == 'string' and u or u:GetEntityId()]
    return unit and unit.what or "none"
end

ForkThread(function()
    WaitSeconds(6)
    ExecLuaInSim('dofile', 'ui/tests/retreat_sim.lua')
    local army = GetFocusArmy()
    local enemy
    for i, a in GetArmiesTable().armiesTable do
        if i ~= army and not a.civilian and not enemy then enemy = i end
    end
    local cdr = GetArmyAvatars()[1]
    local p = cdr:GetPosition()
    local size = SessionGetScenarioInfo().size
    local sx, sz = p[1] > size[1] / 2 and -1 or 1, p[3] > size[2] / 2 and -1 or 1
    local function at(dx, dz) return p[1] + sx * dx, p[3] + sz * dz end
    option(0, 0)
    WaitSeconds(1.5)
    check("the simulation's helper is there", heard.ready, "yes")

    -- off: nothing
    local x, z = at(40, 10)
    local tank = make(army, "uel0201", x, z, "tank")
    local engineer = make(army, "uel0105", x + 4, z, "engineer")
    local theirs = make(enemy, "url0107", x, z + 90, "theirs")
    local theirsId = theirs:GetEntityId()  -- (it may die meanwhile)
    local theirsId = theirs:GetEntityId()  -- (it may die meanwhile)
    health(tank, 0.2) health(engineer, 0.2) health(cdr, 0.3) health(theirs, 0.2)
    WaitSeconds(4)
    check("off: no order, nothing counted", kind(tank) .. " " .. Retreat.State.orders, "none 0")

    -- on, and nowhere to go (no factory, no station, no spot)
    option(40, 0)
    WaitSeconds(3)
    check("on, without a place to go: no order", kind(tank) .. " " .. Retreat.State.orders, "none 0")

    -- a factory: the tank goes before it; the engineer and the commander stay
    local fx, fz = at(0, 40)
    make(army, "ueb0101", fx, fz, "factory")
    WaitSeconds(2.5)
    check("a factory: the hurt tank goes there", kind(tank) .. " " .. tostring(toward(tank, fx, fz, 12)) .. " " .. known(tank), "Move true going")
    check("an engineer and the commander stay", kind(engineer) .. " " .. kind(cdr), "none none")
    check("one order so far", Retreat.State.orders, 1)
    WaitSeconds(3)
    check("and no second one while it is on its way", Retreat.State.orders, 1)

    -- the player's own order is obeyed, and it is left alone
    local ox, oz = at(50, 30)
    SelectUnits({ tank })
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    GetCamera("WorldCamera"):SnapTo({ ox, p[2], oz }, nil, 90)
    WaitSeconds(0.5)
    local s = view:Project({ ox, p[2], oz })
    moho64ui_MouseMove(s.x, s.y)
    WaitSeconds(0.2)
    moho64ui_MouseButton("Right", true, s.x, s.y)
    moho64ui_MouseButton("Right", false, s.x, s.y)
    WaitSeconds(6)
    check("the player's own order stands", tostring(toward(tank, fx, fz, 12)) .. " " .. known(tank) .. " " .. Retreat.State.orders, "false left 1")
    -- mended and hurt again: it goes again; the station goes before the nearer factory
    SelectUnits(nil)
    health(tank, 1)
    WaitSeconds(2.5)
    check("mended: forgotten", known(tank), "none")
    local stx, stz = at(0, 120)  -- (far enough that its drones do not mend the tank on the way)
    make(army, "xeb0104", stx, stz, "station")
    health(tank, 0.3)
    WaitSeconds(2.5)
    check("hurt again: it goes, to the engineering station", kind(tank) .. " " .. tostring(toward(tank, stx, stz, 12)) .. " " .. Retreat.State.orders, "Move true 2")

    -- the repair spot: what is on its way turns to it, arrives and gets no further order
    local rx, rz = at(30, 30)
    Retreat.SpotAt(rx, p[2], rz)
    check("the spot is set, and said", Retreat.Said, "Repair spot set: damaged units go there")
    WaitSeconds(2.5)
    check("the tank goes to the spot", kind(tank) .. " " .. tostring(toward(tank, rx, rz, 3)), "Move true")
    local waited = 0
    while kind(tank) ~= "none" and waited < 60 do WaitSeconds(0.5) waited = waited + 0.5 end
    WaitSeconds(5)
    local orders = Retreat.State.orders
    WaitSeconds(3)
    check("it arrives and stays", tostring(apart(tank, rx, rz) < 15) .. " " .. known(tank) .. " " .. kind(tank), "true there none")
    check("without another order", Retreat.State.orders, orders)

    -- commanders and engineers, when asked for
    option(40, 1)
    WaitSeconds(2.5)
    check("engineers let in: the engineer goes, the commander stays", kind(engineer) .. " " .. kind(cdr), "Move none")
    option(40, 2)
    WaitSeconds(2.5)
    check("commanders let in: the commander goes", kind(cdr) .. " " .. tostring(toward(cdr, rx, rz, 3)), "Move true")
    option(40, 0)

    -- aircraft: no platform, to the spot; with one, onto it, and off it mended
    local ax, az = at(70, 40)
    local bomber = make(army, "uea0103", ax, az, "bomber")
    health(bomber, 0.2)
    WaitSeconds(2.5)
    check("an aircraft without a platform: to the spot", kind(bomber) .. " " .. tostring(toward(bomber, rx, rz, 3)), "Move true")
    local padx, padz = at(20, 70)
    make(army, "ueb5202", padx, padz, "pad")
    local second = make(army, "uea0103", ax, az, "second")
    health(second, 0.2)
    WaitSeconds(2)
    check("with a platform: the Dock order", kind(second) .. " " .. known(second), "Dock going")
    waited = 0
    while (second:GetHealth() < second:GetMaxHealth() * 0.9 or bomber:GetHealth() < bomber:GetMaxHealth() * 0.9) and waited < 90 do
        WaitSeconds(1) waited = waited + 1
    end
    check("both aircraft are mended on it", tostring(second:GetHealth() >= second:GetMaxHealth() * 0.9) .. " " .. tostring(bomber:GetHealth() >= bomber:GetMaxHealth() * 0.9), "true true")
    WaitSeconds(2.5)
    LOG("TEST note: the aircraft after " .. waited .. " s, orders " .. Retreat.State.orders)
    check("and forgotten", known(second) .. " " .. known(bomber), "none none")

    -- the key does not turn aircraft away from their platform; one that is stopped on the way is left alone
    local planes = {}
    for i = 1, 4 do planes[i] = make(army, "uea0103", p[1] + sx * (110 + i * 4), p[3] + sz * 40, "plane" .. i) end
    for i = 1, 4 do health(planes[i], 0.2) end
    WaitSeconds(2)
    local function kinds()
        local out = ""
        for i = 1, 4 do out = out .. kind(planes[i]) .. " " .. known(planes[i]) .. " " end
        return out
    end
    check("four aircraft on their way to the platform", kinds(), "Dock going Dock going Dock going Dock going ")
    orders = Retreat.State.orders
    Retreat.SpotAt(rx + 30, p[2], rz)
    WaitSeconds(2)
    check("the key pressed meanwhile: they fly on", kinds() .. (Retreat.State.orders - orders), "Dock going Dock going Dock going Dock going 1")  -- (the one: the tank at the old spot)
    Retreat.SpotAt(rx + 30, p[2], rz)
    Retreat.SpotAt(rx, p[2], rz)
    SelectUnits({ planes[4] })
    IssueCommand("Stop")
    WaitSeconds(6)
    check("one that is stopped: left alone", kind(planes[4]) .. " " .. known(planes[4]), "none left")
    SelectUnits(nil)
    health(planes[4], 1)

    -- a ship with a place for one aircraft, sent off while one flies to it: that one is not forgotten
    -- (the platform is full, so the fifth and the sixth go to the cruiser / the spot)
    waited = 0
    while waited < 60 do  -- (the ones before mended and gone from the platform)
        local busy = false
        for _, row in moho64ui_RetreatHurt(1.1) do if row.way == 'air' and row.busy then busy = true end end
        if not busy then break end
        WaitSeconds(1)
        waited = waited + 1
    end
    local full = {}
    for i = 1, 4 do full[i] = make(army, "uea0103", padx + 3 * i, padz + 30, "full" .. i) end
    for i = 1, 4 do health(full[i], 0.2) end
    WaitSeconds(1.5)
    check("four aircraft to the platform's four places", kind(full[1]) .. kind(full[2]) .. kind(full[3]) .. kind(full[4]), "DockDockDockDock")
    local fifth = make(army, "uea0103", padx, padz + 40, "fifth")
    health(fifth, 0.2)
    WaitSeconds(1.5)
    check("a fifth aircraft while four are on their way to four places: to the spot", kind(fifth), "Move")
    local farx, farz = at(0, 100)
    local far = make(army, "ueb5202", farx, farz, "far")
    check("the second platform stands on dry land", far:GetPosition()[2] > 17.6, true)  -- (one under water is none)
    local sixth = make(army, "uea0103", padx, padz + 44, "sixth")
    health(sixth, 0.2)
    WaitSeconds(1.5)
    check("a second platform: the sixth goes to that one", kind(sixth) .. " " .. tostring(toward(sixth, farx, farz, 8)), "Dock true")
    ExecLuaInSim('RetreatKill', { far:GetEntityId() })
    WaitSeconds(5)
    check("its platform destroyed on the way: it goes on to the other or the spot", kind(sixth) ~= "none" or sixth:GetHealth() > sixth:GetMaxHealth() * 0.45, true)
    waited = 0
    while fifth:GetHealth() < fifth:GetMaxHealth() * 0.45 and waited < 90 do WaitSeconds(1) waited = waited + 1 end
    check("the fifth waits at the spot and gets its turn", fifth:GetHealth() >= fifth:GetMaxHealth() * 0.45, true)

    -- carried by a transport: what the player told it before still counts after
    local cargo = make(army, "uel0201", p[1] + sx * 95, p[3] + sz * 20, "cargo")
    local lift = make(army, "uea0107", p[1] + sx * 95, p[3] + sz * 26, "lift")
    health(cargo, 0.2)
    WaitSeconds(2)
    SelectUnits({ cargo })
    IssueCommand("Stop")
    WaitSeconds(5)
    check("a tank stopped on its way: left alone", kind(cargo) .. " " .. known(cargo), "none left")
    ExecLuaInSim('RetreatLoad', { lift:GetEntityId(), cargo:GetEntityId() })
    WaitSeconds(3)
    check("aboard: known still", known(cargo), "left")
    ExecLuaInSim('RetreatUnload', { lift:GetEntityId(), cargo:GetEntityId() })
    WaitSeconds(4)
    check("and set down it is left alone", kind(cargo) .. " " .. known(cargo), "none left")
    SelectUnits(nil)
    -- mended, and hurt again where the spot is: it stays there, and goes along with the spot (the Stop from before counts no more)
    health(cargo, 1)
    local dryx, dryz = at(50, 12)
    ExecLuaInSim('RetreatPut', { cargo:GetEntityId(), dryx, dryz })
    WaitSeconds(2.5)
    local here = cargo:GetPosition()
    Retreat.SpotAt(here[1] + 5, here[2], here[3])
    health(cargo, 0.2)
    WaitSeconds(4.5)
    check("hurt at the spot: it stays", kind(cargo) .. " " .. known(cargo), "none there")
    Retreat.SpotAt(rx, p[2], rz)
    WaitSeconds(2)
    check("the spot set elsewhere: it follows", kind(cargo) .. " " .. tostring(toward(cargo, rx, rz, 12)), "Move true")

    -- the order taken out of the queue (Shift+Ctrl, a right click on its mark) or dragged elsewhere: the player's word
    local function marked(key, dx, dz)
        local hx, hz = at(dx, dz)
        local unit = make(army, "uel0201", hx, hz, key)
        GetCamera("WorldCamera"):SnapTo({ rx, p[2], rz }, nil, 90)
        health(unit, 0.2)
        WaitSeconds(2)
        check(key .. ": on its way", kind(unit) .. " " .. known(unit), "Move going")
        SelectUnits({ unit })
        moho64ui_Key(306, "Shift", "down")
        local mark = first(unit) and first(unit).position or { rx, p[2], rz }
        local m = view:Project(mark)
        moho64ui_MouseMove(m.x, m.y)
        WaitSeconds(0.3)
        check(key .. ": its mark is under the mouse", moho64ui_OrderGraph().hovered ~= nil, true)
        return unit, m
    end
    local out, mark = marked("removed", 72, 30)
    moho64ui_MouseButton("Right", true, mark.x, mark.y, "Shift Ctrl")
    moho64ui_MouseButton("Right", false, mark.x, mark.y, "Shift Ctrl")
    moho64ui_Key(306, "", "up")
    WaitSeconds(6)
    check("taken out: no order, and left alone", kind(out) .. " " .. known(out), "none left")
    local moved, from = marked("dragged", 72, 34)
    local tox, toz = at(52, 22)
    local to = view:Project({ tox, p[2], toz })
    moho64ui_MouseButton("Left", true, from.x, from.y, "Shift")
    WaitSeconds(0.1)
    moho64ui_MouseMove((from.x + to.x) / 2, (from.y + to.y) / 2)
    WaitSeconds(0.1)
    moho64ui_MouseMove(to.x, to.y)
    WaitSeconds(0.2)
    moho64ui_MouseButton("Left", false, to.x, to.y, "Shift")
    moho64ui_Key(306, "", "up")
    WaitSeconds(2)
    check("dragged: it goes where the player drags it, and counts as his", tostring(toward(moved, tox, toz, 8)) .. " " .. known(moved), "true left")
    SelectUnits(nil)

    -- units that blow themselves up, and what is not ours
    local beetle = make(army, "xrl0302", x, z + 6, "beetle")
    health(beetle, 0.2)
    WaitSeconds(3)
    check("a Fire Beetle stays", kind(beetle) .. " " .. known(beetle), "none none")
    check("nobody else's unit is touched", known(theirsId), "none")

    -- ships: the spot in the water, not the one on land
    local wx, wz
    for gx = 40, size[1] - 40, 16 do
        for gz = 40, size[2] - 40, 16 do
            if not wx then
                local all = true
                for dx = -16, 64, 16 do
                    for dz = -16, 16, 16 do all = all and moho64ui_RetreatInWater(gx + dx, gz + dz) end
                end
                if all then wx, wz = gx, gz end
            end
        end
    end
    check("the map has water", wx ~= nil, true)
    if wx then
        local ship = make(army, "ues0103", wx, wz, "ship")
        health(ship, 0.3)
        WaitSeconds(2.5)
        check("a ship does not go to the spot on land (and has no naval factory)", kind(ship), "none")
        Retreat.SpotAt(wx + 48, 0, wz)
        check("a spot in the water is one for ships", Retreat.Said, "Repair spot set: damaged ships go there")
        WaitSeconds(2.5)
        check("the ship goes there", kind(ship) .. " " .. tostring(toward(ship, wx + 48, wz, 3)), "Move true")
        check("the tank stays at its own", known(tank), "there")
        -- kept in a saved game
        local saved = Retreat.ToSave()
        Retreat.SpotAt(wx + 50, 0, wz)
        check("pressed near it: taken away", Retreat.Said .. " " .. tostring(Retreat.State.sea), "Repair spot taken away false")
        Retreat.State.units = {}
        Retreat.FromSave(saved)
        check("the saved game brings it back", Retreat.State.sea and Retreat.State.sea.x, wx + 48)
        check("and what the units were told", known(moved) .. " " .. known(tank), "left there")
        -- what moves on land and water, and aircraft: the ships' spot only where there is nothing else, however near it is
        local hover = make(army, "uel0203", wx + 20, wz + 6, "hover")
        health(hover, 0.2)
        WaitSeconds(2.5)
        check("an amphibious tank beside the ships' spot: to the one on land", kind(hover) .. " " .. tostring(toward(hover, rx, rz, 3)), "Move true")
        Retreat.SpotAt(rx, p[2], rz)
        check("the spot on land taken away", tostring(Retreat.State.land) .. " " .. tostring(Retreat.State.sea and Retreat.State.sea.x == wx + 48), "false true")
        WaitSeconds(2.5)
        check("only the ships' spot: to the engineering station", kind(hover) .. " " .. tostring(toward(hover, stx, stz, 12)), "Move true")
        ExecLuaInSim('RetreatKill', { heard.pad })
        WaitSeconds(1)
        local flyer = make(army, "uea0103", wx + 20, wz, "flyer")
        health(flyer, 0.2)
        WaitSeconds(2.5)
        check("an aircraft without a platform: to the station too", kind(flyer) .. " " .. tostring(toward(flyer, stx, stz, 12)), "Move true")
        ExecLuaInSim('RetreatKill', { heard.station })
        ExecLuaInSim('RetreatKill', { heard.factory })
        WaitSeconds(1)
        local last = make(army, "uel0203", wx + 16, wz + 6, "last")
        health(last, 0.2)
        WaitSeconds(2.5)
        check("nothing else left: to the ships' spot", kind(last) .. " " .. tostring(toward(last, wx + 48, wz, 3)), "Move true")
    end

    -- off again: forgotten, no marks, and the spot says so
    option(0, 0)
    WaitSeconds(2.5)
    orders = Retreat.State.orders
    health(tank, 0.1)
    WaitSeconds(3)
    check("off again: no order", Retreat.State.orders .. " " .. known(tank), orders .. " none")
    Retreat.SpotAt(rx + 60, p[2], rz)
    check("a spot set while it is off says so", Retreat.Said, "Repair spot set, but Retreat to Repair is off: turn it on in the Options")
    LOG("TEST done: " .. failed .. " failed")
end)
