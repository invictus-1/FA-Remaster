-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- Two old faults of the original's mended. The map options' button comes up again when its box is closed by another menu
-- (it stayed down, and the next click was a script error).
do
    local gameClose = CloseMapDialog
    function CloseMapDialog()
        gameClose()
        GetButton('mapoptions'):SetCheck(false, true)
    end
    -- The range overlay comes back after a cinematic only when it was on before.
    local gamePre, gamePost, was = PreNIS, PostNIS, nil
    function PreNIS()
        was = GetButton('military'):IsChecked()
        gamePre()
    end
    function PostNIS()
        if was ~= false then gamePost() end
        was = nil
    end
end
