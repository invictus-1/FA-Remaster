-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
SearchInUnit = false  -- (no search box here: our hook leaves the window as it is)

-- Units made here for the player's defeated army give him that army back (RemasterSpawnedFor in the hook of
-- gameresult.lua). This window makes them by the console's CreateUnit <unit> <army, from 0> <x> <y>, given to
-- ConExecuteSave; the function below is this file's own, seen by the game's code above only.
function ConExecuteSave(command)
    _G.ConExecuteSave(command)
    local _, _, army = string.find(command, "^CreateUnit %S+ (%-?%d+)")
    if army then import("/lua/ui/game/gameresult.lua").RemasterSpawnedFor(tonumber(army) + 1) end
end
