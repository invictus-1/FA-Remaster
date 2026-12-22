-- FA Remastered: whether the profile dialog is up (ours, not the game's; hooked onto /lua/ui/dialogs/profile.lua).
-- RemasterPanel: the dialog while it is up. The profile it is on is not chosen for good before OK (Cancel puts the one
-- before back, without putting its options in force), so nothing of ours changes that profile meanwhile
-- (/moho64ui/lua/firstadvice.lua).
RemasterPanel = false

local baseCreateDialog = CreateDialog
function CreateDialog(exitBehavior)
    -- (the dialog has gone and the profile's options are in force: a fresh profile's first start on graphics built into the
    -- processor follows at once, before anybody can open the Options on what is about to change)
    RemasterPanel = baseCreateDialog(function()
        if exitBehavior then exitBehavior() end
        pcall(function() import("/moho64ui/lua/firstadvice.lua").StartLow() end)
    end)
    return RemasterPanel
end
