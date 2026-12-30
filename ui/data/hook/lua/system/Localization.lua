-- FA Remastered: our own texts in the player's language (GitHub issue 26; this file is a hook: the program reads it after
-- the game's /lua/system/Localization.lua, in the same chunk). The game's texts have keys and its loc files; ours are plain
-- English in the scripts, and the English text is the key: LOC looks it up in the language's file, ui/data/loc/<language>.txt
-- (text only: the host reads and checks it, ui/user/translation.h). A text without a translation shows in English.
-- Nothing here for the simulation, or with an older program (no moho64ui_Translation).
if rawget(_G, 'moho64ui_Translation') then
    local texts = nil
    local gameLOC = LOC
    local gameLoadLanguage = loadLanguage

    -- "Exit to Windows" where the program does not run on Windows: the game's text at its own key, for its menus and the
    -- score's button alike. The languages that do not name Windows (French, Simplified Chinese) keep theirs.
    local desktop = {
        us = "Exit to Desktop", de = "Zum Desktop", es = "Salir al escritorio", it = "Torna al desktop",
        pl = "Wyjdź do pulpitu", cz = "Návrat na plochu", ru = "Выйти на рабочий стол", tw = "返回桌面",
    }
    local windows = not rawget(_G, 'moho64ui_HasDirect3D12') or moho64ui_HasDirect3D12()

    local function LoadTexts()
        local own = not windows and desktop[string.lower(__language or 'us')]
        if own and loc_table then loc_table._Exit_to_Windows = own end
        texts = nil
        if __language then  -- (English has no file: the program is told the language, for the font of Chinese letters)
            texts = moho64ui_Translation(__language)
        end
    end

    -- (the chunk's own local: `language`, the options' change of it, calls this one from now on)
    loadLanguage = function(la)
        gameLoadLanguage(la)
        LoadTexts()
    end

    function LOC(str)
        if texts then
            local own = texts[str or false]
            if own then return LocExpand(own) end
        end
        return gameLOC(str)
    end

    -- The program's own sentence or a part of one (the menu's notice lines): our translation, or the very same text. Not
    -- through the game's LOC: a file's name or a cause may hold a { or a <LOC of its own.
    function RemasterOwnText(str)
        return texts and texts[str] or str
    end

    -- (for the tests: as on another system; the game's text comes back with loadLanguage)
    function RemasterSystemForTests(isWindows)
        windows = isWindows
        loadLanguage(__language)
    end

    -- (for the tests: other texts than the file's; nil: the file's again)
    function RemasterTextsForTests(other)
        if other then texts = other else LoadTexts() end
    end

    LoadTexts()
end
