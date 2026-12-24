-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): one
-- player's ping kept everybody else's from being seen for a second, an enemy's too, and the map markers of a beaten player
-- stayed on the allies' maps for good.
do
    local before, waiting = SpawnPing, {}
    function SpawnPing(data)
        local owner = data.Owner
        if waiting[owner] then return end
        PingLocked = false
        before(data)
        if PingLocked then
            waiting[owner] = true
            ForkThread(function() WaitSeconds(1) waiting[owner] = nil end)
        end
    end
    function OnArmyDefeat(armyID)
        local owner = armyID - 1
        for id, _ in PingMarkers[owner] or {} do
            SendData({ Action = 'delete', ID = id, Owner = owner })
        end
        PingMarkers[owner] = {}
    end
end
