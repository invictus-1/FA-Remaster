-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): engineers sent to a
-- new base of the enemy's in a mission are taken off the old one's count with a mark, and the mark stayed: at the new base their
-- death was not counted, so that nobody was sent after them.
do
    local split = BaseManagerEngineerPlatoonSplit
    function BaseManagerEngineerPlatoonSplit(platoon)
        for _, unit in platoon:GetPlatoonUnits() do
            if not unit:IsDead() then unit.Subtracted = nil end
        end
        return split(platoon)
    end
end
