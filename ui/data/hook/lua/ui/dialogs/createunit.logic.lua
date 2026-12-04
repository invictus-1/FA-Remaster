-- FA Remastered: the unit spawner's list made once, not at every key (this file is a hook: the program reads it after
-- the game's /lua/ui/dialogs/createunit.logic.lua, which stays as it is). Chris's test of 2026-12-03: "there are times
-- where I'd search for a unit and it causes a lag spike" (Alt-F2, FAF's "Debug Spawn and Army Focus" window, with his
-- mods' units). Every key typed in its search box runs createunit.lua's RefreshList, which asks GetBlueprintsFor('units')
-- for every unit afresh: the game's list of all units, sorted with a comparison that works out both units' playability
-- and their whole description line (GetUnitDescription: two LOC lookups, five gsubs) at EVERY comparison, about
-- 2 x n x log2(n) descriptions, some 28,000 for 1,335 units: 50 to 200 ms a key (ui/tests/spawn_search.lua, measured
-- 2026-12-04). Here the same order is made once a session: each unit's playability and description worked out once,
-- then sorted by them (playable units first, then the description from Z to A, as the game's comparison), and kept;
-- a later call gives the kept list while the game's list of units has the same length (the blueprints do not change
-- in a session). Units of equal description may stand in another order among themselves than the game's sort left
-- them (its sort is not stable either). Props and templates are the game's own, every time (templates change). A FAF
-- whose file lacks one of the three functions keeps its own (nothing of ours then).
local RemasterGameGetBlueprintsFor = GetBlueprintsFor
if type(RemasterGameGetBlueprintsFor) == 'function' and type(IsUnitPlayable) == 'function' and type(GetUnitDescription) == 'function' then
    local remasterKeptUnits, remasterKeptCount = nil, -1

    function GetBlueprintsFor(mode)
        if mode ~= 'units' then return RemasterGameGetBlueprintsFor(mode) end
        local units = EntityCategoryGetUnitList(categories.ALLUNITS)
        local count = table.getn(units)
        if remasterKeptUnits and remasterKeptCount == count then return remasterKeptUnits end
        local playable, description = {}, {}
        for _, id in units do
            playable[id] = IsUnitPlayable(id) and true or false
            description[id] = GetUnitDescription(id)
        end
        table.sort(units, function(id1, id2)
            local p1, p2 = playable[id1], playable[id2]
            if p1 ~= p2 then return p1 end
            return description[id1] > description[id2]
        end)
        remasterKeptUnits, remasterKeptCount = units, count
        return units
    end
end
