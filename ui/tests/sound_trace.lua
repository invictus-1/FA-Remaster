-- The sound system's answers and samples, the same from change to change (ours; ui/user/sound_trace.h): lists of calls made
-- by chance (the world's sounds, running sounds, stops of sounds that play and of sounds long over, full categories,
-- volumes, pauses, ducks) are played through a sound system of their own without a device, and the hash of every
-- sample mixed and every answer given is compared with the one the code gave before the voices were looked up by
-- their number (2026-12-12). The hash goes by the game's own sound files and by the compiler's arithmetic: after a
-- new game version or a new compiler run the program from before the change with this test and take its numbers.
--   moho64ui --own ui/data --init <init.lua> --prefs <a copy> --stage frontend --no-world --lua ui/tests/sound_trace.lua --frames 3000
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local want = {
    "fd6b235245120c13", "dd5de0b887006108", "3ba66cd34ab4bb6e", "a8e8a9148bd23e65",
    "08351032ba4db602", "94f95116b1d4a9bf", "9da49e41261e7b3e", "f91e3776f891b2e1",
}
local wantVoices = {[101] = "9de5f4f218b9192b", [102] = "1e30d5e1bfa0fc51", [103] = "3efba5ba7bffda7b", [104] = "6b6aa3e8f102182d"}
ForkThread(function()
    WaitSeconds(1)
    for seed, hash in want do
        local got, text = moho64ui_SoundTrace(seed, 3000)
        check("list " .. seed .. ": every sample and every answer as before", got, hash)
        LOG("TEST note " .. tostring(text))
    end
    -- with the voices' cues, and their language changed now and then (a running sound's remembered cue is let go of)
    for seed, hash in wantVoices do
        local got, text = moho64ui_SoundTrace(seed, 3000)
        check("list " .. seed .. ", voices and languages: as before", got, hash)
        LOG("TEST note " .. tostring(text))
    end
    check("a list that is not there", moho64ui_SoundTrace("no such file.trace"), nil)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
