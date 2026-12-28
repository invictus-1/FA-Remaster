-- FA Remastered, the engine's script fixes (docs/deviations.md 29). Joined to the end of /lua/AI/GridBrain.lua when Sim::fixes is on.
--
-- How many engineers are out to reclaim in a cell of the map: the living ones. A dead engineer was counted until the garbage
-- collector had cleared his entry, minutes later: in a match reported by axisrow (issue 34) all 101 engineers counted after 33
-- minutes were dead, and cells full of them got no engineer any more. When the collector comes must not decide a match either.
-- And only those still at it there. An engineer who has gone on to another cell, or whose group has been given up, stayed in the
-- old cell's list for good: nothing takes him off it. A few of them close a cell to every other engineer.
local AddReclaimingEngineer = GridBrain.AddReclaimingEngineer
GridBrain.AddReclaimingEngineer = function(self, cell, engineer)
    local group = engineer.AIPlatoonReference
    engineer.ReclaimingCell = cell
    engineer.ReclaimingGroup = group and not IsDestroyed(group) and group or false
    return AddReclaimingEngineer(self, cell, engineer)
end

GridBrain.CountReclaimingEngineers = function(self, cell)
    local count = 0
    for _, engineer in cell.EngineersReclaiming do
        local group = engineer.ReclaimingGroup
        if not engineer.Dead and engineer.ReclaimingCell == cell
            and (not group or (engineer.AIPlatoonReference == group and not IsDestroyed(group))) then
            count = count + 1
        end
    end
    return count
end
