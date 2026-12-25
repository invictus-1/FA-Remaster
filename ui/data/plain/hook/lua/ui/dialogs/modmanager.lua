-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): the original's mods window.
-- A click on the exclusive mod that is on asks whether to switch it off; "Yes" switched it off and on again at once
-- (the game's file goes on with the click that brought the question, and that one finds the mod off).
local list
local gameGroup = Group
Group = function(parent, name)
    local group = gameGroup(parent, name)
    list = list or group
    return group
end

local gameCreateDialog = CreateDialog
function CreateDialog(over, inLobby, exitBehavior, useCover, modStatus)
    list = nil
    gameCreateDialog(over, inLobby, exitBehavior, useCover, modStatus)
    for _, row in list and list.controlList or {} do
        if row.modInfo.exclusive and row.Toggle and row.HandleEvent then
            local gameToggle, gameHandleEvent = row.Toggle, row.HandleEvent
            row.HandleEvent = function(self, event)
                self.wasOn = self.active  -- as the click finds it
                return gameHandleEvent(self, event)
            end
            row.Toggle = function(self)
                if self.wasOn and not self.active then
                    self.wasOn = nil
                    return
                end
                return gameToggle(self)
            end
        end
    end
end
