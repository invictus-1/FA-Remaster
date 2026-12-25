
-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): a mission's enemy puts
-- some engineers on its factories for good. One chosen while no factory of the base stood was sent to help nothing: its plan broke off,
-- it stood idle for the rest of the mission, and its place counted as taken. Now none is chosen until a factory stands.
do
    local need = BaseManager.NeedPermanentFactoryAssist
    BaseManager.NeedPermanentFactoryAssist = function(self)
        if not need(self) then return false end
        for _, factory in self:GetAllBaseFactories() or {} do
            if not factory:IsDead() then return true end
        end
        return false
    end
end
