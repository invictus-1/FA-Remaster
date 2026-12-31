-- Each cue's own limit of copies, and one cue once a beat (sound/sound_system.cpp, at PlayCue): the game's sound files say of
-- every cue how many copies of it sound at a time and what a full one does with one more. Until 2026-12-31 neither was
-- obeyed: fifty power generators hummed fifty times over, twenty tanks that fired in one beat were twenty shots on top of
-- each other. Numbers of the game's files used here: a T1 generator's hum (UEB1101_Active) 2, a tank's shot
-- (UEL0201_Cannon_Sgl) 4, the menus' press (UI_Menu_MouseDown) 2, each not played when full; a tank's select sound
-- (UEF_Select_Tank) 1, the one before goes; the voices have no limit.
-- Without a sound device: moho64ui_SoundMix moves the sounds on. The notes give how loud the hums are together.
-- Run it like sound_loops.lua with a cheats session: --session session_ai_cheats.lua --game-lua ui/tests/sound_limits.lua
-- --frames 3600.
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
local function Press() return PlaySound(Sound({Bank = "Interface", Cue = "UI_Menu_MouseDown"})) end
local function Select() return PlaySound(Sound({Bank = "Interface", Cue = "UEF_Select_Tank"})) end

ForkThread(function()
    WaitSeconds(6)
    for _, name in {"Music", "Interface", "Weapons", "Destroy", "Ambient", "UnitsUEF", "UnitsAEON", "UnitsCYBRAN", "UnitsSeraphim"} do
        PauseSound(name, true)  -- (the hums alone are to be measured)
    end
    local c = GetArmyAvatars()[1]:GetPosition()
    local camera = GetCamera("WorldCamera")
    local at = {c[1], c[2], c[3] + 25}
    camera:SnapTo(at, nil, 30)
    WaitSeconds(0.5)
    ExecLuaInSim("dofile", "ui/tests/sound_limits_sim.lua")

    -- a plain single sound
    local before = Hums()
    ExecLuaInSim("SoundLimitsMake", {at[1], at[3], 1, "ueb1101"})
    WaitSeconds(2.5)
    check("one generator near the camera hums", Hums() - before, 1)
    moho64ui_SoundMix(3000)
    local one = moho64ui_SoundMeasure(4000)
    LOG(string.format("TEST note: one generator, zoom 30: %.1f dB", 10 * math.log10((one.left * one.left + one.right * one.right) / 2 + 1e-14)))

    -- fifty of them
    local kept = moho64ui_SoundInfo().loops
    ExecLuaInSim("SoundLimitsMake", {at[1], at[3], 49, "ueb1101"})
    WaitSeconds(2.5)
    check("49 more: each has its running sound", moho64ui_SoundInfo().loops - kept >= 49, true)  -- (a burning tree has one too)
    check("fifty generators: two hums, the cue's limit", Hums() - before, 2)
    for _, zoom in {15, 30, 45, 100, 150} do
        camera:SnapTo(at, nil, zoom)
        WaitSeconds(0.5)
        moho64ui_SoundMix(3000)  -- (their attack, and what goes)
        local m = moho64ui_SoundMeasure(4000)
        LOG(string.format("TEST note: fifty generators, zoom %d: %d hums, together %.1f dB (left %.6f right %.6f)", zoom, Hums(),
            10 * math.log10((m.left * m.left + m.right * m.right) / 2 + 1e-14), m.left, m.right))
    end
    camera:SnapTo(at, nil, 30)
    WaitSeconds(0.5)

    -- the ones that hum go: others take over; all gone: none
    ExecLuaInSim("SoundLimitsGone", 10)
    WaitSeconds(1.5)
    check("ten gone, the two that hummed among them: two others hum", Hums() - before, 2)
    ExecLuaInSim("SoundLimitsGone", 39)
    WaitSeconds(1.5)
    check("one left: one hum", Hums() - before, 1)
    ExecLuaInSim("SoundLimitsGone", 1)
    WaitSeconds(1.5)
    check("all gone: none", Hums() - before, 0)

    -- one cue in one beat, at twenty places: once; and no more than four copies of it at a time
    ExecLuaInSim("SoundLimitsMake", {at[1], at[3], 20, "ueb5101"})
    WaitSeconds(1.5)
    PauseSound("Weapons", false)
    moho64ui_SoundMix(5000)
    local shots = moho64ui_SoundCategory("Weapons").sounds
    ExecLuaInSim("SoundLimitsPlay", {"UELWeapon", "UEL0201_Cannon_Sgl", 1, 1})
    WaitSeconds(0.5)
    check("a single shot plays", moho64ui_SoundCategory("Weapons").sounds - shots, 1)
    moho64ui_SoundMix(5000)
    shots = moho64ui_SoundCategory("Weapons").sounds
    ExecLuaInSim("SoundLimitsPlay", {"UELWeapon", "UEL0201_Cannon_Sgl", 20, 1})
    WaitSeconds(0.5)
    check("twenty shots in one beat: one", moho64ui_SoundCategory("Weapons").sounds - shots, 1)
    moho64ui_SoundMix(5000)
    shots = moho64ui_SoundCategory("Weapons").sounds
    ExecLuaInSim("SoundLimitsPlay", {"UELWeapon", "UEL0201_Cannon_Sgl", 20, 3})
    WaitSeconds(0.8)
    check("in three beats: three", moho64ui_SoundCategory("Weapons").sounds - shots, 3)
    ExecLuaInSim("SoundLimitsPlay", {"UELWeapon", "UEL0201_Cannon_Sgl", 20, 5})
    WaitSeconds(1)
    check("and in five more: four at a time, the cue's limit", moho64ui_SoundCategory("Weapons").sounds - shots, 4)
    moho64ui_SoundMix(5000)
    ExecLuaInSim("SoundLimitsPlay", {"UELWeapon", "UEL0201_Cannon_Sgl", 20, 1})
    WaitSeconds(0.5)
    check("those over: the next is heard again", moho64ui_SoundCategory("Weapons").sounds - shots, 1)

    -- the interface's cues, which no beat plays
    PauseSound("Interface", false)
    moho64ui_SoundMix(5000)
    check("two presses at once play", Press() ~= nil and Press() ~= nil, true)
    check("a third does not, without a word", Press(), nil)
    moho64ui_SoundMix(5000)
    check("and once they are over the next does", Press() ~= nil, true)
    local first = Select()
    moho64ui_SoundMix(50)
    local second = Select()
    check("a second select sound plays", second ~= nil, true)
    moho64ui_SoundMix(100)
    check("the first goes out over a quarter of a second: still there after a tenth", moho64ui_SoundPlace(first) ~= nil, true)
    moho64ui_SoundMix(200)
    check("and gone after three tenths", moho64ui_SoundPlace(first), nil)
    check("the second plays on", moho64ui_SoundPlace(second) ~= nil, true)
    local voices = 0
    for i = 1, 5 do
        if PlayVoice(Sound({Bank = "XGG", Cue = "XGG_Computer_CV01_04765"})) then voices = voices + 1 end
    end
    check("a cue without a limit: all five", voices, 5)
    StopAllSounds()
    LOG("TEST done: " .. failed .. " failed")
end)
