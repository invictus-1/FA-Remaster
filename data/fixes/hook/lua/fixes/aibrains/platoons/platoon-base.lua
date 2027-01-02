-- FA Remastered, the engine's script fixes (docs/deviations.md 37, "A group that gives up"). Called at the end of
-- /lua/aibrains/platoons/platoon-base.lua, before any kind of group is made from it, in a game made with 1.3 or later; it takes the place
-- of what stands there for the games of 1.0 to 1.2.
--
-- Ways in which a group of FAF's adaptive computer player stood where it was until the enemy had destroyed it, seen here as it
-- goes from one state to the next:
-- - It raids a target, finds no spot beside it to move to, and goes into its state Error, which only waits. Here the raid
--   starts anew (its start looks further out, and takes the target itself where there is no spot at all); the third time in
--   a row the group looks for another target, and leaves that place alone for two minutes.
-- - Every way by land to its target passes the enemy's guns. It asks for a transport then, is refused, looks for a target
--   again, and so on for the rest of the match. Here it takes the way as it is once it has been refused for half a minute on
--   end; for twice as long before the next time, at most two minutes. On that way it looks after itself as on any other.
-- - It retreats and there is no way back: it takes one of its units' places along for the question (sim/NavUtils.lua).
-- - It guards an engineer, reaches him, and has no enemy to attack there: it looked for another engineer. It guards him.
-- - On its way it takes any economy of the enemy nearby that no gun guards, also one on another plateau or island. It was sent
--   there, could not go, and stood until the enemy had lost what was there. Here it takes what it has a way to, and walks on
--   to its goal past the rest.
-- - The middle of a group that looks for a target lies on a rock or a cliff: it looked again every two seconds. It gathers first.
-- - A raid's only goal by land is the place where it stands, with nothing there any more: it raided that again and again. The third
--   time in a row it takes a goal further away, by transport where there is no way by land. Where that was in vain twice it attacks.
-- - An attack that knows of no enemy it has a way to looked again every five seconds where it stood, for the rest of the match on a
--   large map. After half a minute it goes to a place that is not its own side's, and meets him there or looks again.
-- - Its target lies on other ground and no transport comes: it asked for one again and again where it stood. After a minute and a half
--   it goes to a place it has a way to, and asks again there.
-- - It retreats, some of its units stand on other ground than the rest, and its middle never comes to the place it goes back to: it
--   stood in that state for good. When it has not moved for fifteen seconds it looks for a target again.
--- Gives the groups' class its change of state
---@param AIPlatoon AIPlatoon
function Extend(AIPlatoon)
    local NavUtils = import('/lua/sim/navutils.lua')
    local MarkerUtils = import('/lua/sim/markerutilities.lua')
    local Ext = AIPlatoon.ChangeStateExt
    local function Change(self, name, state)  -- (as the class's own, without what the games of before have on top)
        WaitTicks(1)
        if not IsDestroyed(self) then
            return Ext(self, name, state)
        end
    end

    local function Apart(a, b)  -- (squared)
        local dx, dz = a[1] - b[1], a[3] - b[3]
        return dx * dx + dz * dz
    end

    --- Where the group can be asked for a way from: its middle, or one of its units where that lies on no ground of its kind
    local function Footing(self, layer)
        layer = layer or self.MovementLayer
        local middle = self:GetPlatoonPosition()
        if middle and NavUtils.GetLabel(layer, middle) then
            return middle
        end
        for _, unit in self:GetPlatoonUnits() do
            local place = unit:GetPosition()
            if NavUtils.GetLabel(layer, place) then
                return place
            end
        end
    end

    --- Whether there is a way to the place, or to one beside it where it lies on a rock itself
    local function HasWay(self, from, place)
        local layer = self.MovementLayer
        if NavUtils.GetLabel(layer, place) then
            return NavUtils.CanPathTo(layer, from, place) and true or false
        end
        for x = -16, 16, 16 do
            for z = -16, 16, 16 do
                local beside = { place[1] + x, place[2], place[3] + z }
                if NavUtils.GetLabel(layer, beside) and NavUtils.CanPathTo(layer, from, beside) then
                    return true
                end
            end
        end
        return false
    end

    --- The place in a square of the threat map that the group can raid, or nil: a building there that makes mass or energy, where it
    --- has a way to all of them (the raid ends when none is left: it would go round and round below one on a plateau), else the middle
    local function PlaceWithWay(self, brain, from, middle)
        local reach = math.max(16, 0.5 * (brain.IMAPConfig.IMAPSize or 32))
        local place
        for _, unit in brain:GetUnitsAroundPoint(categories.STRUCTURE, middle, 1.42 * reach, 'Enemy') or {} do
            local defense = not IsDestroyed(unit) and unit:GetBlueprint().Defense
            if defense and (defense.EconomyThreatLevel or 0) > 0 then
                local at = unit:GetPosition()
                if math.abs(at[1] - middle[1]) <= reach and math.abs(at[3] - middle[3]) <= reach then
                    if not HasWay(self, from, at) then return nil end
                    place = place or { at[1], at[2], at[3] }
                end
            end
        end
        return place or HasWay(self, from, middle) and middle or nil
    end

    --- An economy of the enemy within the group's reach that no gun guards and it has a way to, or nil
    local function OpportunityWithWay(self, brain, position, known)
        if brain:GetThreatAtPosition(position, 2, true, 'Economy') <= 0 then
            return nil
        end
        local from
        for _, info in brain:GetThreatsAroundPosition(position, 2, true, 'Economy') or {} do
            local middle = { info[1], GetSurfaceHeight(info[1], info[2]), info[2] }
            if brain:GetThreatAtPosition(middle, 0, true, 'AntiSurface') == 0 then
                local key = info[1] .. ' ' .. info[2]
                if known[key] == nil then
                    from = from or Footing(self)
                    known[key] = not from and middle or PlaceWithWay(self, brain, from, middle) or false
                    local left = self.LeftAlone  -- (a place it gave up a while ago)
                    if left and known[key] and GetGameTick() < left.Until and Apart(left, known[key]) < 1024 then
                        known[key] = false
                    end
                end
                if known[key] then
                    return known[key]
                end
            end
        end
    end

    --- The group is about to leave its way for an economy: the state it goes into, or nil when it is no more. Where it has
    --- no way to any of them it walks on to its goal here
    local function LeavesItsWay(self)
        local brain, known = self:GetBrain(), {}
        local position = self:GetPlatoonPosition()
        if not position then return nil end
        self.RefusedAt = nil  -- (it was on its way)
        self.OpportunityToRaid = OpportunityWithWay(self, brain, position, known)
        if self.OpportunityToRaid then
            return self.RaidingOpportunity
        end

        local goal = self.LocationToRaid or self.LocationToAttack
        if not goal then return self.Searching end
        self.RaidsHere = nil
        local path = NavUtils.PathToWithThreatThreshold(self.MovementLayer, Footing(self) or position, goal, brain,
            NavUtils.ThreatFunctions.AntiSurface, 200, brain.IMAPConfig.Rings)
        if not path then
            return self.Transporting or self.Searching  -- (the simple raid has no transports)
        end
        local units = self:GetPlatoonUnits()
        IssueClearCommands(units)
        local attacks = self.PlatoonData.AggressiveMove and units[1] and units[1]:GetCurrentLayer() ~= 'Seabed'
        for _, place in ipairs(path) do
            if attacks then
                self:AggressiveMoveToLocation(place)
            else
                self:MoveToLocation(place, false)
            end
        end

        local base = brain.BuilderManagers[self.LocationType] or brain.BuilderManagers['MAIN']
        local share = self.RaidingTarget and 1.5 or 1  -- (the groups' own measure of what is too strong for them)
        local last, still = position, 0
        while still < 15 do
            WaitTicks(15)
            if IsDestroyed(self) then return nil end
            position = self:GetPlatoonPosition()
            if not position then return nil end
            if Apart(position, path[table.getn(path)]) < 400 then break end
            still = Apart(position, last) == 0 and still + 1 or 0
            last = position

            local threat = brain:GetThreatAtPosition(position, 1, true, 'AntiSurface')
            if threat > 0 and (not base or Apart(position, base.Position) > 4225)
                and brain.GridPresence:GetInferredStatus(position) ~= 'Allied'
                and share * self:CalculatePlatoonThreatAroundPosition('Surface',
                    categories.MOBILE * categories.DIRECTFIRE - categories.SCOUT, position, 30) < threat then
                local around = brain:GetThreatsAroundPosition(position, 1, true, 'AntiSurface')
                if around and around[1] then
                    local info = around[Random(1, table.getn(around))]
                    self.ThreatToEvade = { info[1], GetSurfaceHeight(info[1], info[2]), info[2] }
                    return self.Retreating
                end
            end
            self.OpportunityToRaid = OpportunityWithWay(self, brain, position, known)
            if self.OpportunityToRaid then
                return self.RaidingOpportunity
            end
        end
        return self.Searching
    end

    --- The middle of a group that looks for a target lies where no way begins: it gathers at one of its units
    local function Gathers(self)
        local layer = self.RaidingTarget and self.MovementLayer or 'Land'  -- (as the groups ask themselves)
        local middle, place = self:GetPlatoonPosition(), Footing(self, layer)
        if not middle or not place or NavUtils.GetLabel(layer, middle) then return end
        place = { place[1], place[2], place[3] }
        IssueMove(self:GetPlatoonUnits(), place)
        for _ = 1, 10 do
            WaitTicks(20)
            if IsDestroyed(self) then return end
            middle = self:GetPlatoonPosition()
            if not middle or NavUtils.GetLabel(layer, middle) then return end
        end
    end

    --- A goal that is not where the group stands: one it has a way to, else any; nil where there is none
    local function GoalElsewhere(self, position)
        local brain, from, far = self:GetBrain(), Footing(self), {}
        if not brain.GridPresence then return end
        for _, kind in { 'Expansion Area', 'Mass' } do
            local near = {}
            local markers, count = MarkerUtils.GetMarkersByType(kind)
            for k = 1, count do
                local place = markers[k].position
                if Apart(place, position) > 3600 and brain.GridPresence:GetInferredStatus(place) ~= 'Allied' then
                    table.insert(from and NavUtils.CanPathTo(self.MovementLayer, from, place) and near or far, place)
                end
            end
            if near[1] then
                return near[Random(1, table.getn(near))], true
            end
        end
        if far[1] then
            return far[Random(1, table.getn(far))], false
        end
    end

    --- The way to the group's target although it passes the enemy's guns: whether it takes it now
    local function TakesTheWay(self)
        local wait = self.RefusedFor or 300
        if not self.RefusedAt or GetGameTick() - self.RefusedAt < wait then
            return false
        end
        local field = self.LocationToRaid and 'LocationToRaid' or 'LocationToAttack'
        local from, to = self:GetPlatoonPosition(), self[field]
        if not from or not to or rawget(to, 'AtAnyThreat') or not NavUtils.CanPathTo(self.MovementLayer, from, to) then
            return false
        end
        self.RefusedAt = nil
        self.RefusedFor = math.min(2 * wait, 1200)
        self[field] = { to[1], to[2], to[3], AtAnyThreat = true }  -- (sim/NavUtils.lua reads it)
        return true
    end

    --- A group that retreats, and no longer moves although it is not where it goes back to, looks for a target again
    local function EndsItsRetreat(self, since)
        local last, still = self:GetPlatoonPosition(), 0
        while last do
            WaitTicks(30)
            if IsDestroyed(self) or self.StateName ~= 'Retreating' or self.RetreatsSince ~= since then return end
            local position = self:GetPlatoonPosition()
            if not position then return end
            still = Apart(position, last) < 0.25 and still + 1 or 0
            last = position
            if still >= 5 then
                return self:ChangeStateExt(self.Searching)
            end
        end
    end

    local function ChangeState(self, name, state)
        if not name or IsDestroyed(self) then
            return Change(self, name, state)
        end

        local now = self.StateName
        local nothingHere = false
        if name ~= self.Searching then
            self.SeesNothing = nil
        end
        if now == 'Navigating' and name == self.RaidingOpportunity and self.OpportunityToRaid then
            name = LeavesItsWay(self)
            if not name or IsDestroyed(self) then return end
        elseif now == 'Searching' and name == self.Searching then
            Gathers(self)
            if IsDestroyed(self) then return end
            if self.AttackingTarget and self.RaidingOpportunity then  -- (an attack, not a guard)
                -- (it knows of no enemy it has a way to: after half a minute it goes and looks)
                self.SeesNothing = (self.SeesNothing or 0) + 1
                local position = self:GetPlatoonPosition()
                if self.SeesNothing >= 6 and position then
                    self.SeesNothing = nil
                    local place, byLand = GoalElsewhere(self, position)
                    if place and byLand then
                        self.LocationToAttack = { place[1], place[2], place[3] }
                        name = self.Navigating
                    end
                end
            end
        elseif now == 'RaidingTarget' then
            local position, goal = self:GetPlatoonPosition(), self.LocationToRaid
            if name == self.Searching and position and goal and Apart(position, goal) < 3600
                and self:GetBrain():GetThreatAtPosition(goal, 0, true, 'Economy') == 0 then
                nothingHere = true
                self.RaidsHere = (self.RaidsHere or 0) + 1
                WaitTicks(20)
                if IsDestroyed(self) then return end
                if self.RaidsHere >= 3 then
                    self.RaidsHere = nil
                    self.NothingToRaid = (self.NothingToRaid or 0) + 1
                    if self.NothingToRaid >= 3 and self.LocationType and self.Transporting then  -- (not the simple raid)
                        -- (it goes to and fro between places with nothing there: it attacks, as a raid does that knows of no place at all)
                        local brain, units = self:GetBrain(), self:GetPlatoonUnits()
                        local platoon = brain:MakePlatoon('', '')
                        brain:AssignUnitsToPlatoon(platoon, units, 'attack', 'None')
                        import('/lua/aibrains/platoons/platoon-adaptive-attack.lua').AssignToUnitsMachine({ LocationType = self.LocationType }, platoon, units)
                        return
                    end
                    local place, byLand = GoalElsewhere(self, position)
                    if place and (byLand or self.Transporting) then
                        self.LocationToRaid = place
                        name = byLand and self.Navigating or self.Transporting
                    end
                end
            else
                self.RaidsHere = nil
                self.NothingToRaid = nil
            end
        elseif now == 'Navigating' then
            self.RaidsHere = nil
            local position, goal = self:GetPlatoonPosition(), self.LocationToRaid or self.LocationToAttack
            if name == self.Searching and position and goal and Apart(position, goal) < 3600 then
                self.RefusedFor = nil  -- (it was there)
            end
        end
        if now ~= 'Searching' and now ~= 'Navigating' and now ~= 'Transporting' and not nothingHere then
            self.RefusedAt = nil
            if now == 'RaidingTarget' or now == 'AttackingTarget' then
                self.RefusedFor = nil  -- (it was there)
            end
        end
        if now == 'RaidingOpportunity' then
            self.NothingToRaid = nil
            if name == self.Error and self.Searching then
                self.RaidsAnew = (self.RaidsAnew or 0) + 1
                name = self.RaidsAnew < 3 and self.RaidingOpportunity or self.Searching
                local place = self.OpportunityToRaid
                if name == self.Searching and place then
                    self.LeftAlone = { place[1], place[2], place[3], Until = GetGameTick() + 1200 }
                end
            end
            if name ~= self.RaidingOpportunity then
                self.RaidsAnew = nil
            end
        elseif now == 'Transporting' then
            self.RefusedAt = name == self.Searching and (self.RefusedAt or GetGameTick()) or nil
            if self.RefusedAt and GetGameTick() - self.RefusedAt >= 900 then
                -- (no transport for a minute and a half: where its goal has no way by land it goes to a place that has one meanwhile)
                local field = self.LocationToRaid and 'LocationToRaid' or 'LocationToAttack'
                local position, goal = self:GetPlatoonPosition(), self[field]
                if position and goal and not HasWay(self, Footing(self) or position, goal) then
                    self.RefusedAt = GetGameTick()
                    local place, byLand = GoalElsewhere(self, position)
                    if place and byLand then
                        self.RefusedAt = GetGameTick() - (self.RefusedFor or 300)  -- (also where that way passes guns)
                        self[field] = { place[1], place[2], place[3] }
                        name = self.Navigating
                    end
                end
            end
        elseif now == 'Navigating' then
            if name ~= self.Transporting then
                self.RefusedAt = nil
            elseif TakesTheWay(self) then
                name = self.Navigating
            end
            if name == self.AttackingTarget and self.GuardUnit and self.UnitToGuard
                and (not self.TargetToAttack or IsDestroyed(self.TargetToAttack)) then
                name = self.GuardUnit
            end
        elseif now == 'Retreating' and self.ThreatToEvade and rawget(self.ThreatToEvade, 'Near') then
            WaitTicks(30)  -- (next to no way back: it stands and fights a moment, else it would ask again every other tick)
            if IsDestroyed(self) then return end
        end

        -- (a base that is gone: the groups ask for its place on their way, and their thread ended there)
        local bases = self.LocationType and self:GetBrain().BuilderManagers
        if name == self.Navigating and bases and not bases[self.LocationType] and bases['MAIN'] then
            self.LocationType = 'MAIN'
        end

        if name == self.Retreating and self.ThreatToEvade then
            for _, unit in self:GetPlatoonUnits() do
                local place = unit:GetPosition()
                if NavUtils.GetLabel('Land', place) then
                    rawset(self.ThreatToEvade, 'From', { place[1], place[2], place[3] })
                    break
                end
            end
        end
        if name == self.Retreating and self.Searching then
            self.RetreatsSince = GetGameTick()
            self:ForkThread(EndsItsRetreat, self.RetreatsSince)
        end
        return Change(self, name, state)
    end

    AIPlatoon.ChangeState = ChangeState
    if AIPlatoon.__spec then AIPlatoon.__spec.ChangeState = ChangeState end
end
