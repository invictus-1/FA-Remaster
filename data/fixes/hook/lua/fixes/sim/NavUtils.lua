-- FA Remastered, the engine's script fixes (docs/deviations.md 37). Called at the end of /lua/sim/NavUtils.lua in a game made with 1.3 or
-- later, over what stands there for the games of before.
--
-- The way that avoids the enemy's guns, or the way as it is for a group that found none for long enough (the goal's mark AtAnyThreat).
-- Where the goal lies in the same section of the ground as the asker (up to 45 units apart on a map of 10 km, 180 on one of 40 km) the
-- search ended before it had looked at anything, and the answer was 'TooMuchThreat' without a threat: the group asked for a transport. The
-- way is the goal itself. The same for a goal in a corner too small for the search to reach: no step came back, and the group stood.
function Extend(Way)
    return function(layer, origin, destination, aibrain, threatFunc, threatThreshold, threatRadius)
        local path, reason, distance, threats, count = Way(layer, origin, destination, aibrain, threatFunc, threatThreshold, threatRadius)
        local here = not path and reason == 'TooMuchThreat' and count == 0
        if here or path and rawget(destination, 'AtAnyThreat') and table.getn(path) == 0 then
            return { { destination[1], destination[2], destination[3] } }, 1,
                VDist2(origin[1], origin[3], destination[1], destination[3]), threats, 0
        end
        return path, reason, distance, threats, count
    end
end
