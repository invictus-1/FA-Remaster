-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- What our key hook and the command palette ask beside the plain game's own functions.

-- The keys are kept apart from FAF's: a map saved with FAF names actions the plain game has not, and saving here must
-- not take them away. (Prefs is the game file's own local: its functions above read and write through this one.)
RemasterUserKeyMapKey = 'UserKeyMapPlain'
local ownPlace = { UserKeyMap = RemasterUserKeyMapKey, UserDebugKeyMap = 'UserDebugKeyMapPlain', UserKeyActions = 'UserKeyActionsPlain' }
local gamePrefs = Prefs
Prefs = {
    GetFromCurrentProfile = function(key) return gamePrefs.GetFromCurrentProfile(ownPlace[key] or key) end,
    SetToCurrentProfile = function(key, value) gamePrefs.SetToCurrentProfile(ownPlace[key] or key, value) end,
}

-- An action's name for the player.
function GetActionName(action)
    local text = import('/lua/keymap/keydescriptions.lua').keyDescriptions[action]
    return text and LOC(text) or action
end

-- The key an action is bound to in a map; nil when it has none.
function IsActionInMap(action, map)
    for key, bound in map do
        if bound == action then return key end
    end
end

function GetCurrentKeyBinding(action)
    return IsActionInMap(action, GetCurrentKeyMap())
end

-- "Ctrl-Alt-S" as { Ctrl = true, Alt = true, key = 'S' }.
function NormalizeKey(combo)
    local parts = { key = '' }
    for word in string.gfind(combo, '[^-]+') do
        if word == 'Ctrl' or word == 'Alt' or word == 'Shift' then parts[word] = true else parts.key = word end
    end
    return parts
end

-- One key's binding taken away, in the player's own map.
function ClearUserKeyMapping(key)
    local map = GetCurrentKeyMap()
    map[key] = nil
    Prefs.SetToCurrentProfile('UserKeyMap', map)
end

-- (the plain game saves its map as it changes it; it has one preset, its default)
function SaveUserKeyMap()
end

function ResetUserKeyMapTo(preset)
    ClearUserKeyMap()
end

-- The game's key bindings window sorts each category's actions by their `order` and stops in a script error at one without
-- (keybindings.lua FormatData): ours have none (FAF's window needs none), nor may a mod's. Those get their place behind the
-- game's, by name.
local gameKeyActions = GetKeyActions
function GetKeyActions(includeDebugKeys)
    local actions = gameKeyActions(includeDebugKeys)
    local without = {}
    for name, action in actions do
        if type(action) == 'table' and type(action.order) ~= 'number' then table.insert(without, name) end
    end
    table.sort(without)
    for i, name in without do actions[name].order = 1000 + i end
    return actions
end
