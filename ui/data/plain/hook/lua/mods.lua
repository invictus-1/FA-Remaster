-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- The original M28AI needs FAF's scripts, and our fix for BlackOps FAF: Unleashed a mod that does: they cannot be chosen here, and
-- one that is on all the same is passed over. So is our M28AI: its two entries in the skirmish setup bring it (/moho64ui/lua/m28plain.lua).
local function NeedsFaf(uid)
    return type(uid) == 'string' and (uid == '0d29f3a8-74a8-4458-ad1e-a1609bca6973' or uid == 'e32a0838-5cd0-416a-8b73-bf22e9b8fb1f'
        or string.find(uid, '^fnewm028%-') ~= nil)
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

-- What a mod needs, what of it is not here, and what does not go with it. (The game's own followed two mods that need
-- each other round and round until the script stopped: neither could be switched on.)
function GetDependencies(uid)
    local all = AllMods()
    local requires, missing, conflicts = {}, {}, {}
    local open, seen = {uid}, {[uid] = true}
    while open[1] do
        local at = table.remove(open)
        local mod = all[at]
        if mod then
            for _, other in mod.conflicts or {} do
                if all[other] then conflicts[other] = true end
            end
            for other, info in all do
                for _, named in info.conflicts or {} do
                    if named == at and other ~= at then conflicts[other] = true end
                end
            end
            for _, need in mod.requires or {} do
                if not all[need] then
                    missing[need] = true
                elseif not seen[need] then
                    seen[need], requires[need] = true, true
                    table.insert(open, need)
                end
            end
        end
    end
    local function Some(t) if next(t) ~= nil then return t end end
    return {requires = Some(requires), missing = Some(missing), conflicts = Some(conflicts)}
end
