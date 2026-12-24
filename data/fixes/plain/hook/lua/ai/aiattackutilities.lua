-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): before a
-- computer player's land platoon calls transports it asks whether its goal lies in water, but it asked with the goal's
-- height in the place of its second coordinate: for a point at the map's edge. The two heights are those of the goal now.
do
    local send, terrain, surface = SendPlatoonWithTransports, GetTerrainHeight, GetSurfaceHeight
    local goal = false      -- set for the two questions at the start of the function alone (nothing waits between them)
    function GetTerrainHeight(x, z)
        return terrain(x, goal and goal[3] or z)
    end
    function GetSurfaceHeight(x, z)
        local to = goal and goal[3] or z
        goal = false
        return surface(x, to)
    end
    function SendPlatoonWithTransports(aiBrain, platoon, destination, bRequired, bSkipLastMove)
        GetMostRestrictiveLayer(platoon)
        goal = platoon.MovementLayer == 'Land' and destination
        return send(aiBrain, platoon, destination, bRequired, bSkipLastMove)
    end
end
