-- A radar jammer's false blips in the interface (every unit not of the focus army reaches the original's interface as a blip, and
-- nothing tells a false one apart until the army has seen through it): with a radar of ours in reach and nobody who sees it, an
-- enemy field engineer (its jammer: five false blips) stands among blips of its own; the mouse finds a false one, the panel says
-- "unknown" and no more, the right click over it is an attack, the order names the false blip and the simulation takes it; once
-- something of ours sees the places, the known false ones are gone from the mouse.
-- The world is drawn (the mouse finds a blip by its icon), cheats on:  game jammer session_ai_cheats.lua jammer 12000
local failed = 0
local function check(what, ok, got)
    if ok then
        LOG("TEST ok   " .. what .. ": " .. tostring(got))
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": " .. tostring(got))
    end
end
local facts = {}
AddConsoleOutputReciever(function(text)
    local _, _, k, v = string.find(text, "^ORDERS (%S+) (.*)$")
    if k then facts[k] = v end
end)
local function ask(fn, arg, key)
    facts[key] = nil
    ExecLuaInSim(fn, arg)
    local since = GetSystemTimeSeconds()
    while not facts[key] and GetSystemTimeSeconds() - since < 30 do WaitSeconds(0.1) end
    return facts[key]
end
local issued = {}
local commandmode = import("/lua/ui/game/commandmode.lua")
local onIssued = commandmode.OnCommandIssued
commandmode.OnCommandIssued = function(command)
    table.insert(issued, command)
    return onIssued(command)
end

ForkThread(function()
    WaitSeconds(6)
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local cam = GetCamera("WorldCamera")
    local p = GetArmyAvatars()[1]:GetPosition()
    local army = GetFocusArmy()
    ExecLuaInSim('dofile', 'ui/tests/orders_sim.lua')
    WaitSeconds(0.5)
    local function make(whose, bp, x, z, key) return ask('OrdersMake', {whose, bp, x, z, key}, key) end
    ask('OrdersEconomy', {army, 20000, 20000}, "economy")
    make(army, 'ueb1301', p[1] + 12, p[3] + 12, "power")
    make(army, 'ueb3201', p[1] - 12, p[3] + 12, "radar")
    local tank = make(army, 'uel0201', p[1], p[3] + 10, "tank")
    WaitSeconds(3)
    check("no false blips yet", table.getn(moho64ui_FalseBlips()) == 0, table.getn(moho64ui_FalseBlips()))
    local ex, ez = p[1] + (p[1] > 256 and -80 or 80), p[3]
    local jammer = make(2, 'xel0209', ex, ez, "jammer")
    WaitSeconds(4)
    local fakes = moho64ui_FalseBlips()
    check("the jammer's false blips are there", table.getn(fakes) >= 3, table.getn(fakes))
    cam:SnapTo({ex, p[2], ez}, nil, 160)
    WaitSeconds(1)
    SelectUnits({GetUnitById(tank)})
    WaitSeconds(0.3)
    -- one that stands apart from the others and the jammer on the screen
    local places = {}
    for _, f in fakes do places[f[1]] = view:Project({f[2], f[3], f[4]}) end
    local own = GetUnitById(jammer)
    if own then places[jammer] = view:Project(own:GetPosition()) end
    local pick
    for _, f in fakes do
        local s, near = places[f[1]], 1e9
        for id, o in places do
            if id ~= f[1] then near = math.min(near, math.max(math.abs(o[1] - s[1]), math.abs(o[2] - s[2]))) end
        end
        if near > 25 and (not pick or near > pick.near) then pick = {id = f[1], near = near} end
    end
    check("one of them stands apart", pick ~= nil, pick and pick.id .. " by " .. pick.near)
    if pick then
        local at
        for _, f in moho64ui_FalseBlips() do if f[1] == pick.id then at = view:Project({f[2], f[3], f[4]}) end end
        at = at or places[pick.id]
        moho64ui_MouseMove(at[1], at[2])
        WaitSeconds(0.3)
        local info = GetRolloverInfo() or {}
        check("the mouse finds it", info.blueprintId ~= nil, tostring(info.blueprintId))
        check("the panel says unknown and no health", info.blueprintId == "unknown" and info.health == nil and info.userUnit == nil, tostring(info.blueprintId) .. " " .. tostring(info.health))
        -- and the jammer itself, as unknown as they are: nothing differs that a script can ask
        local function asked(id)
            local u, h = GetUnitById(id), GetRolloverInfo() or {}
            local keys = {}
            for k in h do table.insert(keys, tostring(k)) end
            table.sort(keys)
            return "hovered " .. tostring(moho64ui_HoveredUnit()) .. ", most health " .. (u and u:GetMaxHealth() or "-") .. ", health " .. (u and u:GetHealth() or "-") ..
                ", told " .. table.concat(keys, " ") .. ", name " .. tostring(h.blueprintId)
        end
        local false1, real = asked(pick.id)
        if own then
            local o = view:Project(own:GetPosition())
            moho64ui_MouseMove(o[1], o[2])
            WaitSeconds(0.3)
            real = asked(jammer)
            moho64ui_MouseMove(at[1], at[2])
            WaitSeconds(0.3)
        end
        check("the jammer itself tells the same", false1 == real, tostring(false1) .. " / " .. tostring(real))
        check("the right click is an attack", view:GetRightMouseButtonOrder() == "RULEUCC_Attack", view:GetRightMouseButtonOrder())
        issued = {}
        moho64ui_MouseButton("Right", true, at[1], at[2])
        moho64ui_MouseButton("Right", false, at[1], at[2])
        WaitSeconds(0.5)
        local c = issued[table.getn(issued)] or {}
        check("the order names it", c.CommandType == "Attack" and tostring((c.Target or {}).EntityId) == pick.id, tostring(c.CommandType) .. " " .. tostring((c.Target or {}).EntityId))
        WaitSeconds(0.5)
        local q = ask('OrdersQueue', tank, "queue_" .. tank)
        check("the simulation holds the order", q ~= nil and q ~= "empty" and string.find(q, "^10:") ~= nil, q)
    end
    -- a gun of ours that aims at one, then at the other: its panel names the target "unknown" both times, and no more
    if pick and own then
        local gx, gz = p[1], p[3] - 15
        local gun = make(army, 'ueb2303', gx, gz, "gun")
        WaitSeconds(2)
        local function aimed(id)
            cam:SnapTo({ex, p[2], ez}, nil, 160)
            WaitSeconds(0.5)
            local at = GetUnitById(id) and view:Project(GetUnitById(id):GetPosition())
            if not at then return "gone" end
            SelectUnits({GetUnitById(gun)})
            WaitSeconds(0.3)
            issued = {}
            moho64ui_MouseMove(at[1], at[2])
            WaitSeconds(0.3)
            moho64ui_MouseButton("Right", true, at[1], at[2])
            moho64ui_MouseButton("Right", false, at[1], at[2])
            WaitSeconds(0.3)
            local ordered = tostring(((issued[1] or {}).Target or {}).EntityId)
            cam:SnapTo(GetUnitById(gun):GetPosition(), nil, 40)
            WaitSeconds(0.5)
            local s = view:Project(GetUnitById(gun):GetPosition())
            local told = "no target told"
            for i = 1, 24 do
                moho64ui_MouseMove(s[1] + math.mod(i, 2), s[2])
                WaitSeconds(0.25)
                local f = (GetRolloverInfo() or {}).focus
                if f then
                    told = ""
                    for k, v in f do told = told .. tostring(k) .. "=" .. tostring(v) .. " " end
                end
            end
            SelectUnits({GetUnitById(gun)})
            IssueCommand("Stop")
            WaitSeconds(1)
            return told, ordered == tostring(id)
        end
        local real, realOrdered = aimed(jammer)
        local fake, fakeOrdered = aimed(pick.id)
        check("the gun was ordered at both", realOrdered and fakeOrdered, tostring(realOrdered) .. " " .. tostring(fakeOrdered))
        check("aiming at the false one its panel tells what it tells of the real one", fake == real and real == "blueprintId=unknown ", tostring(fake) .. " / " .. tostring(real))
    end
    -- seen through: eyes of ours among them
    for i = 0, 3 do make(army, 'uea0101', ex + math.cos(i * 1.57) * 12, ez + math.sin(i * 1.57) * 12, "eyes" .. i) end
    WaitSeconds(3)
    check("seen through, they are gone", table.getn(moho64ui_FalseBlips()) == 0, table.getn(moho64ui_FalseBlips()) .. " of " .. table.getn(fakes))
    LOG("TEST done: " .. failed .. " failed")
    ExitGame()
end)
