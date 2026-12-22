-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- Numbered camera spots of the running game. Our own hook of this file keeps them per map in the player's profile.
StoredCameraSettings = {}
local before = false  -- (where the camera was before the last spot it was sent to)

function SaveCameraPosition(id)
    StoredCameraSettings[id] = GetCamera('WorldCamera'):SaveSettings()
end

function RestoreCameraPosition(id)
    local spot, camera = StoredCameraSettings[id], GetCamera('WorldCamera')
    if not spot then return end
    before = camera:SaveSettings()
    camera:RestoreSettings(spot)
end

function RestorePreviousCameraPosition()
    if before then GetCamera('WorldCamera'):RestoreSettings(before) end
end
