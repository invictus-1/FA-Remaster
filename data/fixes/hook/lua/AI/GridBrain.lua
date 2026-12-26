-- FA Remastered, the engine's script fixes (docs/deviations.md 29). Joined to the end of /lua/AI/GridBrain.lua when Sim::fixes is on.
--
-- How many engineers are out to reclaim in a cell of the map: the living ones. A dead engineer was counted until the garbage
-- collector had cleared his entry, minutes later: in a match reported by axisrow (issue 34) all 101 engineers counted after 33
-- minutes were dead, and cells full of them got no engineer any more. When the collector comes must not decide a match either.
GridBrain.CountReclaimingEngineers = function(self, cell)
    local count = 0
    for _, engineer in cell.EngineersReclaiming do
        if not engineer.Dead then
            count = count + 1
        end
    end
    return count
end
