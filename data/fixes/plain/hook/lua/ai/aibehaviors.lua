-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): an
-- Aeon computer player's Tempest that found many buildings near stopped for good (a number its choice of what to build reads was
-- never counted: an error ended its thread), and the ships it built never made room, nor were the lost ones replaced.
do
    numLand = 0     -- (what the choice compares the buildings with: any number of them is enough)
    local out = TempestBuiltUnitMoveOut
    function TempestBuiltUnitMoveOut(unit, position, heading)       -- (it was called without the platoon, its second value)
        local platoon = unit.PlatoonHandle
        for _, one in platoon and platoon:GetPlatoonUnits() or {} do
            if EntityCategoryContains(categories.uas0401, one) then unit.Tempest = one end
        end
        out(unit, platoon or {}, position, heading)
    end
    function TempestUnitDeath(unit)
        local ship = unit.Tempest
        if ship and not ship:IsDead() and ship.BuiltUnitCount then ship.BuiltUnitCount = ship.BuiltUnitCount - 1 end
    end
end

-- A computer player's commander goes through one list of upgrades (ai/aibuilders/aieconomicbuilders.lua). What he has already, or what his
-- arms and back have no room for, is left out. The game takes a commander out of his group for every fight and whenever he stands idle, and a
-- group's threads end with it: so the thread that waits for the end is the commander's own, and until then he is given no other job
-- (unit.InUpgrades, sim/EngineerManager.lua). What a fight broke off comes with his next turn at this job.
do
    local kTurns, kRest = 20, 60     -- (turns at one list that brought nothing, no fight being the reason: an upgrade that never comes about must not keep him for good; seconds between them)
    local kLong = 1200              -- (looks, ten minutes, without one more upgrade: no income is left, and he is needed to build some)

    local function Upgrades(unit, wanted)       -- (the orders to give, in turn)
        local all, at, orders, meant = unit:GetBlueprint().Enhancements or {}, {}, {}, {}
        for name, one in all do
            if type(one) == 'table' and one.Slot and unit:HasEnhancement(name) then at[one.Slot] = name end
        end
        for _, name in wanted or {} do meant[name] = true end
        for _, name in wanted or {} do
            local one = all[name]
            if not one or not one.Slot then
                -- (a mod's commander without it)
            elseif string.find(name, 'Remove$') then
                local now = at[one.Slot]
                if now and not meant[now] and all[now .. 'Remove'] then     -- (what stands there from this very list stays)
                    table.insert(orders, now .. 'Remove')
                    at[one.Slot] = nil
                end
            else
                local step = at[one.Slot]
                while step and step ~= name do step = all[step].Prerequisite end    -- (has it, or something built upon it)
                if not step and at[one.Slot] == one.Prerequisite then
                    table.insert(orders, name)
                    at[one.Slot] = name
                end
            end
        end
        return orders
    end

    local function Done(unit, list)
        unit.UpgradesDone = unit.UpgradesDone or {}
        unit.UpgradesDone[list] = true
    end

    local function WatchUpgrades(unit, platoon, list, wanted)
        local brain, pool = unit:GetAIBrain(), unit:GetAIBrain():GetPlatoonUniquelyNamed('ArmyPool')
        local before = table.getn(Upgrades(unit, wanted))
        local idle, looks, left, fought = 0, 0, before, false
        WaitTicks(3)        -- (a building broken off tells its group so, which clears his orders once more)
        if not unit:IsDead() then
            IssueClearCommands({unit})
            for _, name in Upgrades(unit, wanted) do IssueScript({unit}, {TaskName = 'EnhanceTask', Enhancement = name}) end
        end
        repeat
            WaitTicks(5)
            if unit:IsDead() then return end
            idle, looks = unit:IsIdleState() and idle + 1 or 0, looks + 1
            fought = fought or unit.PlatoonHandle ~= platoon and unit.PlatoonHandle ~= pool
            local now = table.getn(Upgrades(unit, wanted))
            if now < left then left, looks = now, 0 end
        until idle > 0 and unit.PlatoonHandle == pool or idle > 120 or looks > kLong    -- (in the pool: no fight holds him)
        if looks > kLong then IssueClearCommands({unit}) end
        left = table.getn(Upgrades(unit, wanted))
        unit.UpgradeTurns = unit.UpgradeTurns or {}
        if left < before then
            unit.UpgradeTurns[list] = 0
        elseif left > 0 then
            if not fought then unit.UpgradeTurns[list] = (unit.UpgradeTurns[list] or 0) + 1 end
            unit.UpgradeRest = GetGameTimeSeconds() + kRest
        end
        if left == 0 or (unit.UpgradeTurns[list] or 0) >= kTurns then Done(unit, list) end
        unit.InUpgrades = nil
        if unit.PlatoonHandle == platoon and brain:PlatoonExists(platoon) then
            platoon:PlatoonDisband()
        else
            local manager = unit.BuilderManagerData and unit.BuilderManagerData.EngineerManager
            if manager then manager:TaskFinished(unit) end
        end
    end

    function UpgradeCommander(platoon)
        local data, unit = platoon.PlatoonData, nil
        for _, one in platoon:GetPlatoonUnits() do unit = one break end
        if not unit or unit:IsDead() then return end
        if table.getn(Upgrades(unit, data.Enhancement)) == 0 then
            Done(unit, data.UpgradeList)
            platoon:PlatoonDisband()
            return
        end
        unit.InUpgrades = true
        unit.EngineerBuildQueue = {}
        IssueStop({unit})
        IssueClearCommands({unit})
        unit:ForkThread(WatchUpgrades, platoon, data.UpgradeList, data.Enhancement)
    end
end
