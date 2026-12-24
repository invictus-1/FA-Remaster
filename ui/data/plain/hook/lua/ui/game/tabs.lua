-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
function FocusArmyChanged()  -- (nothing of the plain menu hangs on the army looked at)
end

-- "Are you sure you'd like to quit?" of a replay: Escape is its No (the game names a third button, which it has not).
actions.EndMPGame = function()
    UIUtil.QuickDialog(GetFrame(0), "<LOC EXITDLG_0001>Are you sure you'd like to quit?",
        "<LOC _Yes>", EndGame,
        "<LOC _No>", nil,
        nil, nil,
        true,
        {escapeButton = 2, enterButton = 1, worldCover = true})
end
