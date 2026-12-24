
-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): without
-- fuel an aircraft flies at a quarter of its speed, but this one's bomb sets the speed anew with every target it finds or loses, and
-- so it flew on at two thirds or at full speed. What the bomb asks for now counts from the quarter.
do
    local set, empty, filled = TypeClass.SetSpeedMult, TypeClass.OnRunOutOfFuel, TypeClass.OnGotFuel
    TypeClass.SetSpeedMult = function(self, mult)
        return set(self, self.NoFuelSpeed and mult * self.NoFuelSpeed or mult)
    end
    TypeClass.OnRunOutOfFuel = function(self)
        self.NoFuelSpeed = nil
        empty(self)
        self.NoFuelSpeed = 0.25
    end
    TypeClass.OnGotFuel = function(self)
        self.NoFuelSpeed = nil
        filled(self)
    end
end
