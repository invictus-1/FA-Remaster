-- FA Remastered, the engine's script fixes (docs/deviations.md, "The old build drones' beams"). Joined to the end of
-- /units/URA0001/URA0001_script.lua when Sim::fixes is on; never in the playback of the original's replays.
--
-- FAF keeps its old Cybran build drone (URA0001) for mods whose builders still call EffectUtilities.SpawnBuildBots (the
-- commander of BlackOps, for one). Its CreateBuildEffects asks CreateCybranBuildBeams for a beam to what it builds, and
-- that function takes the beam's bones from builder.BuildEffectBones, which nothing sets for this drone: it built
-- without a beam. The bone is the one its two short beams start from.
do
    local Create = TypeClass.OnCreate
    TypeClass.OnCreate = function(self)
        Create(self)
        self.BuildEffectBones = self.BuildEffectBones or { 'Muzzle_03' }
    end
end
