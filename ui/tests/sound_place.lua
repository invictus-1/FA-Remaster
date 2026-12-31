-- The echo of the place (sound/place.h; the Sound tab's Echo of the Place, docs/ui-options-layout.md): on by default; off (then every
-- sample is as before: sound_trace.lua); the places' measure over made-up maps; a shot's echo comes back when and from where it should; long in a
-- valley, short on open land; dull under water, from a sound under water too; the interface's sounds as before; nothing clicks when
-- the place changes or it is switched; an echo under way when it is switched off, or all is stopped, is not heard later.
--   moho64ui --init <init.lua> --stage frontend --no-world --lua ui/tests/sound_place.lua --frames 600
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function near(what, got, want, by)
    check(string.format("%s (%.3f, about %.3f)", what, got, want), math.abs(got - want) <= by, true)
end
local function dB(m) return 10 * math.log10(m.left * m.left + m.right * m.right + 1e-14) end

-- A shot at a place, heard from a camera over the middle: what each 50 ms of `n` hold. The sound is a short bright click of the interface,
-- played in the world: the same samples each time and over after 0.2 s (a tank's shot is another each time, and rolls on by itself).
local shot = {'Interface', 'UI_Mini_MouseDown'}
local soft = {'Interface', 'UI_Menu_Cancel_02'}  -- (and a soft one, the bends of its samples 0.0002: a click of the mixer's stands out)
local height
local function Listen(y)
    height = y or 60
    moho64ui_SoundListener(256, height, 280, 256, 10, 256, 100)
end
local function Shot(x, y, z, n)
    Listen(height)  -- (the next beat: one cue plays once a beat, sound/sound_system.cpp at PlayCue)
    moho64ui_SoundAt(shot[1], shot[2], x, y, z)
    local out = {}
    for i = 1, n do out[i] = moho64ui_SoundMeasure(50) end
    return out
end
local function Loud(list, from, to)  -- the mean loudness of a stretch (ms), decibels
    local sum, n = 0, 0
    for i = math.floor(from / 50) + 1, math.floor(to / 50) do
        if list[i] then sum, n = sum + list[i].left * list[i].left + list[i].right * list[i].right, n + 1 end
    end
    return 10 * math.log10(sum / n + 1e-14)
end
local function Quiet() StopAllSounds() moho64ui_SoundMix(8000) end

ForkThread(function()
    WaitSeconds(0.1)
    local row
    for _, item in import('/lua/options/options.lua').options.sound.items do
        if item.key == 'remaster_place_echo' then row = item end
    end
    check("the Sound tab has the row, on by default", row and row.default, 'on')
    if not row then LOG("TEST done: 1 failed") return end
    check("and the program has it on", moho64ui_Looks and moho64ui_Looks().placeEcho, true)
    row.set('remaster_place_echo', 'off', false)
    WaitFrames(2)

    -- the measure
    moho64ui_SoundGround('plain')
    local plain = moho64ui_SoundPlaceEcho(256, 10, 256)
    check("open land: no walls", plain.closed .. " " .. plain.count .. " " .. plain.sea, "0 0 0")
    moho64ui_SoundGround('valley', 40, 80)
    local valley = moho64ui_SoundPlaceEcho(256, 10, 256)
    check("a valley: closed, with walls", valley.closed > 0.6 and valley.count >= 2, true)
    near("its wall is half its width away", valley.distance, 40, 6)
    check("high above it no wall", moho64ui_SoundPlaceEcho(256, 90, 256).closed, 0)
    moho64ui_SoundGround('valley', 40, 200)
    check("a wide one is more open", moho64ui_SoundPlaceEcho(256, 10, 256).closed < valley.closed, true)
    moho64ui_SoundGround('valley', 2, 80)
    check("a step of 2 is no wall", moho64ui_SoundPlaceEcho(256, 10, 256).closed, 0)
    moho64ui_SoundGround('sea')
    check("the sea: water all round, no walls", moho64ui_SoundPlaceEcho(256, 30, 256).sea .. " " .. moho64ui_SoundPlaceEcho(256, 30, 256).count, "1 0")
    check("past the map's edge nothing breaks", moho64ui_SoundPlaceEcho(-5000, 10, 9000).count, 0)

    -- a shot, off: the same everywhere
    moho64ui_SoundGround('valley', 40, 80)
    Listen()
    local offClick
    do
        Quiet()
        PlaySound(Sound({Bank = 'Interface', Cue = 'UI_Menu_MouseDown'}))
        offClick = moho64ui_SoundMeasure(400)
        Quiet()
    end
    local off = Shot(256, 10, 256, 60)
    check("off, the shot sounds", Loud(off, 0, 200) > -60 and Loud(off, 300, 3000) < -100, true)
    Quiet()

    row.set('remaster_place_echo', 'on', false)
    WaitSeconds(0.1)
    Quiet()
    Listen()
    local on = Shot(256, 10, 256, 60)
    near("on, the shot itself is as loud", Loud(on, 0, 100), Loud(off, 0, 100), 1.5)
    LOG(string.format("TEST note: valley, dB: shot %.1f, 350-550 ms %.1f (off %.1f), 1-1.5 s %.1f (off %.1f)", Loud(on, 0, 200), Loud(on, 350, 550), Loud(off, 350, 550), Loud(on, 1000, 1500), Loud(off, 1000, 1500)))
    check("in the valley it rolls on", Loud(on, 1000, 1500) > Loud(on, 0, 200) - 45, true)
    Quiet()
    moho64ui_SoundGround('plain')
    Listen()
    moho64ui_SoundMix(3000)
    local open = Shot(256, 10, 256, 60)
    LOG(string.format("TEST note: plain, dB: shot %.1f, 350-550 ms %.1f, 1-1.5 s %.1f", Loud(open, 0, 200), Loud(open, 350, 550), Loud(open, 1000, 1500)))
    check("over open land far less", Loud(open, 1000, 1500) < Loud(on, 1000, 1500) - 6, true)
    Quiet()

    -- one wall in the east: its echo comes from the right
    moho64ui_SoundGround('wall', 40, 60)
    Listen()
    moho64ui_SoundMix(3000)
    local wall = Shot(256, 10, 256, 40)
    local left, right = 0, 0
    for i = 12, 16 do left, right = left + wall[i].left * wall[i].left, right + wall[i].right * wall[i].right end
    LOG(string.format("TEST note: a wall in the east, 550-800 ms: right over left %.1f dB", 10 * math.log10(right / left)))
    check("a wall in the east answers from the right", right > left * 1.5, true)
    Quiet()

    -- under water
    moho64ui_SoundGround('sea')
    Listen()
    moho64ui_SoundMix(3000)
    local over = Shot(256, 32, 256, 6)
    Quiet()
    local torpedo = Shot(256, 20, 256, 6)
    Quiet()
    Listen(20)
    moho64ui_SoundMix(1000)
    local under = Shot(256, 32, 256, 6)
    LOG(string.format("TEST note: the share above 3 kHz: over the sea %.3f, the source under water %.3f, the camera under water %.3f", over[1].high, torpedo[1].high, under[1].high))
    check("each of the three is heard", over[1].left > 0.001 and torpedo[1].left > 0.0001 and under[1].left > 0.0001, true)
    check("a sound under water is dull", torpedo[1].high < over[1].high * 0.5, true)
    check("the camera under water: dull", under[1].high < over[1].high * 0.5, true)
    Quiet()
    PlaySound(Sound({Bank = 'Interface', Cue = 'UI_Menu_MouseDown'}))
    local click = moho64ui_SoundMeasure(400)
    check("the interface's sounds as before, under water too", string.format("%.6f %.6f %.6f", click.left, click.right, click.high),
        string.format("%.6f %.6f %.6f", offClick.left, offClick.right, offClick.high))
    Quiet()

    -- the place changed all the time under a sound that comes again and again: no bend in the samples sharper than without the changes
    local function Changing(change)
        moho64ui_SoundGround('valley', 40, 80)
        Listen()
        Quiet()
        moho64ui_SoundMeasure(100)  -- (the measure's two samples of before are of this quiet)
        local most = 0
        for i = 0, 119 do
            if math.mod(i, 15) == 0 then Listen(height) moho64ui_SoundAt(soft[1], soft[2], 256, 10, 256) end
            if change == 'switch' then
                if math.mod(i, 8) == 4 then
                    row.set('remaster_place_echo', math.mod(math.floor(i / 8), 2) == 0 and 'off' or 'on', false)
                    WaitFrames(2)
                end
            elseif change then
                moho64ui_SoundGround(({'valley', 'sea', 'plain'})[math.mod(i, 3) + 1])
                Listen(math.mod(i, 4) == 0 and 20 or 60)
            end
            most = math.max(most, moho64ui_SoundMeasure(20).jump)
        end
        if change == 'switch' then row.set('remaster_place_echo', 'on', false) WaitFrames(2) end
        Quiet()
        return most
    end
    local still, moving, switched = Changing(false), Changing(true), Changing('switch')
    LOG(string.format("TEST note: the sharpest bend: still %.6f, the place changing %.6f, switched off and on %.6f", still, moving, switched))
    check("nothing clicks when the place changes", moving < still * 1.5 + 0.0003, true)
    check("nor when it is switched", switched < still * 1.5 + 0.0003, true)

    -- an echo still under way when it is switched off, or when all is stopped, is gone
    moho64ui_SoundGround('valley', 40, 80)
    Listen()
    Quiet()
    moho64ui_SoundAt(shot[1], shot[2], 256, 10, 256)
    moho64ui_SoundMix(150)
    row.set('remaster_place_echo', 'off', false)
    WaitFrames(2)
    moho64ui_SoundMix(400)
    StopAllSounds()
    moho64ui_SoundMix(200)
    row.set('remaster_place_echo', 'on', false)
    WaitFrames(2)
    local late = moho64ui_SoundMeasure(1500)
    check("switched off and on again: no echo of before", late.left + late.right < 0.00002, true)
    moho64ui_SoundAt(shot[1], shot[2], 256, 10, 256)
    moho64ui_SoundMix(150)
    StopAllSounds()
    moho64ui_SoundMix(150)
    late = moho64ui_SoundMeasure(1500)
    check("all stopped: the echo with it", late.left + late.right < 0.00002, true)

    -- the lists of calls by chance, with the echo over a valley: nothing breaks, and the same samples each time
    moho64ui_SoundGround('valley', 40, 80)
    local one, text = moho64ui_SoundTrace(3, 1500, true)
    check("a list of calls: the same samples twice", moho64ui_SoundTrace(3, 1500, true), one)
    check("and others than without the echo", (moho64ui_SoundTrace(3, 1500)) ~= one, true)
    LOG("TEST note: " .. tostring(text))

    row.set('remaster_place_echo', 'off', false)
    WaitSeconds(0.1)
    Quiet()
    moho64ui_SoundGround('valley', 40, 80)
    Listen()
    local again = Shot(256, 10, 256, 60)
    check("off again: no more echo", Loud(again, 1000, 1500) < Loud(on, 1000, 1500) - 6, true)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
