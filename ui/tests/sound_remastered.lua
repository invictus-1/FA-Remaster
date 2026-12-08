-- The remastered sounds (sound/remastered.h; the Sound tab's Sounds, docs/ui-options-layout.md): off at first; switched on, the
-- book's sounds are made from the game's own waves, and the next cue plays the made one; a sound without a recipe stays the
-- original's; switched off, all are the original's again. Run twice with one made folder: the second time nothing is made
-- (/soundcase again). With a book of its own (/soundcase book): a wave the recipe was not made for is left alone.
--   moho64ui --init <init.lua> --stage frontend --lua ui/tests/sound_remastered.lua --frames 300 --folder LOCAL_APPDATA=<a test folder>
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local case = (GetCommandLineArg('/soundcase', 1) or {'first'})[1]
local function Heard(bank, cue)  -- the first 300 ms: the loudest sample
    StopAllSounds()
    moho64ui_SoundMix(100)
    PlaySound(Sound({Bank = bank, Cue = cue}))
    local loud = moho64ui_SoundMix(300)
    StopAllSounds()
    moho64ui_SoundMix(100)
    return loud
end
ForkThread(function()
    WaitSeconds(0.1)
    local row
    for _, item in import('/lua/options/options.lua').options.sound.items do
        if item.key == 'remaster_sounds' then row = item end
    end
    check("the Sound tab has the row, the original's at first", row and row.default, 'original')
    local off = moho64ui_SoundRemastered()
    check("off at first, and nothing made", tostring(off.on) .. " " .. off.ready, "false 0")
    local tank, click = Heard("UELWeapon", "UEL0201_Cannon_Sgl"), Heard("Interface", "UI_Menu_MouseDown")
    check("the original's shot sounds", tank > 0.001, true)

    row.set('remaster_sounds', 'remastered', false)
    WaitSeconds(0.1)
    local on = moho64ui_SoundRemastered()
    LOG(string.format("TEST note: %d ready, %d made now, %d left alone", on.ready, on.made, on.strange))
    check("switched on", on.on, true)
    if case == 'book' then
        check("a wave the recipe was not made for is left alone, the other made", on.strange .. " " .. on.ready, "1 1")
    else
        check("every recipe of the book finds its wave", on.strange, 0)
        check("and is ready", on.ready > 0, true)
        check(case == 'again' and "nothing made a second time" or "made now", on.made, case == 'again' and 0 or on.ready)
        local after = Heard("UELWeapon", "UEL0201_Cannon_Sgl")
        LOG(string.format("TEST note: the shot's loudest sample %.4f, remastered %.4f", tank, after))
        check("the remastered shot sounds", after > 0.001, true)
        check("and is another one", math.abs(after - tank) > 0.0001, true)
    end
    check("a sound without a recipe is the original's", Heard("Interface", "UI_Menu_MouseDown"), click)

    row.set('remaster_sounds', 'original', false)
    WaitSeconds(0.1)
    check("switched off again", moho64ui_SoundRemastered().on, false)
    LOG("TEST done: " .. failed .. " failed")
end)
