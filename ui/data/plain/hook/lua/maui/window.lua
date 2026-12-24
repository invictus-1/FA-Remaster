-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- A window kept from a larger screen opens with its title and left edge on this one (the game's own sum for it has a bracket
-- in the wrong place).
do
    local gameInit = Window.__init
    Window.__init = function(self, parent, title, icon, pin, config, lockSize, lockPosition, prefID, defaultPosition, textureTable)
        gameInit(self, parent, title, icon, pin, config, lockSize, lockPosition, prefID, defaultPosition, textureTable)
        if self.Top() < parent.Top() then self.Top:Set(parent.Top()) end
        if self.Left() < parent.Left() then self.Left:Set(parent.Left()) end
    end
end
