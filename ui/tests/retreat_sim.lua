-- Run in the simulation by ui/tests/retreat.lua (ExecLuaInSim('dofile', 'ui/tests/retreat_sim.lua'), which the
-- simulation carries out only with cheats on): units at a place, and a unit taken to a share of its health. The orders
-- themselves come through the interface alone.
--   RetreatMake({army, bp, x, z, key})   a finished unit; answers "RETREAT <key> <id>"
--   RetreatHealth({id, share})           its health to this share of its whole health
function RetreatMake(a)
    local unit = CreateUnitHPR(a[2], a[1], a[3], GetTerrainHeight(a[3], a[4]), a[4], 0, 0, 0)
    print("RETREAT " .. a[5] .. " " .. tostring(unit and unit:GetEntityId()))
end
function RetreatHealth(a)
    local unit = GetUnitById(a[1])
    if unit and not unit:IsDead() then unit:SetHealth(nil, unit:GetMaxHealth() * a[2]) end
end
--   RetreatLoad({transport, unit}), RetreatUnload(the same)   the unit hung on the transport, and set down
function RetreatLoad(a) GetUnitById(a[2]):AttachBoneTo(-2, GetUnitById(a[1]), 0) end
function RetreatUnload(a) GetUnitById(a[2]):DetachFrom(true) end
--   RetreatPut({id, x, z})
function RetreatPut(a) Warp(GetUnitById(a[1]), { a[2], GetTerrainHeight(a[2], a[3]), a[3] }) end
--   RetreatKill({id})
function RetreatKill(a) GetUnitById(a[1]):Kill() end
print("RETREAT ready yes")
