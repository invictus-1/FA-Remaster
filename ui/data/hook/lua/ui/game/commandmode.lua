-- FA Remastered: units the spawner makes for the player's defeated army give him that army back (this file is a hook: the
-- program reads it after the game's /lua/ui/game/commandmode.lua, which stays as it is). FAF's "Debug Spawn and Army
-- Focus" window places its units through the build mode, `cheat` and `army` in the mode's data. The rest is in
-- gameresult.lua's hook (RemasterSpawnedFor); without FAF the spawner makes no unit for a defeated army, as in the original.
local RemasterGameOnCommandIssued = OnCommandIssued
if type(RemasterGameOnCommandIssued) == 'function' and type(GetCommandMode) == 'function' then
    function OnCommandIssued(command)
        local data = GetCommandMode()[2]  -- (looked at first: the order may end the mode)
        local army = type(data) == 'table' and data.cheat and not data.prop and not data.MeshOnly and data.army
        RemasterGameOnCommandIssued(command)
        if army then import("/lua/ui/game/gameresult.lua").RemasterSpawnedFor(army) end
    end
end
