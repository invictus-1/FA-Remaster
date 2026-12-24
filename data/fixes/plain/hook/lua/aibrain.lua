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

    -- (a mod's class made from this one takes the functions from here)
    for _, name in {'BaseMonitorCheck', 'OnUnitCapLimitReached'} do AIBrain.__spec[name] = AIBrain[name] end
end
