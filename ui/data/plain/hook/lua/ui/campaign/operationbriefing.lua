-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- The briefing's film stopped by its button: the other buttons go on first, so that Restart has its voice again and the
-- button its picture, and no voice stays stopped behind the briefing (Skip, Back, Escape, Launch).
do
    local held = false
    function PauseVoice(category, pause)  -- (this file's calls only)
        held = pause
        return _G.PauseVoice(category, pause)
    end
    local gameCreate = CreateUI
    function CreateUI(...)
        held = false
        local buttons, gameButton = {}, UIUtil.CreateButtonStd
        UIUtil.CreateButtonStd = function(...)
            local button = gameButton(unpack(arg))
            table.insert(buttons, {file = arg[2], button = button})
            return button
        end
        local ok, result = pcall(gameCreate, unpack(arg))
        UIUtil.CreateButtonStd = gameButton
        if not ok then error(result, 0) end
        local play = false
        for _, one in buttons do
            if one.file == '/dialogs/movie-control/nav-pause' then play = one.button end
        end
        for _, one in buttons do
            local button = one.button
            if play and button ~= play and button.OnClick then
                local gameClick = button.OnClick
                button.OnClick = function(...)
                    if held then play.OnClick(play) end
                    return gameClick(unpack(arg))
                end
            end
        end
        return result
    end
end
