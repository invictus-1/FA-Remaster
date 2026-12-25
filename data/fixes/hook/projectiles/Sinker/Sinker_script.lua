-- FA Remastered (ours): what sinks beyond the map's edge comes to its end.
-- A dead aircraft (or another unit without a sinking of its own) hangs on this helper while it sinks, and goes when the
-- helper meets the ground or, off the map, when its time runs out ('Underwater'). FAF's program lets everything below
-- height 0 impact at once instead, every beat and without moving on, as 'Air' the first time and 'Unknown' after it: the
-- helper passes both over, its time never runs out, and the dead unit stays for the rest of the match. Below height 0
-- any impact is the end here.
do
    local Before = TypeClass
    Sinker = ClassProjectile(Before) {
        OnImpact = function(self, targetType, targetEntity)
            if targetType ~= 'Terrain' and targetType ~= 'Underwater' and self:GetPosition()[2] < 0 then
                targetType = 'Underwater'
            end
            Before.OnImpact(self, targetType, targetEntity)
        end,
    }
    TypeClass = Sinker
end
