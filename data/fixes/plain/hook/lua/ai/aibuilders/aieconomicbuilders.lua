-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): a computer player's commander
-- never got its upgrades. Their priority was 0, "once" was noted in a list that these players do not use (the commander would have gone
-- through them again and again), and one of the Cybran lists asked for the UEF. They are jobs like his others now, in the game's own order and
-- under its own conditions; the Seraphim, who had none, get the same two steps.
do
    local MISC = '/lua/editor/MiscBuildConditions.lua'
    local first = {UEF = 'UEF CDR Upgrade AdvEng - Pods', Aeon = 'Aeon CDR Upgrade AdvEng - Resource - Crysalis', Cybran = 'Cybran CDR Upgrade AdvEng - Laser Gen'}
    local second = {UEF = 'UEF CDR Upgrade T3 Eng - Shields', Aeon = 'Aeon CDR Upgrade T3 Eng - ResourceAdv - EnhSensor', Cybran = 'Cybran CDR Upgrade T3 Eng - Resource'}
    local number = {UEF = 1, Aeon = 2, Cybran = 3, Seraphim = 4}

    local function Job(name, faction, before)
        local job = Builders[name]
        if not job then return end
        local asks = {}
        for _, ask in job.BuilderConditions do
            if ask[2] ~= 'FactionIndex' then table.insert(asks, ask) end
        end
        table.insert(asks, {MISC, 'FactionIndex', {number[faction], number[faction]}})
        table.insert(asks, {'/lua/editor/InstantBuildConditions.lua', 'CommanderWants', {name, before}})
        job.BuilderConditions = asks
        job.Priority = 940
        job.PlatoonAddBehaviors = nil
        job.PlatoonAIFunction = {'/lua/ai/AIBehaviors.lua', 'UpgradeCommander'}
        job.BuilderData.UpgradeList = name
    end

    local group = BuilderGroups['ACUUpgrades']
    if group and Builders[first.Aeon] and Builders[second.Aeon] then
        local function Same(name, as, upgrades)
            local job = table.deepcopy(Builders[as])
            job.BuilderName, job.BuilderData = name, {Enhancement = upgrades}
            Builders[name] = job
            table.insert(group, name)
            return name
        end
        first.Seraphim = Same('Seraphim CDR Upgrade 1', first.Aeon, {'AdvancedEngineering', 'ResourceAllocation'})
        second.Seraphim = Same('Seraphim CDR Upgrade 2', second.Aeon, {'T3Engineering', 'ResourceAllocationAdvanced'})
        group.BuildersType = 'EngineerBuilder'
        for faction, name in first do Job(name, faction) end
        for faction, name in second do Job(name, faction, first[faction]) end
    end
end
