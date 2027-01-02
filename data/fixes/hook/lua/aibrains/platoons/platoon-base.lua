-- FA Remastered, the engine's script fixes (docs/deviations.md 37, "A group that gives up"). Joined to the end of
-- /lua/aibrains/platoons/platoon-base.lua when Sim::fixes is on; never in the playback of the original's replays.
--
-- Ways in which a group of FAF's adaptive computer player stood where it was until the enemy had destroyed it, seen here as it
-- goes from one state to the next:
-- - It raids a target, finds no spot beside it to move to, and goes into its state Error, which only waits. Here the raid
--   starts anew (its start looks further out, and takes the target itself where there is no spot at all); the third time in
--   a row the group looks for another target.
-- - Every way by land to its target passes the enemy's guns. It asks for a transport then, is refused, looks for a target
--   again, and so on for the rest of the match. Here it takes the way as it is once it has been refused for half a minute on
--   end; for twice as long before the next time, and so on. On that way it looks after itself as on any other.
-- - It retreats and there is no way back: it takes one of its units' places along for the question (sim/NavUtils.lua).
-- - It guards an engineer, reaches him, and has no enemy to attack there: it looked for another engineer. It guards him.
do
    local NavUtils = import('/lua/sim/navutils.lua')
    local Change = AIPlatoon.ChangeState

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
        self.RefusedFor = math.min(2 * wait, 4800)
        self[field] = { to[1], to[2], to[3], AtAnyThreat = true }  -- (sim/NavUtils.lua reads it)
        return true
    end

    local function ChangeState(self, name, state)
        if not name or IsDestroyed(self) then
            return Change(self, name, state)
        end

        local now = self.StateName
        if now ~= 'Searching' and now ~= 'Navigating' and now ~= 'Transporting' then
            self.RefusedAt = nil
            if now == 'RaidingTarget' or now == 'AttackingTarget' then
                self.RefusedFor = nil  -- (it was there)
            end
        end
        if now == 'RaidingOpportunity' then
            if name == self.Error and self.Searching then
                self.RaidsAnew = (self.RaidsAnew or 0) + 1
                name = self.RaidsAnew < 3 and self.RaidingOpportunity or self.Searching
            end
            if name ~= self.RaidingOpportunity then
                self.RaidsAnew = nil
            end
        elseif now == 'Transporting' then
            self.RefusedAt = name == self.Searching and (self.RefusedAt or GetGameTick()) or nil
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

        if name == self.Retreating and self.ThreatToEvade then
            for _, unit in self:GetPlatoonUnits() do
                local place = unit:GetPosition()
                if NavUtils.GetLabel('Land', place) then
                    rawset(self.ThreatToEvade, 'From', { place[1], place[2], place[3] })
                    break
                end
            end
        end
        return Change(self, name, state)
    end

    AIPlatoon.ChangeState = ChangeState
    if AIPlatoon.__spec then AIPlatoon.__spec.ChangeState = ChangeState end
end

-- A game made with 1.3 or later goes on from here with /lua/fixes/aibrains/platoons/platoon-base.lua (docs/deviations.md 37).
-- A game of 1.0 to 1.2 never reads that file, and nothing is added here that makes an object of its own, as a function or a
-- table would, even in a branch that does not run: their serials decide the order of some walks, and the recordings of those
-- games would drift.
if rawget(_G, 'Remastered') and (Remastered.OrderVersion or 0) >= 3 then
    import('/lua/fixes/aibrains/platoons/platoon-base.lua').Extend(AIPlatoon)
end
