-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- Two old faults of the original's mended. The idle engineers' and factories' tabs go when no army is looked at any more
-- (they stayed with their old numbers).
do
    local gameChanged = FocusArmyChanged
    function FocusArmyChanged()
        gameChanged()
        if GetFocusArmy() ~= -1 then return end
        for _, tab in {'idleEngineers', 'idleFactories'} do
            if controls[tab] then
                controls[tab]:Destroy()
                controls[tab] = nil
            end
        end
    end
    -- A grey icon in the idle factories' list holds no factory (it still selected those that had stood there).
    local gameList = CreateIdleFactoryList
    function CreateIdleFactoryList(parent, units)
        local list = gameList(parent, units)
        local gameUpdate = list.Update
        list.Update = function(self, now)
            gameUpdate(self, now)
            for _, icons in self.icons do
                for _, icon in icons do
                    if icon.count and icon.count:GetText() == '' then icon.units = nil end
                end
            end
        end
        list:Update(units)
        return list
    end
end
