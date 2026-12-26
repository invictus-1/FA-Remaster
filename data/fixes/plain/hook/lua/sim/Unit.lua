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

-- A hit on a unit that is dead already and has no health left (docs/deviations.md, "Hits on the dead"). When many
-- aircraft come down close together, each crash strikes every other dead one lying there, and each of those hits ran the
-- whole script of a hit: 300 fighters on one spot cost a quarter of a second in one beat. Nothing comes of such a hit: the
-- health stays 0 and the engine kills nothing twice. Left out here. 'Reclaimed' still goes through (it takes the unit away),
-- and so does a hit on a unit for whose hits somebody waits (a mission's call at a share of its health).
do
    local Hit = Unit.OnDamage
    local function OnDamage(self, instigator, amount, vector, damageType)
        if self.Dead and damageType ~= 'Reclaimed' and self:GetHealth() <= 0 then
            local waiting = self.EventCallbacks and self.EventCallbacks.OnDamaged
            if not waiting or not next(waiting) then
                return
            end
        end
        return Hit(self, instigator, amount, vector, damageType)
    end
    -- (the class's own table for itself, its __spec for the classes made from it)
    Unit.OnDamage = OnDamage
    if Unit.__spec then
        Unit.__spec.OnDamage = OnDamage
    end
end
