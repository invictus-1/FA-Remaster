-- A selection box over symbols (the view far out, no models): it takes the units whose symbol it touches; a building still being
-- built and an aircraft inside a carrier have no symbol, so the box does not take them (nor does a click where they are).
-- The world is drawn, cheats on:  game box_symbols session_ai_cheats.lua box_symbols 20000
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

ForkThread(function()
    WaitSeconds(6)
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local cam = GetCamera("WorldCamera")
    local p = GetArmyAvatars()[1]:GetPosition()
    local army = GetFocusArmy()
    ExecLuaInSim('dofile', 'ui/tests/orders_sim.lua')
    WaitSeconds(0.5)
    local function make(bp, x, z, key) return ask('OrdersMake', {army, bp, x, z, key}, key) end
    local x, z = p[1] + 34, p[3] + 20
    local tank = make('uel0201', x - 20, z, "tank")
    local carrier = make('uaa0310', x + 20, z, "carrier")
    local craft = make('uea0101', x + 20, z + 12, "craft")
    ask('OrdersEconomy', {army, 20000, 20000}, "economy")
    local half = "none"  -- (the ground is not level everywhere)
    for _, dz in {0, 14, -14, 28, -28} do
        half = string.gsub(ask('OrdersHalfBuilt', {army, x, z + dz, 'ueb1101'}, "halfbuilt") or "none", " .*", "")
        if half ~= "none" then break end
    end
    WaitSeconds(2)
    check("all four are there", half ~= "none" and GetUnitById(tank) and GetUnitById(carrier) and GetUnitById(craft) and GetUnitById(half) and true or false, half)
    check("the aircraft is stored", ask('OrdersStore', {carrier, craft}, "stored_" .. craft) == "1", facts["stored_" .. craft])
    WaitSeconds(1)
    local function selected()
        local t = {}
        for _, u in GetSelectedUnits() or {} do t[u:GetEntityId()] = true end
        return t
    end
    local function names(t)
        local s = ""
        for id, what in {[tank] = "tank", [carrier] = "carrier", [craft] = "aircraft", [half] = "half-built"} do if t[id] then s = s .. what .. " " end end
        return s
    end
    local function box(x0, y0, x1, y1)
        SelectUnits(nil)
        moho64ui_MouseMove(x0, y0)
        WaitSeconds(0.2)
        moho64ui_MouseButton("Left", true, x0, y0)
        for i = 1, 5 do moho64ui_MouseMove(x0 + (x1 - x0) * i / 5, y0 + (y1 - y0) * i / 5) WaitSeconds(0.05) end
        moho64ui_MouseButton("Left", false, x1, y1)
        WaitSeconds(0.4)
        return selected()
    end
    for _, zoom in {90, 500} do
        local name = zoom < 100 and "models" or "symbols"
        cam:SnapTo({x, p[2], z}, nil, zoom)
        WaitSeconds(1)
        local at = {}
        for _, id in {tank, carrier, half} do at[id] = view:Project(GetUnitById(id):GetPosition()) end
        local top, bottom = math.min(at[tank][2], at[half][2], at[carrier][2]) - 12, math.max(at[tank][2], at[half][2], at[carrier][2]) + 12
        local got = box(at[tank][1] - 12, top, at[carrier][1] + 12, bottom)
        check(name .. ": the box takes the tank and the carrier", got[tank] and got[carrier] and true or false, names(got))
        check(name .. ": not the aircraft inside", not got[craft], names(got))
        check(name .. ": not the building still being built", not got[half], names(got))
        got = box(at[half][1] - 7, at[half][2] - 7, at[half][1] + 7, at[half][2] + 7)
        check(name .. ": a box round the unfinished building alone takes nothing", names(got) == "", names(got))
        got = box(at[tank][1] - 7, at[tank][2] - 7, at[tank][1] - 1, at[tank][2] - 1)
        check(name .. ": a box that only touches the tank takes it", got[tank] == true, names(got))
        moho64ui_MouseMove(at[half][1], at[half][2])
        WaitSeconds(0.4)
        LOG("BOX " .. name .. " under the mouse over the unfinished building: " .. tostring((GetRolloverInfo() or {}).blueprintId))
    end
    LOG("TEST done: " .. failed .. " failed")
    ExitGame()
end)
