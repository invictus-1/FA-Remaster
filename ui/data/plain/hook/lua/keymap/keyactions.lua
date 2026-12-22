-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- The camera spots 1..9 as actions (our key mapper hook gives them their keys).
for spot = 1, 9 do
    keyActions['SaveCameraPosition' .. spot] = {
        action = 'UI_Lua import("/lua/usercamera.lua").SaveCameraPosition(' .. spot .. ')', category = 'camera', order = 100 + spot,
    }
    keyActions['RestoreCameraPosition' .. spot] = {
        action = 'UI_Lua import("/lua/usercamera.lua").RestoreCameraPosition(' .. spot .. ')', category = 'camera', order = 110 + spot,
    }
end
keyActions['RestorePreviousCameraPosition'] = {
    action = 'UI_Lua import("/lua/usercamera.lua").RestorePreviousCameraPosition()', category = 'camera', order = 120,
}
