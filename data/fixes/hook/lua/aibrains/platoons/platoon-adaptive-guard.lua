-- FA Remastered, the engine's script fixes (docs/deviations.md 37). Joined to the end of
-- /lua/aibrains/platoons/platoon-adaptive-guard.lua when Sim::fixes is on; never in the playback of the original's replays.
--
-- A group that guards FAF's engineers looked once for one that asks for a guard, and ended its thread when none did in that
-- moment; it ended it as well when the engineer it guarded had died. The group stood there for the rest of the match. Here it
-- looks again every five seconds. And its search noted every engineer that asked as guarded, though it took one of them.
do
    local Searching, GuardUnit = AIPlatoonAdaptiveGuardBehavior.Searching, AIPlatoonAdaptiveGuardBehavior.GuardUnit
    local Search, Guard = Searching.Main, GuardUnit.Main

    Searching.Main = function(self)
        while true do
            local asking = {}
            for _, unit in self:GetBrain():GetListOfUnits(categories.ENGINEER - categories.COMMAND, false) do
                if unit.NeedGuard and not unit.BeingGuarded then
                    table.insert(asking, unit)
                end
            end
            self.UnitToGuard = nil
            Search(self)
            for _, unit in asking do
                if unit ~= self.UnitToGuard then
                    unit.BeingGuarded = nil
                end
            end
            -- (a change of state inside comes back here as well: the name tells)
            if IsDestroyed(self) or self.StateName ~= 'Searching' then return end
            WaitTicks(50)
            if IsDestroyed(self) then return end
        end
    end

    GuardUnit.Main = function(self)
        Guard(self)
        if IsDestroyed(self) or self.StateName ~= 'GuardUnit' or self.ExitGuard then return end
        WaitTicks(10)
        if IsDestroyed(self) then return end
        self:ChangeState(self.Searching)
    end
end
