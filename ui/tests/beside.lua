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
    local theirs = make(2, 'uel0105', x + 6, z, "theirs")       -- (an engineer: it does not shoot)
    local dome = make(2, 'ueb1201', x + 12, z + 8, "dome")      -- (a power generator: it makes energy)
    WaitSeconds(1.5)
    look(x, z, 60)
    local info = hover(mine)
    check("the own tank is told whole", info.entityId == mine and info.userUnit ~= nil and info.health ~= nil and info.fuelRatio ~= nil, told(info))
    takes("the own tank", info)
    for id, bp in {[theirs] = 'uel0105', [dome] = 'ueb1201'} do
        info = hover(id)
        check("the enemy's " .. bp .. ": what it is and its health", info.blueprintId == bp and (info.health or 0) > 0 and info.maxHealth ~= nil, told(info))
        check("the enemy's " .. bp .. ": no unit handed over", info.userUnit == nil and info.entityId == nil, tostring(info.userUnit) .. " " .. tostring(info.entityId))
        check("the enemy's " .. bp .. ": no live number", info.kills == 0 and info.fuelRatio == -1 and info.shieldRatio == -1 and info.workProgress == -1
            and info.energyProduced == -1 and info.massProduced == -1 and info.energyConsumed == -1 and info.massRequested == 0, told(info) .. " " .. tostring(info.energyProduced))
        takes("the enemy's " .. bp, info)
    end
    -- a watcher (no focus army, as in a replay's "all armies") is told of everybody whole
    ConExecute("SetFocusArmy -1")
    WaitSeconds(0.5)
    check("no focus army", GetFocusArmy() == -1, GetFocusArmy())
    for id, bp in {[mine] = 'uel0201', [theirs] = 'uel0105', [dome] = 'ueb1201'} do
        info = hover(id)
        check("a watcher over " .. bp .. ": told whole", info.entityId == id and info.userUnit ~= nil and info.fuelRatio ~= nil
            and info.energyProduced ~= nil and info.energyProduced >= 0, told(info) .. " " .. tostring(info.energyProduced))
        takes("a watcher over " .. bp, info)
    end
    ConExecute("SetFocusArmy " .. army - 1)
    WaitSeconds(0.5)
    check("the focus army back", GetFocusArmy() == army, GetFocusArmy())
    -- a building seen once: ours beside it dies
    local far = {p[1] + (p[1] > 256 and -75 or 75), p[3] + (p[3] > 256 and -75 or 75)}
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
    moho64ui_MouseButton("Left", true, x0, y0)
    moho64ui_MouseMove(x1, y1)
    WaitSeconds(0.3)
    check("in the open box each of the three tanks has its mark", marked(tanks[1]) and marked(tanks[2]) and marked(tanks[3]),
        table.concat(marks().selected, " ") .. " of " .. table.concat(tanks, " "))
    check("and nothing is selected yet", table.getn(GetSelectedUnits() or {}) == 0, table.getn(GetSelectedUnits() or {}))
    local field = moho64ui_PixelAt(math.floor((x0 + x1) / 2), y0 + 4)
    local out, on, past = moho64ui_PixelAt(x0 + 20, y0 - 1), moho64ui_PixelAt(x0 + 20, y0), moho64ui_PixelAt(x0 + 20, y0 - 2)
    check("the box's field is dark", field == "30000000", field)
    check("its frame is two pixels, one out and one in", out == on and out ~= past and out ~= field, tostring(past) .. " | " .. tostring(out) .. " " .. tostring(on) .. " | " .. tostring(field))
    moho64ui_MouseButton("Left", false, x1, y1)
    WaitSeconds(0.3)
    check("the release takes the same three", table.getn(GetSelectedUnits() or {}) == 3, table.getn(GetSelectedUnits() or {}))
    SelectUnits(nil)
    -- out and back to where it began: still a box, of nothing, not a click on what is there
    local s = view:Project(GetUnitById(tanks[2]):GetPosition())
    moho64ui_MouseMove(s[1], s[2])
    WaitFrames(1)
    moho64ui_MouseButton("Left", true, s[1], s[2])
    moho64ui_MouseMove(s[1] + 30, s[2] + 200)
    WaitFrames(1)
    moho64ui_MouseMove(s[1] + 2, s[2] + 60)
    WaitFrames(1)
    moho64ui_MouseButton("Left", false, s[1] + 2, s[2] + 60)
    WaitSeconds(0.2)
    check("(a box drawn small again is no click)", table.getn(GetSelectedUnits() or {}) <= 1, table.getn(GetSelectedUnits() or {}))
    SelectUnits(nil)

    -- the key for "the same kind": every one on the map, not only those on the screen (0x866083)
    SelectUnits({GetUnitById(tanks[1])})
    look(p[1] + 60, p[3] - 60, 40)
    ConExecute("UI_ExpandCurrentSelection")
    WaitSeconds(0.2)
    check("the same kind: every one, also off the screen", table.getn(GetSelectedUnits() or {}) == 4, table.getn(GetSelectedUnits() or {}))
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
