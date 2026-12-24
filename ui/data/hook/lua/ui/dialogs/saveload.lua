-- FA Remastered: this dialog's message says so when a file was made with other game files than the ones played now
-- (this file is a hook: the program reads it after the game's /lua/ui/dialogs/saveload.lua, whose local UIUtil this is).
UIUtil = import("/moho64ui/lua/otherfiles.lua").WithReason(UIUtil)

-- The Esc menu opens the load dialog straight on the game's root frame, and a load that worked destroys the dialog's
-- parent: "Cannot destroy the root frame", an error in the log each time, and the clean-up after it was left out. Here the
-- dialog gets a cover of its own on the root frame, gone with it (Cancel destroys only the dialog and then calls exitBehavior).
local gameCreateLoadDialog = CreateLoadDialog
function CreateLoadDialog(parent, exitBehavior, fileType)
    if not parent or parent ~= GetFrame(0) then return gameCreateLoadDialog(parent, exitBehavior, fileType) end
    local cover = UIUtil.CreateScreenGroup(parent, "Load Game over the game")
    cover:DisableHitTest()
    return gameCreateLoadDialog(cover, function(cancelled)
        if not IsDestroyed(cover) then cover:Destroy() end
        if exitBehavior then exitBehavior(cancelled) end
    end, fileType)
end
