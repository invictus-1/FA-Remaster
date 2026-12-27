-- FA Remastered, the engine's script fixes (docs/deviations.md 30). Joined to the end of /lua/aibrain.lua when Sim::fixes is on.

do
    -- When a transport had no room for some of a group, the script named the computer player twice in handing those over to a group
    -- of their own: an error, and with it the whole group's plan came to an end where it stood. The second naming is passed over.
    local Assign = AIBrain.AssignUnitsToPlatoon
    AIBrain.AssignUnitsToPlatoon = function(self, platoon, units, squad, formation, last)
        if platoon == self then
            return Assign(self, units, squad, formation, last)
        end
        return Assign(self, platoon, units, squad, formation)
    end
end
