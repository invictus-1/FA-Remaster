-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- M28AI needs FAF's scripts: it cannot be chosen here, and one that is on all the same is passed over.
local function NeedsFaf(uid)
    return type(uid) == 'string' and (uid == '0d29f3a8-74a8-4458-ad1e-a1609bca6973' or string.find(uid, '^fnewm028%-') ~= nil)
end

-- The mods chosen here are kept apart from those chosen with FAF: the plain mods window saves its whole list, and
-- would switch M28AI and FAF's own mods off for the next game with FAF. (The game file's functions, and our hook after
-- this one, ask for the setting through these.)
local places = { active_mods = 'active_mods_plain' }
local gameGetPreference, gameSetPreference = GetPreference, SetPreference
function GetPreference(name, default)
    return gameGetPreference(places[name] or name, default)
end
function SetPreference(name, value)
    gameSetPreference(places[name] or name, value)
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
