-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): engineers sent to a
-- new base of the enemy's in a mission are taken off the old one's count with a mark, and the mark stayed: at the new base their
-- death was not counted, so that nobody was sent after them.
do
    local split = BaseManagerEngineerPlatoonSplit
    function BaseManagerEngineerPlatoonSplit(platoon)
        local marked = {}
        for _, unit in platoon:GetPlatoonUnits() do
            if unit.Subtracted and not unit:IsDead() then
                table.insert(marked, { unit, unit.BaseName })
                unit.Subtracted, unit.BaseName = nil, nil
            end
        end
        split(platoon)
        for _, one in marked do
            if not one[1].BaseName then     -- (no place for it at the new base: it stays as it was)
                one[1].Subtracted, one[1].BaseName = true, one[2]
            end
        end
    end
end
