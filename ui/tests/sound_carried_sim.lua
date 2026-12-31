-- Run in the simulation by ui/tests/sound_carried.lua (ExecLuaInSim('dofile', 'ui/tests/sound_carried_sim.lua'), which
-- the simulation carries out only with cheats on). SoundCarriedMake({name, army, blueprint, x, z}), SoundCarriedMove({name,
-- x, z}), SoundCarriedGone(name).
local made = {}

function SoundCarriedMake(a)
    local name, army, bp, x, z = unpack(a)
    made[name] = CreateUnitHPR(bp, army, x, GetTerrainHeight(x, z), z, 0, 0, 0)
end

function SoundCarriedMove(a)
    local name, x, z = unpack(a)
    Warp(made[name], Vector(x, GetTerrainHeight(x, z), z))
end

function SoundCarriedGone(name)
    made[name]:Destroy()
    made[name] = nil
end
