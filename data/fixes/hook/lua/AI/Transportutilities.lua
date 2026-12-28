-- FA Remastered, the engine's script fixes (docs/deviations.md 30, 33). Joined to the end of /lua/AI/Transportutilities.lua when Sim::fixes is on.

do
    -- A transport called home was given the order to put its passengers down as itself, not as a list of one: the order went to
    -- nobody. The passengers stayed on board, for as long as nobody else called for that transport, and were lost to their army.
    -- They are put down first now: where the transport is, or at the nearest base on land. Over water nothing is put down that
    -- would drown there. The transport is in a group of its own meanwhile, so that its old group gives it no other orders.
    local Home = ReturnTransportsToPool

    -- Whether everyone aboard can stand where a transport puts them down at `place` (they come down a few steps around it).
    local function Stands(passengers, place)
        local drowns = false
        for _, passenger in passengers do
            local moves = passenger:GetBlueprint().Physics.MotionType
            drowns = drowns or moves == 'RULEUMT_Land' or moves == 'RULEUMT_Biped'
        end
        if not drowns then return true end
        for x = -8, 8, 4 do
            for z = -8, 8, 4 do
                if GetSurfaceHeight(place[1] + x, place[3] + z) > GetTerrainHeight(place[1] + x, place[3] + z) then return false end
            end
        end
        return true
    end

    -- The nearest base with a factory where they can stand.
    local function BaseOnLand(aiBrain, passengers, from)
        local nearest, distance
        for _, base in aiBrain.BuilderManagers or {} do
            if base.Position and base.FactoryManager and base.FactoryManager:GetNumCategoryFactories(categories.ALLUNITS) > 0
                and Stands(passengers, base.Position) then
                local d = VDist2(from[1], from[3], base.Position[1], base.Position[3])
                if not nearest or d < distance then nearest, distance = base.Position, d end
            end
        end
        return nearest
    end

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
            if seconds > 20 then
                place = BaseOnLand(aiBrain, transport:GetCargo(), place)
            elseif not Stands(transport:GetCargo(), place) then
                place = nil
            end
            if place then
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
        -- (Not with none: it would look through the idle transports at once, find the one just taken out of the pool, and, where
        -- nobody aboard can be put down, send it here again, on and on within one beat.)
        if table.getn(free) > 0 then return Home(aiBrain, free, move) end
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

do
    -- Groups made by the adaptive AI's own plans have no name either. Where some of such a group had not got on board, the name was asked for: an
    -- error, the group's plan ended there, and those who had got on were never flown off.
    local Use = UseTransports
    function UseTransports(aiBrain, transports, location, UnitPlatoon, IsEngineer)
        if UnitPlatoon and not UnitPlatoon.BuilderName then UnitPlatoon.BuilderName = 'Unnamed' end
        return Use(aiBrain, transports, location, UnitPlatoon, IsEngineer)
    end
end
