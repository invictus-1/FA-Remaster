-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
for spot = 1, 9 do
    keyDescriptions['SaveCameraPosition' .. spot] = 'Save camera spot ' .. spot
    keyDescriptions['RestoreCameraPosition' .. spot] = 'Go to camera spot ' .. spot
end
