
-- FA Remastered, the engine's script fixes (docs/deviations.md, "The campaign's scripts"): the stock operation X1CA_006
-- (script line 599, Normal and Hard) asks for Fletcher's upgrade by the stock game's spelling 'DamageStablization';
-- FAF's blueprint spells it 'DamageStabilization', so the order raised an error and mission 2 never began.
do
    local make = TypeClass.CreateEnhancement
    TypeClass.CreateEnhancement = function(self, enh)
        if enh == 'DamageStablization' then enh = 'DamageStabilization' end
        return make(self, enh)
    end
end
