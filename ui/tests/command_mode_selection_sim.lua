-- Run in the simulation by ui/tests/command_mode_selection.lua (ExecLuaInSim('dofile',
-- 'ui/tests/command_mode_selection_sim.lua'), which the simulation carries out only with cheats on).
-- CmsRadars({x, z, army}): two T1 radars of the army given (the player's) beside the place given, and resources enough for their upgrades; their ids
-- are printed as "CMS radars <id> <id>". CmsUpgrade(n): radar n upgrades to a T2 radar within a beat or two.
local radars = {}

function CmsRadars(at)
    local x, z, army = at[1], at[2], at[3] or 1
    radars = {}
    for i, dx in {-12, 12} do
        radars[i] = CreateUnitHPR('ueb3101', army, x + dx, GetTerrainHeight(x + dx, z - 24), z - 24, 0, 0, 0)
    end
    local brain = ArmyBrains[army]
    brain:GiveStorage('MASS', 100000)
    brain:GiveStorage('ENERGY', 1000000)
    brain:GiveResource('MASS', 100000)
    brain:GiveResource('ENERGY', 1000000)
    print("CMS radars " .. radars[1]:GetEntityId() .. " " .. radars[2]:GetEntityId())
end

function CmsUpgrade(n)
    local radar = radars[n]
    if not radar or radar:BeenDestroyed() then return end
    radar:SetBuildRate(5000)
    IssueUpgrade({radar}, 'ueb3201')
end
