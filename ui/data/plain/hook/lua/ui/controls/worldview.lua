-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- The circle a shot will hit is shown for two and more of the same unit too, as for one: the game never finds them the same.
do
    local gameDecal = AttackDecalFunc
    function AttackDecalFunc()
        local invalid, texture, size = gameDecal()
        local units = not invalid and GetValidAttackingUnits()
        if units and table.getn(units) > 1 then
            local kind = false
            for _, unit in units do
                local blueprint = unit:GetBlueprint()
                if not EntityCategoryContains(categories.SHOWATTACKRETICLE, unit) or kind and kind.BlueprintId ~= blueprint.BlueprintId then
                    return invalid, texture, size
                end
                kind = blueprint
            end
            local wide = kind.Display.TacticalReticleSize or kind.Display.AttackReticleSize
                or kind.Weapon and kind.Weapon[1] and (kind.Weapon[1].DamageRadius or 0) * 2 or 0
            size = Vector(wide, 1, wide)
        end
        return invalid, texture, size
    end
    DecalFunctions.RULEUCC_Attack = AttackDecalFunc
end
