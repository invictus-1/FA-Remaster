-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): two
-- things about a shield in a transport. One shot down came back while its carrier was still aboard (one without power does
-- not), and dropped before its time was up it stood again at once. One the player had switched off was on after the drop
-- (the second half of this is in /lua/sim/Unit.lua).
do
    local function Give(class, old, new, seen)      -- (every class made above holds copies of these states)
        if seen[class] then return end
        seen[class] = true
        if rawget(class, 'Main') == old then class.Main = new end
        local spec = rawget(class, '__spec')        -- (what classes made from it later will copy)
        if spec and rawget(spec, 'Main') == old then spec.Main = new end
        for _, v in class do
            if type(v) == 'table' and getmetatable(v) == State then Give(v, old, new, seen) end
        end
    end
    local recharge, drain, on, off = Shield.DamageRechargeState.Main, Shield.EnergyDrainRechargeState.Main, Shield.OnState.Main, Shield.OffState.Main
    local function WentDown(self)       -- (it was on: a unit that has the button had it pressed)
        self.NoButton = not self.Owner:GetScriptBit('RULEUTC_ShieldToggle') or nil
    end
    local function Drain(self)
        WentDown(self)
        drain(self)
    end
    local function Recharge(self)
        self.ShotDown = true
        WentDown(self)
        recharge(self)
    end
    local function On(self)
        local back = self.ShotDown
        self.ShotDown = nil
        if back and self.Owner.ShieldAboard then      -- (what is dropped again is switched on then: /lua/sim/Unit.lua)
            ChangeState(self, self.OffState)
            return
        end
        on(self)
    end
    local function Off(self)
        self.ShotDown = nil
        off(self)
    end
    local a, b, c, d = {}, {}, {}, {}
    for _, v in getfenv(1) do
        if type(v) == 'table' and getmetatable(v) == Class then
            Give(v, recharge, Recharge, a)
            Give(v, on, On, b)
            Give(v, off, Off, c)
            Give(v, drain, Drain, d)
        end
    end
end
