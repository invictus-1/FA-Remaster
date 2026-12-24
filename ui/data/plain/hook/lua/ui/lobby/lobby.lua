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
