-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): a shield that
-- was broken and charging up when its unit was given away counted as switched off, and stayed off. It charges up anew. And an aircraft
-- without fuel flew at full speed for its new owner.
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
        local outer = charging
        charging = {}
        local new = give(units, ToArmyIndex)
        local again = charging
        charging = outer
        for _, u in new or {} do
            local bp = u:GetBlueprint()
            if (bp.Physics.FuelUseTime or 0) > 0 and u:GetFuelRatio() == 0 and not u:IsDead() then u:OnRunOutOfFuel() end
        end
        for _, u in again do
            if u.MyShield and not u:IsDead() then
                u:EnableShield()
                u:SetMaintenanceConsumptionActive()      -- (without its power it does not charge)
                u.MyShield.OffHealth = -1
                local shield = u.MyShield        -- (shot down, or only without power: that one keeps its health)
                ChangeState(shield, shield:GetHealth() > 0 and shield.EnergyDrainRechargeState or shield.DamageRechargeState)
            end
        end
        return new
    end
end

-- A defeated army's unit cap goes to the others in equal parts, as the script means it: its sum counted only the living, so that
-- nobody ever got more. The option that leaves it out (the campaign's) holds; civilians neither give nor get any.
function UpdateUnitCap()
    if ScenarioInfo.Options.DoNotShareUnitCap then return end
    local cap, armies, living = tonumber(ScenarioInfo.Options.UnitCap), 0, {}
    for _, brain in ArmyBrains do
        local army = brain:GetArmyIndex()
        if not ArmyIsCivilian(army) then
            armies = armies + 1
            if not brain:IsDefeated() then table.insert(living, army) end
        end
    end
    local left = table.getn(living)
    if not cap or left == 0 then return end
    for _, army in living do SetArmyUnitCap(army, math.floor(armies * cap / left)) end
end
