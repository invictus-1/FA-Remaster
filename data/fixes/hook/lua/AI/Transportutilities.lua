-- FA Remastered, the engine's script fixes (docs/deviations.md 30). Joined to the end of /lua/AI/Transportutilities.lua when Sim::fixes is on.

do
    -- A transport called home was given the order to put its passengers down as itself, not as a list of one: the order went to
    -- nobody. The passengers stayed on board, for as long as nobody else called for that transport, and were lost to their army.
    -- They are put down first now: where the transport is, or at the base when that cannot be done there (over water). It is in a
    -- group of its own meanwhile, so that its old group gives it no other orders.
    local Home = ReturnTransportsToPool

    local function PutDown(aiBrain, transport, move)
        for _, watch in {'WatchLoadingThread', 'WatchTravelThread', 'WatchUnloadThread'} do
            if transport[watch] then
                KillThread(transport[watch])
                transport[watch] = nil
            end
        end
        local name = 'TransportUnload' .. tostring(transport.EntityId)
        local group = aiBrain:MakePlatoon(name, 'none')
        group.BuilderName = name
        group.PlanName = name
        group.UsingTransport = true
        aiBrain:AssignUnitToPlatoon(group, transport, 'Unassigned', 'None')
        transport.PlatoonHandle = group
        transport.InUse = true
        transport.Loading = nil
        local passengers = transport:GetCargo()
        for _, passenger in passengers do ForkThread(ReturnUnloadedUnitToPool, aiBrain, passenger) end
        for _, seconds in {20, 300} do
            local place = transport:GetPosition()
            if seconds > 20 then place = aiBrain:FindClosestBuilderManagerPosition(place) end
            if not place then break end
            IssueClearCommands({transport})
            IssueTransportUnload({transport}, place)
            for second = 1, seconds do
                WaitTicks(10)
                -- (the last one off calls it into the pool: nothing left to do here)
                if IsDestroyed(transport) or transport.Dead or transport.PlatoonHandle ~= group then return end
                -- (idle with some still aboard: they cannot be put down here)
                if table.getn(transport:GetCargo()) == 0 or second > 1 and transport:IsIdleState() then break end
            end
            if table.getn(transport:GetCargo()) == 0 then break end
        end
        Home(aiBrain, {transport}, move)
    end

    function ReturnTransportsToPool(aiBrain, units, move)
        local free = {}
        for _, transport in units do
            -- (one shot down on the way out of here broke this off for the rest of them)
            if not IsDestroyed(transport) and not transport.Dead then
                if EntityCategoryContains(categories.TRANSPORTFOCUS + categories.uea0203, transport) and table.getn(transport:GetCargo()) > 0 then
                    ForkThread(PutDown, aiBrain, transport, move)
                else
                    table.insert(free, transport)
                end
            end
        end
        return Home(aiBrain, free, move)
    end
end

do
    -- A transport that waits too long for its passengers gives up and says so in the log, with its group's name. When another plan
    -- had put it into the pool of spare units meanwhile, there was no such name: an error, and it stood there with its flag up.
    local Watch = WatchUnitLoading
    function WatchUnitLoading(transport, units, aiBrain, UnitPlatoon)
        local pool = aiBrain:GetPlatoonUniquelyNamed('ArmyPool')
        if pool and not pool.BuilderName then pool.BuilderName = 'ArmyPool' end
        return Watch(transport, units, aiBrain, UnitPlatoon)
    end
end
