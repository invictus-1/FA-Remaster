-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): a shield
-- the player had switched off was on after a ride in a transport, and one that was shot down stood again at once.
do
    local attach, detach = Unit.OnTransportAttach, Unit.OnTransportDetach
    local function LeftOff(unit)        -- by its button; a unit without one reads the same, and its shield is not the player's to switch
        return not (unit:GetScriptBit('RULEUTC_ShieldToggle') or unit:ShieldIsOn() or unit.MyShield.NoButton) or nil
    end
    local function Attach(self, attachBone, unit)
        unit.ShieldLeftOff = unit.MyShield and LeftOff(unit) or nil
        unit.ShieldAboard = true
        attach(self, attachBone, unit)
    end
    local function Detach(self, attachBone, unit)
        local stay = unit.ShieldLeftOff or (unit.MyShield and unit.MyShield.ShotDown)
        unit.ShieldLeftOff, unit.ShieldAboard = nil, nil
        if stay then unit.EnableShield = function() end end
        detach(self, attachBone, unit)
        if stay then unit.EnableShield = nil end
    end
    -- (the class's own table for itself, its __spec for the classes made from it)
    Unit.OnTransportAttach, Unit.__spec.OnTransportAttach = Attach, Attach
    Unit.OnTransportDetach, Unit.__spec.OnTransportDetach = Detach, Detach
end
