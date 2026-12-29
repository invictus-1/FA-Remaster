-- FA Remastered, the engine's script fixes (docs/deviations.md, "A UEF factory's arms rest while it upgrades itself").
-- Joined to the end of /lua/terranunits.lua when Sim::fixes is on; never in the playback of the original's
-- replays.
--
-- A UEF factory starts its welding arms' beams and sparks for every job, its own upgrade too: the arms then weld over
-- an empty deck until the upgrade is done.
-- Here the beams and sparks are left out for an upgrade; every other job is as it was.
do
    local function Rest(class)
        local original = class.CreateBuildEffects
        class.CreateBuildEffects = function(self, unitBeingBuilt, order)
            if order == 'Upgrade' then
                return
            end
            return original(self, unitBeingBuilt, order)
        end
    end
    Rest(TLandFactoryUnit)
    Rest(TAirFactoryUnit)
    Rest(TSeaFactoryUnit)
end
