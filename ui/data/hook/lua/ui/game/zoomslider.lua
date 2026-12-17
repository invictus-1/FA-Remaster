-- FA Remastered: this file's own list of camera positions (add_cam_position, next_cam_position) for a saved game and
-- back from it (/moho64ui/lua/savedgame.lua). Read with the game's file as one chunk, so it knows that file's locals.
function RemasterPositionsToSave()
    return { list = cameraPositions, at = currentCamSetting }
end

function RemasterPositionsFromSave(saved)
    cameraPositions, currentCamSetting = saved.list, saved.at
end
