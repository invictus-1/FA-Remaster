
-- BlackOps Unleashed fix (FA Remastered): the drone of the Seraphim drone station (BSB5205) keeps its engine effects in a plain list,
-- where today's FAF expects a bag that can empty itself. The drone's death broke off there: shot down, it lay on the map for good.
do
    local Before = TypeClass
    BSA0001 = Class(Before) {
        DestroyAllTrashBags = function(self)
            local list = self.BeamExhaustEffectsBag
            if not (list and list.Destroy) then
                for _, effect in list or {} do effect:Destroy() end
                self.BeamExhaustEffectsBag = TrashBag()
            end
            Before.DestroyAllTrashBags(self)
        end,
    }
    TypeClass = BSA0001
end
