-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- The minimap's "Resources" is kept from match to match: the game writes the choice under one name and reads another.
do
    local gameCreate = CreateMinimap
    function CreateMinimap(parent)
        local kept = Prefs.GetFromCurrentProfile('MiniMap_resource_icons')
        if kept ~= nil then minimap_resources = kept end
        return gameCreate(parent)
    end
end
