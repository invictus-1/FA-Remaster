-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- Numbered camera spots of the running game. Our own hook of this file keeps them per map in the player's profile.
StoredCameraSettings = {}

function SaveCameraPosition(id)
    StoredCameraSettings[id] = GetCamera('WorldCamera'):SaveSettings()
end

function RestoreCameraPosition(id)
    local spot = StoredCameraSettings[id]
    if spot then GetCamera('WorldCamera'):RestoreSettings(spot) end
end
