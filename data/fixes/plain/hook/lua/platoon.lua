-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): slips in the computer
-- players' orders to their groups.
do
    -- Fleets looked for others to join under a name that no plan has.
    local merge = Platoon.MergeWithNearbyPlatoons
    function Platoon:MergeWithNearbyPlatoons(plan, radius)
        return merge(self, plan == 'NavalForce' and 'NavalForceAI' or plan, radius)
    end

    -- Helpers stayed a minute whatever their task said: the time was looked for in another place than it is written.
    local assist = Platoon.ManagerEngineerAssistAI
    function Platoon:ManagerEngineerAssistAI()
        local data = self.PlatoonData
        if data.Assist and not data.AssistData then data.AssistData = data.Assist end
        return assist(self)
    end

    -- A group on its way home gave up at the second look BECAUSE it came nearer. It gives up when it stands still.
    function Platoon:ReturnToBaseAI()
        local brain, from = self:GetBrain(), self:GetPlatoonPosition()
        if not from or not brain:PlatoonExists(self) then return end
        local home, away
        for _, base in brain.BuilderManagers do
            local d = VDist2(from[1], from[3], base.Position[1], base.Position[3])
            if not away or d < away then home, away = base.Position, d end
        end
        if home then
            AIAttackUtils.GetMostRestrictiveLayer(self)
            local path = AIAttackUtils.PlatoonGenerateSafePathTo(brain, self.MovementLayer, from, home, 200)
            self:Stop()
            for i = 1, table.getn(path or {}) - 1 do self:MoveToLocation(path[i], false) end
            self:MoveToLocation(home, false)
            local last
            while true do
                WaitSeconds(10)
                if not brain:PlatoonExists(self) then return end
                local at = self:GetPlatoonPosition()
                if not at then return end
                if VDist2(at[1], at[3], home[1], home[3]) < 10 then
                    self:PlatoonDisband()
                    return
                end
                if last and VDist2(at[1], at[3], last[1], last[3]) < 5 then break end
                last = {at[1], at[2], at[3]}
            end
        end
        return self:AttackForceAI()
    end

    -- An engineer handed over to the main base got no job there and stood for the rest of the match, counted as one of that base's
    -- engineers. The new base looks for one a second later now. (Not through the usual end of a group: that would give an engineer who
    -- still stands far off back to the base it came from.) The next one is handed over only when this one is there, is dead or two
    -- minutes have gone by: whether the main base is short of engineers is asked by who stands near it.
    local transfer = Platoon.TransferAI
    function Platoon:TransferAI()
        local place = self.PlatoonData and self.PlatoonData.LocationType
        local brain = self:GetBrain()
        local unit = self:GetPlatoonUnits()[1]
        if not place or not brain.BuilderManagers[place] or not unit or unit:IsDead() then return self:PlatoonDisband() end
        transfer(self)
        if not brain:PlatoonExists(self) then return end
        local manager = unit.BuilderManagerData.EngineerManager
        local job, number = self.BuilderHandle, self.InstanceNumber
        if job then
            self.BuilderHandle = nil
            ForkThread(function()
                for i = 1, 24 do
                    WaitSeconds(5)
                    if unit:IsDead() then break end
                    local at, base = unit:GetPosition(), manager:GetLocationCoords()
                    if VDist2(at[1], at[3], base[1], base[3]) < manager:GetLocationRadius() then break end
                end
                job:RemoveHandle({InstanceNumber = number})
            end)
        end
        manager:DelayAssign(unit)
        unit.PlatoonHandle = nil
        brain:DisbandPlatoon(self)
    end

    for _, name in {'MergeWithNearbyPlatoons', 'ManagerEngineerAssistAI', 'ReturnToBaseAI', 'TransferAI'} do Platoon.__spec[name] = Platoon[name] end
end

-- The list of a group's units is made anew only when somebody joins it or is moved: one that died and is gone stayed in it, and many a
-- question put to it (its state, its army, its blueprint) broke off the whole plan (a landing party that lost a single man while it
-- boarded sat in its transports for the rest of the mission). Those that are gone are left out now. Not for fleets and for groups that
-- attack: they stop and choose anew whenever this list has another length, meant for groups that join, and would at every loss.
do
    local all = Platoon.GetPlatoonUnits
    function Platoon.GetPlatoonUnits(self)
        local units = all(self)
        for _, unit in units do
            if unit:BeenDestroyed() then
                local left = {}
                for _, one in units do
                    if not one:BeenDestroyed() then table.insert(left, one) end
                end
                return left
            end
        end
        return units
    end
    Platoon.__spec.GetPlatoonUnits = Platoon.GetPlatoonUnits
    for _, name in {'NavalForceAI', 'AttackForceAI'} do
        local plan = Platoon[name]
        Platoon[name] = function(self)
            self.GetPlatoonUnits = all
            local answer = plan(self)
            self.GetPlatoonUnits = nil
            return answer
        end
        Platoon.__spec[name] = Platoon[name]
    end
end
