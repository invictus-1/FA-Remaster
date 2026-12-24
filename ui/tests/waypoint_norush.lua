-- A waypoint dragged while the no-rush timer runs (user_units.cpp DropDraggedWaypoint; FA exe 0x8b0f7b): let go
-- outside the army's circle its order keeps its place, inside it takes the new one. A launched game with cheats and
-- NoRushOption "5" on SCMP_009 (radius 70 around the start and the map's offset), --frames 5000.
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function made(bp, category)
    UISelectionByCategory(category, false, false, false, false)
    local found = {}
    for _, u in GetSelectedUnits() or {} do
        if u:GetBlueprint().BlueprintId == bp then table.insert(found, u) end
    end
    SelectUnits(nil)
    return found
end
local function near(a, b, within)
    return a ~= nil and b ~= nil and math.abs(a[1] - b[1]) <= within and math.abs(a[3] - b[3]) <= within
end
local function shift(down)
    if down then moho64ui_Key(306, "Shift", "down") else moho64ui_Key(306, "", "up") end
    WaitSeconds(0.2)
end

ForkThread(function()
    WaitSeconds(6)
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local army = GetFocusArmy()
    local name = GetArmiesTable().armiesTable[army].name
    local si = SessionGetScenarioInfo()
    local p = GetArmyAvatars()[1]:GetPosition()
    local radius = si.norushradius or 100
    local middle = {p[1] + (si["norushoffsetX_" .. name] or 0), p[2], p[3] + (si["norushoffsetY_" .. name] or 0)}
    check("the circle's middle is not the start (the map's offset)", middle[1] ~= p[1] or middle[3] ~= p[3], true)
    -- (toward the middle of the map, so that the place let go is not held at the map's edge)
    local out = middle[1] > si.size[1] / 2 and -1 or 1
    LOG("TEST note: " .. name .. ", start " .. p[1] .. " " .. p[3] .. ", the circle's middle " .. middle[1] .. " " .. middle[3] .. ", radius " .. radius)
    SimCallback({Func = "CheatSpawnUnit", Args = {army = army, pos = middle, bpId = "uel0201", count = 1, yaw = 0}})
    WaitSeconds(2)
    local tanks = made("uel0201", "LAND")
    check("a tank is made", table.getn(tanks), 1)
    if tanks[1] then
        GetCamera("WorldCamera"):SnapTo(middle, nil, 260)
        WaitSeconds(0.5)
        SelectUnits(tanks)
        local function screen(at)
            local s = view:Project(at)
            return s.x + view.Left(), s.y + view.Top()
        end
        local x, y = screen({middle[1] + out * 20, middle[2], middle[3]})
        moho64ui_MouseMove(x, y)
        WaitSeconds(0.2)
        moho64ui_MouseButton("Right", true, x, y, "")
        moho64ui_MouseButton("Right", false, x, y, "")
        x, y = screen({middle[1] + out * 20, middle[2], middle[3] + 25})
        moho64ui_MouseMove(x, y)
        moho64ui_MouseButton("Right", true, x, y, "Shift")
        moho64ui_MouseButton("Right", false, x, y, "Shift")
        WaitSeconds(0.5)
        local q = tanks[1]:GetCommandQueue() or {}
        local last = q[table.getn(q)]
        check("two moves", table.getn(q), 2)
        local id = last and last.ID
        local function place()
            for _, c in tanks[1]:GetCommandQueue() or {} do if c.ID == id then return c.position end end
        end
        -- the last waypoint from where it stands to a place `dx` from the circle's middle
        local function drag(dx, dz)
            local fx, fy = screen(place())
            local tx, ty = screen({middle[1] + dx, middle[2], middle[3] + dz})
            shift(true)
            moho64ui_MouseMove(fx, fy)
            WaitSeconds(0.2)
            moho64ui_MouseButton("Left", true, fx, fy, "Shift")
            WaitSeconds(0.1)
            moho64ui_MouseMove((fx + tx) / 2, (fy + ty) / 2)
            WaitSeconds(0.1)
            moho64ui_MouseMove(tx, ty)
            WaitSeconds(0.2)
            local dragged = moho64ui_OrderGraph().dragged ~= nil
            moho64ui_MouseButton("Left", false, tx, ty, "Shift")
            shift(false)
            WaitSeconds(1)
            return dragged
        end
        if id then
            local before = place()
            check("the last waypoint is dragged", drag(out * (radius + 15), 0), true)
            check("let go outside the circle: its order keeps its place", near(place(), before, 0.5), true)
            check("dragged again", drag(out * (radius - 15), 15), true)
            check("let go inside: its new place", near(place(), {middle[1] + out * (radius - 15), 0, middle[3] + 15}, 4), true)
        end
    end
    LOG("TEST done: " .. failed .. " failed")
end)
