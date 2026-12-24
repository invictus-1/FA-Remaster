-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): the ground defences of a new
-- base stood in its list under names that no building has, so that it was built without them.
do
    local meant = {T1LandDefense = 'T1GroundDefense', T2LandDefense = 'T2GroundDefense', T2StrategicMissileDefense = 'T2MissileDefense'}
    for _, builder in Builders do
        local list = builder.BuilderData and builder.BuilderData.Construction and builder.BuilderData.Construction.BuildStructures
        if type(list) == 'table' then
            for i, name in list do list[i] = meant[name] or name end
        end
    end
end
