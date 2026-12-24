-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF").
do
    -- A computer player watches the places of its buildings for enemies. Each look (every 11 seconds) wrote all of them down again
    -- and took none away, so the list, and the time it takes, grew for the whole match. Now each place stands in it once, and goes
    -- when hardly a building is left round it. An alarm grows with what comes after the first scout, as the new entries showed it.
    function AIBrain:BaseMonitorCheck()
        local monitor, places = self.BaseMonitor, self:GetStructureVectors()
        if table.getn(places) == 0 then return end
        local built, watched, points = {}, {}, {}
        local function Mark(set, p)     -- true the first time
            if not set[p[1]] then set[p[1]] = {} end
            if set[p[1]][p[3]] then return false end
            set[p[1]][p[3]] = true
            return true
        end
        for _, p in places do Mark(built, p) end
        for _, point in monitor.BaseMonitorPoints do
            local p = point.Position
            if (point.Alert or (built[p[1]] and built[p[1]][p[3]]) or self:GetNumUnitsAroundPoint(categories.STRUCTURE, p, 16, 'Ally') > 1)
                and Mark(watched, p) then
                table.insert(points, point)
            end
        end
        for _, p in places do
            if Mark(watched, p) then table.insert(points, {Position = p, Threat = 0, Alert = false}) end
        end
        monitor.BaseMonitorPoints = points
        for _, point in points do
            local p, threat = point.Position, self:GetThreatAtPosition(point.Position, 0, true, 'Overall')
            if point.Alert then
                for _, alert in monitor.AlertsTable do
                    if alert.Position[1] == p[1] and alert.Position[3] == p[3] and alert.Threat < threat then alert.Threat = threat end
                end
            else
                point.Threat = threat
                if threat > monitor.AlertLevel then
                    point.Alert = true
                    table.insert(monitor.AlertsTable, {Position = p, Threat = threat})
                    monitor.AlertSounded = true
                    monitor.ActiveAlerts = monitor.ActiveAlerts + 1
                    self:ForkThread(self.BaseMonitorAlertTimeout, p)
                end
            end
        end
    end

    -- The Seraphim have no voice of their own for the unit limit, and the script ended with an error: the game's neutral one says it.
    local limit = AIBrain.OnUnitCapLimitReached
    function AIBrain:OnUnitCapLimitReached()
        if self:GetFactionIndex() <= 3 then return limit(self) end
        if GetFocusArmy() == self:GetArmyIndex() and self.VOTable and not self.VOTable['OnUnitCapLimitReached'] then
            local voice = Sound {Bank = 'XGG', Cue = 'Computer_Computer_CommandCap_01298'}
            self.VOTable['OnUnitCapLimitReached'] = ForkThread(self.PlayVOSound, self, voice, 'OnUnitCapLimitReached')
        end
    end

    -- Allies share their enemy: one of them names it, the others follow. (His strength was compared with a place, not with a strength,
    -- so that nobody ever followed.) No army counts its allies' buildings, so all are as strong: it is the first who has an enemy.
    function AIBrain:GetAllianceEnemy(strengths)
        local me = self:GetArmyIndex()
        local first, most, enemy = me, strengths[me] and strengths[me].Strength or 0, false
        for index, army in strengths do
            if not army.Enemy and index ~= me and IsAlly(me, index) and not army.Brain:IsDefeated() and
                    (army.Strength > most or army.Strength == most and index < first) then
                local his = army.Brain:GetCurrentEnemy()
                if his and not his:IsDefeated() and strengths[his:GetArmyIndex()].Enemy then first, most, enemy = index, army.Strength, his end
            end
        end
        return enemy
    end

    -- Of two enemies and more the last in the list was taken: the best one so far was never written down. What counts is what the
    -- original weighs, buildings by distance, the weak ones (under 20) only when there is no other; then, as at a match's start, where
    -- nothing is known of anybody and everyone took the first player, it is the nearest. Civilians are nobody's.
    local pick = AIBrain.PickEnemyLogic
    function AIBrain:PickEnemyLogic()
        local before, own, strengths, given = self:GetCurrentEnemy(), self.GetAllianceEnemy
        self.GetAllianceEnemy = function(brain, list)
            strengths, given = list, own(brain, list)
            return given
        end
        pick(self)
        self.GetAllianceEnemy = nil
        if given or not strengths then return end
        local now = before and strengths[before:GetArmyIndex()]
        if now and not before:IsDefeated() and now.Strength >= 20 then return end
        local x, z = self:GetArmyStartPos()
        local best, most, strong
        for index, army in strengths do
            if army.Enemy and not ArmyIsCivilian(index) and army.Brain ~= self and not army.Brain:IsDefeated() then
                local ex, ez = army.Brain:GetArmyStartPos()
                local known, at = army.Strength >= 20, army.Position
                local far = math.max(known and VDist2(x, z, at[1], at[3]) or VDist2(x, z, ex, ez), 1)
                local weight = known and army.Strength / far or 1 / far
                if not best or known and not strong or known == strong and weight > most then
                    best, most, strong = army.Brain, weight, known
                end
            end
        end
        if best then self:SetCurrentEnemy(best) end
    end

    -- (a mod's class made from this one takes the functions from here)
    for _, name in {'BaseMonitorCheck', 'OnUnitCapLimitReached', 'GetAllianceEnemy', 'PickEnemyLogic'} do AIBrain.__spec[name] = AIBrain[name] end
end
