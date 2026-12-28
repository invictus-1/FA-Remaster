-- The engine's statistics as scripts read them (__EngineStats, ui/user/engine_stats.cpp): the ground's height under the
-- pointer, land and water told apart by it (FAF's GetMouseTerrainElevation, the build templates by context), the frame's
-- time, the program's memory as text, the number of units. On a map with land and sea.
local failed = 0
local function check(what, ok, note)
    if ok then LOG("TEST ok   " .. what .. (note and " (" .. note .. ")" or ""))
    else failed = failed + 1; LOG("TEST FAIL " .. what .. (note and ": " .. note or "")) end
end
-- as the scripts look for them: by name, level by level
local function stat(...)
    local list = __EngineStats.Children
    for i = 1, arg.n do
        local found
        for _, v in list do
            if v.Name == arg[i] then found = v end
        end
        if not found then return nil end
        if i == arg.n then return found end
        list = found.Children or {}
    end
end
local function go()
    local cam, view = GetCamera('WorldCamera'), import("/lua/ui/game/worldview.lua").viewLeft
    local size = SessionGetScenarioInfo().size
    local elevation = stat('Camera', 'Cursor', 'Elevation')
    check("the pointer's elevation is there, a Float", elevation and elevation.Type == 'Float' and type(elevation.Value) == 'number')
    check("a name it has not stays nil", elevation and elevation.Children == nil and elevation[1] == nil)
    local own = rawget(_G, 'GetMouseTerrainElevation')  -- (FAF's)
    local land, sea, odd, deepest, wrong = 0, 0, 0, 0, 0
    for i = 1, 7 do
        for k = 1, 7 do
            cam:SnapTo({size[1] * i / 8, 20, size[2] * k / 8}, nil, 60)
            WaitSeconds(0.2)
            moho64ui_MouseMove(math.floor(view.Width() / 2), math.floor(view.Height() / 2))
            WaitSeconds(0.1)
            local place, ground = GetMouseWorldPos(), elevation.Value
            local depth = place[2] - ground
            if depth > 0.1 then sea = sea + 1 elseif depth > -0.1 then land = land + 1 else odd = odd + 1 end
            deepest = math.max(deepest, depth)
            if own and math.abs(own() - ground) > 0.01 then wrong = wrong + 1 end
        end
    end
    local note = string.format("%d of land, %d of sea, the deepest %.1f", land, sea, deepest)
    check("places on land: the ground's height is the pointer's", land > 5, note)
    check("places at sea: the ground lies below the water", sea > 5 and deepest > 1, note)
    check("nowhere is the ground above the pointer's place", odd == 0, tostring(odd))
    check("the game's own question gives the same", wrong == 0, own and tostring(wrong) or "not without FAF")
    local ms, fps = stat('Frame', 'Time').Value, stat('Frame', 'FPS').Value
    check("the frame's time and rate belong together", ms > 0 and math.abs(ms * fps - 1000) < 1, string.format("%.2f ms, %.1f a second", ms, fps))
    for _, name in {'Reserved', 'Committed', 'Total', 'InUse', 'TotalCheck'} do
        local v = stat('Heap', name).Value
        check("memory, " .. name .. ": a number and an M", type(v) == 'string' and string.find(v, '^%d+%.%dM$') ~= nil, tostring(v))
    end
    check("memory: more than nothing", stat('Heap', 'Committed').Value ~= '0.0M')
    local units = stat('EntityCount', 'Unit').Value
    check("the units there are", units >= 2 and units < 100, tostring(units))
    check("the same under the other name", stat('Instance Counts', 'class Moho::Unit').Value == units)
    LOG("TEST done: " .. failed .. " failed")
end
ForkThread(function()
    WaitSeconds(5)
    go()
end)
