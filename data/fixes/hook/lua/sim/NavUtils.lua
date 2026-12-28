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
