-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- What our key hook and the command palette ask beside the plain game's own functions.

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
