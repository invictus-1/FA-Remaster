-- FA Remastered, the engine's script fixes (docs/deviations.md 33). Joined to the end of /lua/sim/NavUtils.lua when Sim::fixes is on.
--
-- The places some way off that can be reached from a point: none where the ground there is narrow or small. The answer was an
-- empty list then, though its askers only look for no list ('NoResults', as its companions name it): the groups of tanks that
-- attack or raid asked for the first of none, their thread ended with an error, and they stood where they were from then on.
local Directions = DirectionsFrom
function DirectionsFrom(layer, origin, distance, threshold, cache)
    local places, count = Directions(layer, origin, distance, threshold, cache)
    if places and count == 0 then
        return nil, 'NoResults'
    end
    return places, count
end

-- A way back from a threat (docs/deviations.md 37). There was none where the ground is smaller than the way asked for, or where
-- the middle of the group, from which it is asked, lies on a rock or a cliff. The askers (the groups of FAF's adaptive computer
-- player) then ended their thread, or went into a state that only waits, and stood there until the enemy had destroyed them. Here
-- a shorter way is looked for, and from where a unit of the group stands if its middle lies on other ground than that
-- (aibrains/platoons/platoon-base.lua puts the place into the threat). Where there is none at all the answer is the group's own
-- place. A mark tells it that the way was next to none.
local Retreat = RetreatDirectionFrom
local function ShorterRetreat(layer, origin, threat, distance)
    return Retreat(layer, origin, threat, distance)
        or Retreat(layer, origin, threat, 0.5 * distance)
        or Retreat(layer, origin, threat, 0.25 * distance)
end

function RetreatDirectionFrom(layer, origin, threat, distance)
    local from = rawget(threat, 'From')
    if not from or GetLabel(layer, from) == GetLabel(layer, origin) then
        from = origin
    end
    local place = ShorterRetreat(layer, from, threat, distance) or { origin[1], origin[2], origin[3] }
    local dx, dz = place[1] - origin[1], place[3] - origin[3]
    if dx * dx + dz * dz < 1225 then  -- (35: the groups' own measure of being there)
        rawset(threat, 'Near', true)
    end
    return place
end

-- The way that avoids the enemy's guns: a group that found none for long enough (docs/deviations.md 37, aibrains/platoons/
-- platoon-base.lua) asks for the way as it is.
local WayWithThreat = PathToWithThreatThreshold
function PathToWithThreatThreshold(layer, origin, destination, aibrain, threatFunc, threatThreshold, threatRadius)
    local path, reason, distance, threats, count = WayWithThreat(layer, origin, destination, aibrain, threatFunc, threatThreshold, threatRadius)
    if not path and reason == 'TooMuchThreat' and rawget(destination, 'AtAnyThreat') then
        return PathTo(layer, origin, destination)
    end
    return path, reason, distance, threats, count
end

-- A game made with 1.3 or later goes on from here with /lua/fixes/sim/NavUtils.lua (docs/deviations.md 37).
-- A game of 1.0 to 1.2 never reads that file, and nothing is added here that makes an object of its own, as a function or a
-- table would, even in a branch that does not run: their serials decide the order of some walks, and the recordings of those
-- games would drift.
if rawget(_G, 'Remastered') and (Remastered.OrderVersion or 0) >= 3 then
    PathToWithThreatThreshold = import('/lua/fixes/sim/navutils.lua').Extend(PathToWithThreatThreshold)
end
