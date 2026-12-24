-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): a shield that
-- was broken and charging up when its unit was given away counted as switched off, and stayed off. It charges up anew.
do
    local change, give = ChangeUnitArmy, TransferUnitsOwnership
    local charging = false
    function ChangeUnitArmy(unit, army)
        local broken = charging and unit.MyShield and not unit:ShieldIsOn() and unit:GetScriptBit('RULEUTC_ShieldToggle')
        local new = change(unit, army)
        if broken and new then table.insert(charging, new) end
        return new
    end
    function TransferUnitsOwnership(units, ToArmyIndex)
        charging = {}
        local new = give(units, ToArmyIndex)
        local again = charging
        charging = false
        for _, u in again do
            if u.MyShield and not u:IsDead() then
                u:EnableShield()
                u:SetMaintenanceConsumptionActive()      -- (without its power it does not charge)
                u.MyShield.OffHealth = -1
                ChangeState(u.MyShield, u.MyShield.DamageRechargeState)
            end
        end
        return new
    end
end
