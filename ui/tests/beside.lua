-- What the original shows and does with the mouse over the world, beside ours (the list "beside the original", 31 December 2026):
-- 1. the unit panel's numbers (GetRolloverInfo, 0x8421f0): the player's own unit whole; every other army's is a blip: what it is, its
--    health while it is seen, no kills, -1 for economy, fuel, shield and work, no unit handed over; and the game's own panel takes
--    each of these answers without an error, a remembered building's too; with no focus army (a watcher) every unit is told whole;
-- 2. the box: while it is drawn the units it would take carry the selected ones' marks (0x864e6c, 0x7fd5c0), nothing is selected yet,
--    the release takes the same ones; a box once more than 4 pixels wide stays one (0x864e34); its field is dark, its frame two pixels;
-- 3. with Shift held the build orders' sites are outlined in blue, in a build mode or not (0x86ed8e);
-- 4. the mark under the mouse: a unit on its factory's pad gives it to the factory (0x86fe6d).
-- The world is drawn, cheats on:  game beside session_ai_cheats.lua beside 12000
-- With /box the last thing is a box left open round the units, Shift down (for --screenshot).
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
local function marks()
    local _, _, m = moho64ui_HandedGhosts()
    return m or {selected = {}}
end
local function marked(id)
    for _, s in marks().selected do
        if s == id then return true end
    end
    return false
end

-- (an older program has no such question: the panel's answer then)
local hovered = rawget(_G, 'moho64ui_HoveredUnit') or function() return (GetRolloverInfo() or {}).entityId end

ForkThread(function()
    WaitSeconds(6)
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local panel = import("/lua/ui/game/unitview.lua")
    local cam = GetCamera("WorldCamera")
    local me = GetArmyAvatars()[1]
    local p = me:GetPosition()
    local army = GetFocusArmy()
    ExecLuaInSim('dofile', 'ui/tests/orders_sim.lua')
    WaitSeconds(0.5)
    local function make(whose, bp, x, z, key) return ask('OrdersMake', {whose, bp, x, z, key}, key) end
    local function look(x, z, zoom)
        cam:SnapTo({x, p[2], z}, nil, zoom)
        WaitSeconds(0.7)
    end
    local function hover(id)
        local u = GetUnitById(id)
        if not u then return {} end
        local s = view:Project(u:GetPosition())
        moho64ui_MouseMove(s[1], s[2])
        WaitSeconds(0.4)
        return GetRolloverInfo() or {}
    end
    local function told(info)
        local t = {}
        for _, k in {'blueprintId', 'health', 'kills', 'fuelRatio', 'shieldRatio', 'workProgress', 'massProduced', 'massRequested', 'entityId'} do
            table.insert(t, k .. "=" .. tostring(info[k]))
        end
        return table.concat(t, " ")
    end
    local function takes(what, info)
        local ok, err = pcall(panel.UpdateWindow, info)
        check(what .. ": the game's panel takes it", ok, ok or err)
    end

    -- 1. the panel's numbers
    local x, z = p[1], p[3] + 14
    local mine = make(army, 'uel0201', x - 6, z, "mine")
    -- (the enemy's away from the commander and the tank, who would shoot them: an engineer of ours sees them there)
    local ex = p[1] + (p[1] > 256 and -50 or 50)
    local theirs = make(2, 'uel0105', ex, z, "theirs")       -- (an engineer: it does not shoot)
    local dome = make(2, 'ueb1201', ex + 6, z + 8, "dome")   -- (a power generator: it makes energy)
    make(army, 'uel0105', ex + 6, z + 2, "eyes")
    WaitSeconds(1.5)
    look(x, z, 60)
    local info = hover(mine)
    check("the own tank is told whole", info.entityId == mine and info.userUnit ~= nil and info.health ~= nil and info.fuelRatio ~= nil, told(info))
    takes("the own tank", info)
    look(ex, z + 4, 60)
    for id, bp in {[theirs] = 'uel0105', [dome] = 'ueb1201'} do
        info = hover(id)
        check("the enemy's " .. bp .. ": what it is and its health", info.blueprintId == bp and (info.health or 0) > 0 and info.maxHealth ~= nil, told(info))
        check("the enemy's " .. bp .. ": no unit handed over", info.userUnit == nil and info.entityId == nil, tostring(info.userUnit) .. " " .. tostring(info.entityId))
        check("the enemy's " .. bp .. ": no live number", info.kills == 0 and info.fuelRatio == -1 and info.shieldRatio == -1 and info.workProgress == -1
            and info.energyProduced == -1 and info.massProduced == -1 and info.energyConsumed == -1 and info.massRequested == 0, told(info) .. " " .. tostring(info.energyProduced))
        takes("the enemy's " .. bp, info)
        check("the enemy's " .. bp .. ": the pings' own question names it", hovered() == id, hovered())
    end
    -- a watcher (no focus army, as in a replay's "all armies") is told of everybody whole
    ConExecute("SetFocusArmy -1")
    WaitSeconds(0.5)
    check("no focus army", GetFocusArmy() == -1, GetFocusArmy())
    for id, bp in {[theirs] = 'uel0105', [dome] = 'ueb1201'} do
        info = hover(id)
        check("a watcher over " .. bp .. ": told whole", info.entityId == id and info.userUnit ~= nil and info.fuelRatio ~= nil
            and info.energyProduced ~= nil and info.energyProduced >= 0, told(info) .. " " .. tostring(info.energyProduced))
        takes("a watcher over " .. bp, info)
    end
    ConExecute("SetFocusArmy " .. army - 1)
    WaitSeconds(0.5)
    check("the focus army back", GetFocusArmy() == army, GetFocusArmy())
    -- a building seen once: ours beside it dies
    local far
    for i = 0, 15 do  -- (on dry land, 80 from the commander: the map's water stands lower than his feet)
        local fx, fz = p[1] + 80 * math.cos(i * 0.39), p[3] + 80 * math.sin(i * 0.39)
        if not far and (tonumber(ask('OrdersHeight', {"far", fx, fz}, "height_far") or "") or 0) > p[2] - 0.6 then far = {fx, fz} end
    end
    check("dry land for a building seen once", far ~= nil, far and far[1] .. " " .. far[2])
    far = far or {p[1] + 80, p[3]}
    local kept = make(2, 'ueb1201', far[1], far[2], "kept")
    make(army, 'uel0105', far[1] + 6, far[2] + 6, "scout")
    WaitSeconds(2)
    ask('OrdersKill', "scout", "killed")
    WaitSeconds(3)
    look(far[1], far[2], 60)
    info = hover(kept)
    check("a remembered building: what it is, no health", info.blueprintId == 'ueb1201' and info.health == nil, told(info))
    check("a remembered building: -1 for fuel, shield and work", info.fuelRatio == -1 and info.shieldRatio == -1 and info.workProgress == -1, told(info))
    takes("a remembered building", info)

    -- 2. the box
    x, z = p[1] - 2, p[3] - 16
    local tanks = {}
    for i = 1, 3 do tanks[i] = make(army, 'uel0201', x + i * 3, z, "tank" .. i) end
    WaitSeconds(1)
    look(x + 6, z, 60)
    SelectUnits(nil)
    local a, b = view:Project({x + 1, p[2], z - 2}), view:Project({x + 11, p[2], z + 2})
    local x0, y0, x1, y1 = math.floor(a[1]), math.floor(a[2]), math.floor(b[1]), math.floor(b[2])
    moho64ui_MouseMove(x0, y0)
    WaitFrames(1)
    -- (the colours: the pixels without the box, then with it; the box lies over the world's picture)
    local function rgb(x, y)
        local s = moho64ui_PixelAt(x, y) or "00000000"
        local t = {}
        for i = 1, 3 do t[i] = tonumber(string.sub(s, 1 + 2 * i, 2 + 2 * i), 16) end
        return t
    end
    local px = {field = {math.floor((x0 + x1) / 2), y0 + 4}, out = {x0 + 20, y0 - 1}, on = {x0 + 20, y0}, past = {x0 + 20, y0 - 2}, inside = {x0 + 20, y0 + 1}}
    local before, with = {}, {}
    for k, v in px do before[k] = rgb(v[1], v[2]) end
    moho64ui_MouseButton("Left", true, x0, y0)
    moho64ui_MouseMove(x1, y1)
    WaitSeconds(0.3)
    check("in the open box each of the three tanks has its mark", marked(tanks[1]) and marked(tanks[2]) and marked(tanks[3]),
        table.concat(marks().selected, " ") .. " of " .. table.concat(tanks, " "))
    check("and nothing is selected yet", table.getn(GetSelectedUnits() or {}) == 0, table.getn(GetSelectedUnits() or {}))
    for k, v in px do with[k] = rgb(v[1], v[2]) end
    local dark, light = 48 / 255, 160 / 255
    local function near(k, darkened, framed)
        for i = 1, 3 do
            local want = before[k][i]
            if darkened then want = want * (1 - dark) end
            if framed then want = want * (1 - light) + 255 * light end
            if math.abs(want - with[k][i]) > 6 then return false end
        end
        return true
    end
    local function list(t) return t[1] .. "," .. t[2] .. "," .. t[3] end
    local function said(k) return k .. " " .. list(before[k]) .. " -> " .. list(with[k]) end
    check("the box's field is darkened by a fifth", near("field", true, false) and near("inside", true, false), said("field") .. "; " .. said("inside"))
    check("its frame is two pixels, one out and one in", near("out", false, true) and near("on", true, true) and near("past", false, false),
        said("past") .. "; " .. said("out") .. "; " .. said("on"))
    moho64ui_MouseButton("Left", false, x1, y1)
    WaitSeconds(0.3)
    check("the release takes the same three", table.getn(GetSelectedUnits() or {}) == 3, table.getn(GetSelectedUnits() or {}))
    SelectUnits(nil)
    -- out and back to where it began, a little beside a tank: a click there takes the tank (the player's pixels round its body),
    -- the box, once drawn, stays one and takes nothing
    look(x + 6, z, 40)
    local s = view:Project(GetUnitById(tanks[3]):GetPosition())
    local beside
    for d = 0, 80 do
        moho64ui_MouseMove(s[1] + d, s[2])
        WaitFrames(2)
        if hovered() ~= tanks[3] then break end
        beside = s[1] + d - 3
    end
    check("the mouse finds the tank from beside it", beside ~= nil and beside > s[1], beside and beside - s[1])
    local function press(wander)
        SelectUnits(nil)
        moho64ui_MouseMove(beside, s[2])
        WaitSeconds(0.6)  -- (no double click with the last one)
        moho64ui_MouseButton("Left", true, beside, s[2])
        if wander then
            moho64ui_MouseMove(beside + 30, s[2] + 30)
            WaitFrames(1)
            moho64ui_MouseMove(beside + 2, s[2] + 2)
            WaitFrames(1)
            moho64ui_MouseButton("Left", false, beside + 2, s[2] + 2)
        else
            moho64ui_MouseButton("Left", false, beside, s[2])
        end
        WaitSeconds(0.2)
        return table.getn(GetSelectedUnits() or {})
    end
    local plain, wandered = press(false), press(true)
    check("a click beside the tank takes it", plain == 1, plain)
    check("a box drawn out and back there is no click", wandered == 0, wandered)
    SelectUnits(nil)

    -- the key for "the same kind": every one on the map, not only those on the screen (0x866083)
    SelectUnits({GetUnitById(tanks[1])})
    look(p[1] + 60, p[3] - 60, 40)
    ConExecute("UI_ExpandCurrentSelection")
    WaitSeconds(0.2)
    check("the same kind: every one, also off the screen", table.getn(GetSelectedUnits() or {}) == 4, table.getn(GetSelectedUnits() or {}))
    SelectUnits(nil)
    -- (but nothing that is still being built)
    local power = make(army, 'ueb1101', p[1] + 24, p[3] + 20, "power")
    local half = ask('OrdersHalfBuilt', {army, p[1] + 34, p[3] + 20, 'ueb1101'}, "halfbuilt")
    WaitSeconds(0.5)
    SelectUnits({GetUnitById(power)})
    ConExecute("UI_ExpandCurrentSelection")
    WaitSeconds(0.2)
    check("one still being built stays out", half ~= nil and half ~= "none" and table.getn(GetSelectedUnits() or {}) == 1,
        table.getn(GetSelectedUnits() or {}) .. ", half built " .. tostring(half))
    SelectUnits(nil)

    -- 3. Shift: the build orders' sites, nothing selected, no build mode
    local builder = make(army, 'uel0105', p[1] + 20, p[3] - 20, "builder")
    WaitSeconds(1)
    SelectUnits({GetUnitById(builder)})
    local sx, sz = math.floor(p[1]) + 40.5, math.floor(p[3]) - 40.5
    look(sx, sz, 60)
    local commandmode = import("/lua/ui/game/commandmode.lua")
    commandmode.StartCommandMode("build", {name = 'ueb1101'})
    for i = 0, 1 do
        local at = view:Project({sx + i * 8, p[2], sz})
        moho64ui_MouseMove(at[1], at[2])
        WaitSeconds(0.2)
        moho64ui_Key(306, "Shift", "down")
        moho64ui_MouseButton("Left", true, at[1], at[2], "Shift")
        WaitFrames(1)
        moho64ui_MouseButton("Left", false, at[1], at[2], "Shift")
        WaitSeconds(0.2)
        moho64ui_Key(306, "", "up")
    end
    commandmode.EndCommandMode(true)
    SelectUnits(nil)
    WaitSeconds(0.5)
    local _, sites = moho64ui_BuildGhosts()
    check("no outlines without Shift and without a build mode", table.getn(sites) == 0, table.getn(sites))
    moho64ui_Key(306, "Shift", "down")
    WaitSeconds(0.3)
    _, sites = moho64ui_BuildGhosts()
    check("Shift held: the ordered buildings' sites are outlined", table.getn(sites) >= 1, table.getn(sites))
    moho64ui_Key(306, "", "up")
    WaitSeconds(0.3)
    _, sites = moho64ui_BuildGhosts()
    check("Shift up: gone again", table.getn(sites) == 0, table.getn(sites))

    -- 4. the mark on a factory's pad
    local factory = make(army, 'ueb0101', p[1] - 24, p[3] - 4, "factory")
    WaitSeconds(1)
    SelectUnits({GetUnitById(factory)})
    IssueBlueprintCommand("UNITCOMMAND_BuildFactory", "uel0105", 1)
    SelectUnits(nil)
    look(p[1] - 24, p[3] - 4, 40)
    local over
    local since = GetSystemTimeSeconds()
    while GetSystemTimeSeconds() - since < 20 do
        local f = GetUnitById(factory)
        local work = f and f:GetFocus()
        if work then
            hover(work:GetEntityId())
            over = marks().hover
            break
        end
        WaitSeconds(0.2)
    end
    check("a unit on the pad: the mark is the factory's", over == factory, tostring(over) .. ", the factory " .. tostring(factory))

    local keep = HasCommandLineArg("/box")
    if keep then
        look(x + 6, z, 60)
        moho64ui_MouseMove(x0, y0)
        WaitFrames(1)
        moho64ui_MouseButton("Left", true, x0, y0)
        moho64ui_MouseMove(x1, y1)
        WaitSeconds(0.3)
    end
    LOG("TEST done: " .. failed .. " failed")
    if keep then ConExecute("exit") else ExitGame() end
end)
