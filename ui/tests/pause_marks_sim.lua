-- Run in the simulation by ui/tests/pause_marks.lua (ExecLuaInSim('dofile', 'ui/tests/pause_marks_sim.lua'), which the
-- simulation carries out only with cheats on): PauseMarksSetup({x, z}) makes the two armies allies and gives each a row
-- of six paused power generators beside the place given (the player's commander): army 1's (the player's own) on the
-- -x side, army 2's (the ally's) on the +x side. Paused in the simulation (Unit:SetPaused), so that both armies'
-- units carry the game's pause mark whoever paused them.
function PauseMarksSetup(at)
    local x, z = at[1], at[2]
    SetAlliance(1, 2, 'Ally')
    SetAlliance(2, 1, 'Ally')
    for army, side in {[1] = -1, [2] = 1} do
        for i = 0, 5 do
            local px, pz = x + side * (14 + 5 * math.mod(i, 3)), z - 4 + 8 * math.floor(i / 3)
            local unit = CreateUnitHPR(army == 1 and 'ueb1101' or 'urb1101', army, px, GetTerrainHeight(px, pz), pz, 0, 0, 0)
            if unit then unit:SetPaused(true) end
        end
    end
    print("pause_marks_sim: twelve paused generators at tick " .. GetGameTick())
end
