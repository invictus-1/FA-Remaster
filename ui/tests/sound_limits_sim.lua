-- Run in the simulation by ui/tests/sound_limits.lua (ExecLuaInSim('dofile', 'ui/tests/sound_limits_sim.lua'), which the
-- simulation carries out only with cheats on).
-- SoundLimitsMake({x, z, n, blueprint}): n structures of army 1 round the place, in rows of ten, 3 apart; each has its running
-- sound (the ActiveLoop its script starts once it is built).
-- SoundLimitsGone(n): the first n of those still there go.
-- SoundLimitsPlay({bank, cue, n, beats}): the first n of them play the cue in one beat, and again in each beat after it.
local made = {}

function SoundLimitsMake(a)
    local x, z, n, bp = unpack(a)
    for i = 0, n - 1 do
        local px, pz = x + (math.mod(i, 10) - 4.5) * 3, z + (math.floor(i / 10) - math.floor((n - 1) / 10) / 2) * 3
        table.insert(made, CreateUnitHPR(bp, 1, px, GetTerrainHeight(px, pz), pz, 0, 0, 0))
    end
    print("SOUNDLIMITS made " .. table.getn(made))
end

function SoundLimitsGone(n)
    for i = 1, math.min(n, table.getn(made)) do
        table.remove(made, 1):Destroy()
    end
end

function SoundLimitsPlay(a)
    local bank, cue, n, beats = unpack(a)
    ForkThread(function()
        for beat = 1, beats do
            for i = 1, n do made[i]:PlaySound(Sound({Bank = bank, Cue = cue})) end
            WaitTicks(1)
        end
    end)
end
