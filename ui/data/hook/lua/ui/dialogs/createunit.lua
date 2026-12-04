-- FA Remastered: the unit spawner's search made light (this file is a hook: the program reads it after the game's
-- /lua/ui/dialogs/createunit.lua, which stays as it is). Chris's test of 2026-12-03: "there are times where I'd search
-- for a unit and it causes a lag spike" (Alt-F2, FAF's "Debug Spawn and Army Focus" window, his mods' units). Each key
-- typed in the search box filters every unit again through SearchInUnit, which looks up and lowers the unit's
-- description and name (LOC, string.lower) at every key. Here each unit's lowered description and name are worked out
-- the first time the search meets the unit and kept; the test is the game's own: the id, the description or the name
-- holds the typed text (string.find, the text lowered). The list's sorted order is made once too: the hook of
-- createunit.logic.lua beside this one. Measured by ui/tests/spawn_search.lua. A FAF without SearchInUnit keeps its own.
local RemasterGameSearchInUnit = SearchInUnit
if type(RemasterGameSearchInUnit) == 'function' then
    local remasterLowered = {}  -- unit id -> { the description lowered, the name lowered }
    local remasterText, remasterTextLowered = nil, nil

    function SearchInUnit(id, text)
        local kept = remasterLowered[id]
        if not kept then
            local bp = __blueprints[id]
            if not bp then return RemasterGameSearchInUnit(id, text) end
            kept = { string.lower(LOC(bp.Description or '')), string.lower(LOC(bp.General.UnitName or '')) }
            remasterLowered[id] = kept
        end
        if text ~= remasterText then remasterText, remasterTextLowered = text, string.lower(text) end
        local t = remasterTextLowered
        return string.find(id, t) or string.find(kept[1], t) or string.find(kept[2], t)
    end
end
