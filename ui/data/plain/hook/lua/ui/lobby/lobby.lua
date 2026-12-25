-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- (only for our hook to wrap: the plain lobby makes an AI's data itself, and our own AI does not play without FAF)
function GetAIPlayerData()
    return {}
end

-- Back from the lobby, Escape in the main menu asks about leaving again: the game left the lobby's own answer in place,
-- a script error by then.
do
    local gameReturn = ReturnToMenu
    function ReturnToMenu()
        gameReturn()
        local menu = import('/lua/ui/menus/main.lua')
        if rawget(menu, 'ButtonExit') then import('/lua/ui/uimain.lua').SetEscapeHandler(function() menu.ButtonExit() end) end
    end
end

-- The map played last is gone, or was one of FAF's (both ways to play share the profile): the lobby came up without a map, its
-- preview empty and "missing map" in its chat. The game's own first map then.
do
    local gameHost = HostGame
    function HostGame(name, scenario, ...)
        if scenario and scenario ~= "" and not DiskGetFileInfo(scenario) then
            local first = import('/lua/ui/uiutil.lua').defaultScenario
            if first and DiskGetFileInfo(first) then
                LOG("FA Remastered: the map played last is not here (" .. scenario .. "): " .. first)
                scenario = first
            end
        end
        return gameHost(name, scenario, unpack(arg))
    end
end
