-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- Shift and a group's number adds what the number alone selects: mobile factories too (Fatboy, carriers), and a group of
-- factories only. The game leaves every factory out.
do
    local gameAppend = AppendSetToSelection
    function AppendSetToSelection(name)
        local had = GetSelectedUnits()
        gameAppend(name)
        if not had then return end
        local set = selectionSets[tostring(name)] or {}
        local still = categories.FACTORY - categories.MOBILE
        local wanted = EntityCategoryFilterDown(categories.ALLUNITS - still, set)
        if table.getsize(wanted) == 0 then wanted = EntityCategoryFilterDown(still, set) end
        local all, there, more = GetSelectedUnits() or {}, {}, false
        for _, unit in all do there[unit:GetEntityId()] = true end
        for _, unit in wanted do
            if not there[unit:GetEntityId()] then
                table.insert(all, unit)
                more = true
            end
        end
        if more then SelectUnits(all) end
    end
end
