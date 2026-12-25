-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): a computer
-- player's engineer that is in no platoon and has no way to its place asked for transports for the platoon it has not: an
-- error, which ended its builder's thread. It says "no way" now, as it does when no transport comes.
do
    local move = EngineerMoveWithSafePath
    function EngineerMoveWithSafePath(aiBrain, unit, destination)
        if destination and not unit.PlatoonHandle and not unit:CanPathTo(destination) then
            return false
        end
        return move(aiBrain, unit, destination)
    end
end

-- Of several builders every helper went to the last in the list: the number of helpers a builder has was compared with a table. The
-- one with the fewest is put last.
do
    local assistees = GetAssistees
    function GetAssistees(aiBrain, location, kind, building, category)
        local list = assistees(aiBrain, location, kind, building, category)
        local n, best, fewest = table.getn(list or {})
        for i = 1, n do
            local helpers = table.getn(list[i]:GetGuards())
            if not best or helpers < fewest then best, fewest = i, helpers end
        end
        if not best or best == n then return list end
        local sorted = {}
        for i = 1, n do
            if i ~= best then table.insert(sorted, list[i]) end
        end
        table.insert(sorted, list[best])
        return sorted
    end
end

-- A free start place in one line with the player's own (the same distance from one edge of the map) was never thought of as a place for a
-- new base: both numbers had to differ, where one is enough.
do
    local find = AIFindStartLocationNeedsEngineer
    function AIFindStartLocationNeedsEngineer(aiBrain, locationType, radius, tMin, tMax, tRings, tType, eng)
        local x, z = aiBrain:GetArmyStartPos()
        local markers = AIGetMarkersAroundLocation
        AIGetMarkersAroundLocation = function(brain, kind, pos, r, a, b, c, d)
            local list = markers(brain, kind, pos, r, a, b, c, d)
            if kind == 'Blank Marker' then
                for i, v in list do      -- (a hair's breadth aside is a different number)
                    local p = v.Position
                    if string.sub(v.Name, 1, 5) == 'ARMY_' and (p[1] == x) ~= (p[3] == z) then
                        local own = table.copy(v)
                        own.Position = { p[1] == x and p[1] + 0.01 or p[1], p[2], p[3] == z and p[3] + 0.01 or p[3] }
                        list[i] = own
                    end
                end
            end
            return list
        end
        local ok, pos, name = pcall(find, aiBrain, locationType, radius, tMin, tMax, tRings, tType, eng)
        AIGetMarkersAroundLocation = markers
        if not ok then error(pos, 0) end
        return pos, name
    end
end

-- A transport called on its way home flew home first and came for its passengers after that, while they stood and waited: it turns round at
-- once now, if it carries nobody and nobody is boarding. And a transport called for a group is not counted as one of its passengers too.
do
    local use = UseTransports
    function UseTransports(units, transports, location, transportPlatoon)
        if units and transports then
            local called, riders = {}, {}
            for _, v in transports do
                if not v:IsDead() and EntityCategoryContains(categories.TRANSPORTATION, v) then
                    called[v:GetEntityId()] = true
                    if table.getn(v:GetCargo()) == 0 and not v:IsUnitState('TransportLoading') then IssueClearCommands({v}) end
                end
            end
            for _, v in units do
                if v:IsDead() or not called[v:GetEntityId()] then table.insert(riders, v) end
            end
            units = riders
        end
        return use(units, transports, location, transportPlatoon)
    end
end

-- A map's places of one kind (start places, mass points, expansions): every question went through all markers of the map, thousands of
-- times a minute late in a match. They are sorted by their kind once and looked through again every ten seconds, should a map add one.
do
    local places, from, sorted = {}, nil, 0
    function AIGetMarkerLocations(aiBrain, markerType)
        local list = {}
        if markerType == 'Start Location' then
            for _, v in AIGetMarkerLocations(aiBrain, 'Blank Marker') do
                if string.sub(v.Name, 1, 5) == 'ARMY_' then table.insert(list, v) end
            end
            return list
        end
        local markers = ScenarioUtils.GetMarkers()
        if not markers then return list end
        local now = GetGameTimeSeconds()
        if from ~= markers or now >= sorted + 10 or now < sorted then
            places, from, sorted = {}, markers, now
            for name, v in markers do
                if v.type then
                    if not places[v.type] then places[v.type] = {} end
                    table.insert(places[v.type], {v, name})
                end
            end
        end
        for i, p in places[markerType] or {} do list[i] = { Position = p[1].position, Name = p[2] } end
        return list
    end
end
