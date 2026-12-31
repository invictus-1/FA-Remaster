-- The sound system's answers and samples, the same from change to change (ours; ui/user/sound_trace.h): lists of calls made
-- by chance (the world's sounds, running sounds, stops of sounds that play and of sounds long over, full categories,
-- volumes, pauses, ducks) are played through a sound system of their own without a device, and the hash of every
-- sample mixed and every answer given is compared with the one the code gave before the voices were looked up by
-- their number (2026-12-12). The hash goes by the game's own sound files and by the compiler's arithmetic: after a
-- new game version or a new compiler run the program from before the change with this test and take its numbers.
-- The same numbers on Windows and Linux since 2026-12-20 (ui/sound/xact.h Power); six of the twelve were taken anew for it
-- (5,711 of 106.7 million samples of the lists, each by one step of 32,767).
-- Two sets of numbers since 2026-12-31: each cue's own limit of copies and one cue once a beat (sound/sound_system.cpp, at
-- PlayCue) changed every list. With MOHO64UI_SOUND_RULES=nolimits and the words -- /soundcase nolimits the numbers from
-- before are asked for: all but those two rules is as it was.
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
local old = (GetCommandLineArg('/soundcase', 1) or {''})[1] == 'nolimits'
local want = {
    "820398491dbc41c8", "f44b2bf426be48d3", "7357c125d82b8549", "0bcfb4b726564dbd",
    "5f1455d90c32a348", "930bc7153d16c2af", "d996064379bd2822", "e71152dd0ffb0678",
}
local wantVoices = {[101] = "2021ed943b605cfd", [102] = "0150783d49bfbba5", [103] = "af26b5b2186dfad0", [104] = "913d0c61bcbbed95"}
if old then want = {
    "fe3de3b2799bf20e", "335392c27c4c81c8", "0a9e9a2a6d3c37fe", "15bea352759c3a8c",
    "08351032ba4db602", "3c18ed15ec3ecd51", "9da49e41261e7b3e", "bf3e1bdfc1b224a6",
}
wantVoices = {[101] = "9de5f4f218b9192b", [102] = "1e30d5e1bfa0fc51", [103] = "3efba5ba7bffda7b", [104] = "6b6aa3e8f102182d"}
end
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
