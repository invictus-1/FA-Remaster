-- FA Remastered: whether the profile dialog is up (ours, not the game's; hooked onto /lua/ui/dialogs/profile.lua).
-- RemasterPanel: the dialog while it is up. The profile it is on is not chosen for good before OK (Cancel puts the one
-- before back, without putting its options in force), so nothing of ours changes that profile meanwhile
-- (/moho64ui/lua/firstadvice.lua).
RemasterPanel = false

local baseCreateDialog = CreateDialog
function CreateDialog(exitBehavior)
    RemasterPanel = baseCreateDialog(exitBehavior)
    return RemasterPanel
end
