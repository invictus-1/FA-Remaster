-- Run in the simulation by ui/tests/helper_units.lua (ExecLuaInSim('dofile', 'ui/tests/helper_units_sim.lua')).
function HelperUnits(args)
    local x0, z0 = ArmyBrains[1]:GetArmyStartPos()
    local x, z = x0 + 30, z0 + 30
    local list = args.which == 'all' and { 'uel0401', 'ues0401', 'uas0401', 'uaa0310', 'uas0303', 'urs0303', 'xss0303' } or args.which ~= 'none' and { args.which } or {}
    local n = 0
    for i, id in list do
        local px, pz = x, z
        if args.which == 'all' then px, pz = x + (math.mod(i - 1, 4) - 1.5) * 28, z + (math.floor((i - 1) / 4) - 0.5) * 34 end
        local ok, unit = pcall(CreateUnitHPR, id, 1, px, GetTerrainHeight(px, pz), pz, 0, 0, 0)
        if ok and unit then n = n + 1 else LOG('TEST note: ' .. id .. ': ' .. tostring(unit)) end
    end
    print('HELPER ' .. x .. ' ' .. z .. ' ' .. n)
end
