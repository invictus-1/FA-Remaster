-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- M28AI needs FAF's scripts: it cannot be chosen here, and one that is on in the player's settings is passed over
-- (the settings keep it for the next start with FAF).
local function NeedsFaf(uid)
    return type(uid) == 'string' and (uid == '0d29f3a8-74a8-4458-ad1e-a1609bca6973' or string.find(uid, '^fnewm028%-') ~= nil)
end

local gameAllMods = AllMods
function AllMods()
    local all = gameAllMods()
    for uid, mod in all do
        if NeedsFaf(uid) then mod.selectable = false end
    end
    return all
end

local gameGetSelectedMods = GetSelectedMods
function GetSelectedMods()
    local kept = {}
    for uid, on in gameGetSelectedMods() do
        if not NeedsFaf(uid) then kept[uid] = on end
    end
    return kept
end
