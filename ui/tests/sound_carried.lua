-- A unit's running sound is its unit's, also where the script starts it on an entity of its own that the unit carries
-- (the game's own scripts, Unit.PlayUnitAmbientSound: an entity without an army, attached to the unit; FAF's start it on
-- the unit itself). Until 31 December 2026 such a sound was taken for nobody's, at the map's corner: without FAF no
-- building hummed. Here: it is heard, it goes where its unit goes, another army's is heard only while the unit is seen,
-- and nothing is left when the unit is gone.
-- Run it like game.lua with a cheats session: --session session_ai_cheats.lua --game-lua ui/tests/sound_carried.lua
-- --frames 3600 (and once with --files plain).
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function Hums() return moho64ui_SoundCategory("ActiveLoopsUEF").sounds end

ForkThread(function()
    WaitSeconds(6)
    local c = GetArmyAvatars()[1]:GetPosition()
    local camera = GetCamera("WorldCamera")
    local dx, dz = c[1] > 256 and -1 or 1, c[3] > 256 and -1 or 1
    local near = {c[1] + 15 * dx, c[2], c[3]}
    local far = {c[1] + 100 * dx, c[2], c[3] + 100 * dz}
    ExecLuaInSim("dofile", "ui/tests/sound_carried_sim.lua")
    camera:SnapTo(near, nil, 30)
    WaitSeconds(0.5)
    local before, kept = Hums(), moho64ui_SoundInfo().loops

    ExecLuaInSim("SoundCarriedMake", {"ours", 1, "ueb1101", far[1], far[3]})
    WaitSeconds(2.5)
    check("our generator far from the camera: its running sound is kept", moho64ui_SoundInfo().loops - kept, 1)
    check("and not heard", Hums() - before, 0)
    ExecLuaInSim("SoundCarriedMove", {"ours", near[1], near[3]})
    WaitSeconds(1.5)
    check("moved before the camera, it hums", Hums() - before, 1)
    ConExecute("SetFocusArmy 1")  -- (as a replay's viewer changes the army looked through)
    WaitSeconds(1.5)
    check("looked at through another army that does not see it: not heard", Hums() - before, 0)
    ConExecute("SetFocusArmy 0")
    WaitSeconds(1.5)
    check("through ours again: it hums", Hums() - before, 1)
    ExecLuaInSim("SoundCarriedGone", "ours")
    WaitSeconds(1.5)
    check("gone: no hum", Hums() - before, 0)
    check("and none kept", moho64ui_SoundInfo().loops - kept, 0)

    camera:SnapTo(far, nil, 30)
    WaitSeconds(0.5)
    before = Hums()
    ExecLuaInSim("SoundCarriedMake", {"theirs", 2, "ueb1101", far[1], far[3]})
    WaitSeconds(2.5)
    check("another army's in the dark: not heard", Hums() - before, 0)
    ExecLuaInSim("SoundCarriedMake", {"eyes", 1, "uel0105", far[1] + 5, far[3] + 5})
    WaitSeconds(2.5)
    check("seen: it hums", Hums() - before, 1)
    ExecLuaInSim("SoundCarriedGone", "eyes")
    WaitSeconds(3)
    check("out of sight again: not heard", Hums() - before, 0)
    ExecLuaInSim("SoundCarriedMake", {"eyes", 1, "uel0105", far[1] + 5, far[3] + 5})
    WaitSeconds(2.5)
    check("seen again: it hums again", Hums() - before, 1)
    ExecLuaInSim("SoundCarriedGone", "theirs")
    WaitSeconds(1.5)
    check("gone: silent", Hums() - before, 0)
    WaitSeconds(1.5)  -- (the running sounds kept are not counted here: trees burn there by now)
    check("none was left without its entity", moho64ui_SoundInfo().goneLoopsMost, 0)
    LOG("TEST done: " .. failed .. " failed")
    ConExecute("exit")
end)
