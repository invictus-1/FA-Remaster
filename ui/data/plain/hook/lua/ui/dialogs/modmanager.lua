-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): the original's mods window.
-- A click on the exclusive mod that is on asks whether to switch it off; "Yes" switched it off and on again at once
-- (the game's file goes on with the click that brought the question, and that one finds the mod off).
local list
local pressed  -- the exclusive row that was on when the player's last press reached it
local gameGroup = Group
Group = function(parent, name)
    local group = gameGroup(parent, name)
    list = list or group
    return group
end

local gameCreateDialog = CreateDialog
function CreateDialog(over, inLobby, exitBehavior, useCover, modStatus)
    modStatus = modStatus or LocalModStatus()
    list, pressed = nil, nil
    gameCreateDialog(over, inLobby, exitBehavior, useCover, modStatus)
    for _, row in list and list.controlList or {} do
        local status = modStatus[row.modInfo.uid]
        local exclusive = row.modInfo.exclusive and status and status.cantoggle
        local gameToggle, gameHandleEvent = row.Toggle, row.HandleEvent
        row.HandleEvent = function(self, event)
            if event.Type == 'ButtonPress' or event.Type == 'ButtonDClick' then
                pressed = exclusive and self.active and self or nil
            end
            return gameHandleEvent(self, event)
        end
        if exclusive then
            row.Toggle = function(self)
                if pressed == self and not self.active then
                    pressed = nil
                    return
                end
                return gameToggle(self)
            end
        end
    end
end
