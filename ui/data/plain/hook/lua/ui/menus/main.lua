-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- The Steam edition's "Matchmaking" asks Steam's own functions, which this program does not have: the click ended in a
-- script error and the player saw nothing. It says what is so instead. (The menu's CreateUI makes its button's function
-- anew each time.)
RemasterMatchmakingBox = false  -- (the last box, for the tests)
local plainCreateUI = CreateUI
function CreateUI(...)
    local result = plainCreateUI(unpack(arg))
    function ButtonMatchmaking()
        local text = "FA Remastered has no Steam matchmaking. For games over the internet there is FAF: faforever.com"
        RemasterMatchmakingBox = import('/lua/ui/uiutil.lua').ShowInfoDialog(GetFrame(0), LOC(text), "<LOC _OK>")
    end
    return result
end
