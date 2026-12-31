-- Run in the simulation by ui/tests/helper_units.lua (ExecLuaInSim('dofile', 'ui/tests/helper_units_sim.lua')).
function HelperUnits(args)
    local x0, z0 = ArmyBrains[1]:GetArmyStartPos()
    local x, z = x0 + 30, z0 + 30
    local list = args.which == 'all' and { 'uel0401', 'ues0401', 'uas0401', 'uaa0310', 'uas0303', 'urs0303', 'xss0303' } or args.which == 'carried' and { 'uel0201' } or args.which == 'dying' and { 'uel0401' } or args.which ~= 'none' and { args.which } or {}
    local n, army = 0, args.side == 'own' and 1 or 2
    local function make(id, who, px, pz) return CreateUnitHPR(id, who, px, GetTerrainHeight(px, pz), pz, 0, 0, 0) end
    if args.side == 'contact' then make('ueb3201', 1, x0 - 25, z0 - 25) end  -- (its radar; the commander does not see that far)
    if args.side == 'enemy' and not list[1] then make('uel0101', 1, x + 14, z) end
    for i, id in list do
        local px, pz = x, z
        if args.which == 'all' then px, pz = x + (math.mod(i - 1, 4) - 1.5) * 28, z + (math.floor((i - 1) / 4) - 0.5) * 34 end
        if args.side == 'enemy' then make('uel0101', 1, px + 14, pz) end  -- (a scout beside each: the sight)
        local ok, unit = pcall(make, id, army, px, pz)
        if ok and unit then
            n = n + 1
            if args.which == 'dying' then ForkThread(function() while GetGameTimeSeconds() < 11 do WaitTicks(1) end unit:Kill() end) end
            if args.which == 'carried' then make('zxa0003', army, px, pz):AttachTo(unit, -1) end
        else LOG('TEST note: ' .. id .. ': ' .. tostring(unit)) end
    end
    LOG('TEST note: the start ' .. x0 .. ' ' .. z0 .. ', the place ' .. x .. ' ' .. z)
    print('HELPER ' .. x .. ' ' .. GetTerrainHeight(x, z) .. ' ' .. z .. ' ' .. n)
end
