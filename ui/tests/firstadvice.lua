-- The first start's recommendation (ours; /moho64ui/lua/firstadvice.lua, called by the main menu's hook; Chris,
-- 2026-11-27, the ideas' number 1: every look starts at its highest, and a weaker PC is RECOMMENDED lower settings).
-- The rule (what is offered for a suggestion against the options set: only what is lower, nothing raised, nothing for
-- a Custom preset), the box's lines, "Keep my settings" (nothing changed, never asked again), "Use recommended" (the
-- three put in as the Options' OK would, the preset's looks with it), and the try the menu makes.
-- [speedtest] (ui/REQUESTS.md 97) The card's speed test before the box, with the host's calls made up (this run has no
-- graphics card): it waits for quiet shaders, starts once, waits while it runs, keeps its result for all profiles, gives a
-- kept one back at the next start instead of testing again, tests again for another card, goes on by memory when the
-- shaders never fall quiet; the box names the card's time; "Keep my settings" marks the first match's check done, "Use
-- recommended" marks the advice 2 (the match then says "still").
--   moho64ui --own ui/data --init <init.lua> --prefs <a copy> --stage frontend --no-world --lua ui/tests/firstadvice.lua --frames 400
-- [fsr] FSR 3 offered at about 1440 lines where the card does not hold 60 frames a second; not at 1080 lines, not on a 4K screen (on by
-- itself there: fsr_4k.lua), not with the original's look, not where the card is fast enough.
-- `-- /pic fsr` leaves its box up, `-- /pic box` leaves the box up at the end (for a --screenshot).
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local Advice = import("/moho64ui/lua/firstadvice.lua")
local ESC, ENTER = 27, 13
local pic = (GetCommandLineArg("/pic", 1) or {})[1] or "none"
local function up(control) return control and not IsDestroyed(control) and true or false end
local function three(t) return t and (t.remaster_preset .. " " .. t.texture_level .. " " .. t.shadow_quality) or "nil" end
local function forget()
    local Prefs = import("/lua/user/prefs.lua")
    local options = Prefs.GetFromCurrentProfile('options') or {}
    options.remaster_first_start_advice = nil
    options.remaster_first_start_check = nil
    Prefs.SetToCurrentProfile('options', options)
end

ForkThread(function()
    WaitSeconds(1)
    -- the rule
    local top = { remaster_preset = 4, texture_level = 0, shadow_quality = 3 }
    check("a card that takes the highest: nothing offered", three(Advice.Offer({ preset = 4, texture_level = 0, shadow_quality = 3 }, top)), "nil")
    check("High suggested against Ultra: the preset alone", three(Advice.Offer({ preset = 3, texture_level = 0, shadow_quality = 3 }, top)), "3 0 3")
    check("High with Medium textures", three(Advice.Offer({ preset = 3, texture_level = 1, shadow_quality = 3 }, top)), "3 1 3")
    -- (2026-12-18: a card without ray tracing: Ultra is High's picture, so High alone is not offered; its textures still are)
    check("no ray tracing: High against Ultra alone offers nothing", three(Advice.Offer({ preset = 3, texture_level = 0, shadow_quality = 3 }, top, true)), "nil")
    check("no ray tracing: High with Medium textures keeps Ultra, lowers the textures", three(Advice.Offer({ preset = 3, texture_level = 1, shadow_quality = 3 }, top, true)), "4 1 3")
    check("the smallest card: Low, Low textures, the smallest shadow map", three(Advice.Offer({ preset = 1, texture_level = 2, shadow_quality = 1 }, top)), "1 2 1")
    check("nothing is raised: a player on Medium with Low textures keeps them where the card could do more",
        three(Advice.Offer({ preset = 3, texture_level = 1, shadow_quality = 2 }, { remaster_preset = 2, texture_level = 2, shadow_quality = 3 })), "2 2 2")
    check("everything set is already lower: nothing offered",
        three(Advice.Offer({ preset = 3, texture_level = 1, shadow_quality = 3 }, { remaster_preset = 1, texture_level = 2, shadow_quality = 1 })), "nil")
    check("a Custom preset is the player's own: nothing offered", three(Advice.Offer({ preset = 1, texture_level = 2, shadow_quality = 1 }, { remaster_preset = 5, texture_level = 0, shadow_quality = 3 })), "nil")
    check("no suggestion: nothing offered", three(Advice.Offer(nil, top)), "nil")
    check("no device yet (preset -1): nothing offered", three(Advice.Offer({ preset = -1 }, top)), "nil")

    -- the lines
    local lines = Advice.Lines({ remaster_preset = 3, texture_level = 1, shadow_quality = 3 }, top, 8192, false)
    check("four lines", table.getn(lines), 4)
    check("the card in words", lines[2], "Your graphics card has 8 GB of memory and does not do ray tracing: a large game at these settings may need more.")
    check("only what would change is named", lines[3], "Recommended for this PC: Remastered Preset High, Texture Detail Medium.")
    lines = Advice.Lines({ remaster_preset = 2, texture_level = 2, shadow_quality = 1 }, top, nil, nil)
    check("a card not known: said without its figures", lines[2], "A large game at these settings may need more than your graphics card has.")
    LOG("TEST note the lines: " .. table.concat(lines, " | "))

    -- the try as the menu makes it: this run draws no world, so no device answers and nothing comes up
    forget()
    check("without a graphics device the try waits", Advice.Try(), 'waiting')
    check("and no box is up", up(Advice.Controls.box), false)

    -- the box; "Keep my settings"
    local logic = import("/lua/options/optionslogic.lua")
    local before = logic.GetCurrent()
    local want = { remaster_preset = 2, texture_level = 2, shadow_quality = 1 }
    lines = Advice.Lines(want, top, 6144, false)
    local box = Advice.Show(want, lines)
    WaitFrames(2)
    check("the box is up", up(box), true)
    if up(box) then
        local frame = GetFrame(0)
        check("it lies inside the screen", box.Left() >= 0 and box.Top() >= 0 and box.Right() <= frame.Right() and box.Bottom() <= frame.Bottom(), true)
        local inside = true
        for _, t in box.texts do
            if t.Left() < box.content.Left() or t.Right() > box.content.Right() then inside = false end
        end
        check("every line of it lies inside the box", inside, true)
        check("its two buttons do not overlap and lie inside it",
            box.use.Right() <= box.keep.Left() and box.use.Left() >= box.content.Left() and box.keep.Right() <= box.content.Right(), true)
        check("its heading", box.texts[1]:GetText(), "Recommended settings for this PC")
    end
    if pic == "box" then
        LOG("TEST done: " .. failed .. " failed")
        return
    end
    check("the profile was not asked before", Advice.Asked(), false)
    if up(box) then box.keep.OnClick(box.keep) end
    WaitFrames(3)
    check("Keep my settings: the box is gone", up(box), false)
    check("the state says kept", Advice.State.state, 'kept')
    check("nothing was changed", three(logic.GetCurrent()), three(before))
    check("the profile is marked as asked", Advice.Asked(), true)
    check("a box by memory alone: the first match's check is left to run", Advice.CheckDone(), false)

    -- Escape keeps too
    forget()
    box = Advice.Show(want, lines)
    WaitFrames(2)
    moho64ui_Key(ESC)
    WaitFrames(3)
    check("Escape: the box is gone, nothing changed, asked", tostring(up(box)) .. " " .. three(logic.GetCurrent()) .. " " .. tostring(Advice.Asked()), "false " .. three(before) .. " true")

    -- "Use recommended"
    forget()
    box = Advice.Show(want, lines)
    WaitFrames(2)
    if up(box) then box.use.OnClick(box.use) end
    WaitFrames(3)
    check("Use recommended: the box is gone", up(box), false)
    check("the state says used", Advice.State.state, 'used')
    local after = logic.GetCurrent()
    check("the three are set", three(after), "2 2 1")
    local looks, same, count = import("/lua/options/options.lua").RemasterPresetValues(2) or {}, true, 0
    for key, value in looks do
        count = count + 1
        if after[key] ~= value then
            same = false
            LOG("TEST note a look of the level not set: " .. tostring(key) .. " is " .. tostring(after[key]) .. ", the level's " .. tostring(value))
        end
    end
    check("with the looks of the preset's level (" .. count .. " of them)", same and count > 0, true)
    local saved = (import("/lua/user/prefs.lua").GetFromCurrentProfile('options') or {})
    check("and saved in the profile", three(saved), "2 2 1")
    check("the profile is marked as asked", Advice.Asked(), true)
    check("a try after it does nothing", Advice.Try(), 'used')

    -- [speedtest] the card's speed, the host's calls made up
    local names = { 'moho64ui_SuggestedPreset', 'moho64ui_StartSpeedTest', 'moho64ui_SpeedTestText', 'moho64ui_SetSpeedTest', 'moho64ui_ShaderWork' }
    local real = {}
    for _, n in names do real[n] = rawget(_G, n) end
    local host = { pending = false, text = "", started = 0, given = false, compiled = 10, compiling = 1, presetNow = false, ms = -1, msNow = -1, preset = 4 }
    rawset(_G, 'moho64ui_SuggestedPreset', function(now, streaming, scale, fsr3)
        if scale and not host.older then  -- [fsr] (as if they were set)
            host.asked = (scale and string.format("%.2f", scale) or "none") .. " " .. tostring(fsr3)
            return { preset = host.fsrPreset, texture_level = 0, shadow_quality = 3, reason = "made up", pending = false, card_ms = host.fsrMs, card_ms_now = host.fsrMs }
        end
        host.presetNow = now
        return { preset = host.preset, texture_level = 0, shadow_quality = 3, reason = "made up", pending = host.pending, card_ms = host.ms, card_ms_now = host.msNow }
    end)
    rawset(_G, 'moho64ui_StartSpeedTest', function() host.started = host.started + 1; host.pending = true; return true end)
    rawset(_G, 'moho64ui_SpeedTestText', function() return host.text end)
    rawset(_G, 'moho64ui_SetSpeedTest', function(t)
        host.given = t
        if t == "card A" then host.text = t; return true end
        return false
    end)
    rawset(_G, 'moho64ui_ShaderWork', function() return { compiled = host.compiled, fromCache = 0, compiling = host.compiling } end)
    local function options() return import("/lua/user/prefs.lua").GetFromCurrentProfile('options') or {} end
    local function fresh()
        local Prefs = import("/lua/user/prefs.lua")
        local o = options()
        o.remaster_first_start_advice, o.remaster_first_start_check = nil, nil
        Prefs.SetToCurrentProfile('options', o)
        Advice.State.state = 'off'
        Advice.Speed.asked, Advice.Speed.looks, Advice.Speed.compiled, Advice.Speed.given = false, 0, false, false
    end
    local function close()
        local b = Advice.Controls.box
        if up(b) then b.keep.OnClick(b.keep) end
        WaitFrames(3)
    end
    logic.SetCurrent(before)
    SetPreference(Advice.kSpeedKey, "")
    fresh()
    check("shaders being compiled: the advice waits, no test yet", Advice.Try() .. " " .. host.started, "testing 0")
    host.compiling, host.compiled = 0, 11
    check("the compiler idle but its count changed since the last look: still waiting", Advice.Try() .. " " .. host.started, "testing 0")
    check("idle and unchanged for one look: the test starts", Advice.Try() .. " " .. host.started, "testing 1")
    check("while it runs: waiting, not started again", Advice.Try() .. " " .. host.started, "testing 1")
    check("the preset set is asked about (for the card's time with it)", host.presetNow, before.remaster_preset)
    check("no box while it runs", up(Advice.Controls.box), false)
    host.pending, host.text, host.preset, host.ms, host.msNow = false, "card A", 2, 15, 25
    check("its result in: the box", Advice.Try(), 'asking')
    check("the result kept for all profiles", GetPreference(Advice.kSpeedKey), "card A")
    check("the box names the card's time", string.find(Advice.State.text, "would take about 25 ms a frame at these settings; 60 frames a second need under 16.7.", 1, true) ~= nil, true)
    LOG("TEST note the box with the card's time: " .. Advice.State.text)
    close()
    check("Keep my settings: asked (1), and the first match's check marked done", tostring(options().remaster_first_start_advice) .. " " .. tostring(options().remaster_first_start_check), "1 1")

    -- the next start (a new run: nothing measured in it yet) with the result kept: given back, no test
    fresh()
    host.text, host.compiling = "", 1
    check("a kept result: no waiting for the shaders, the box at once", Advice.Try(), 'asking')
    check("the kept line given back, no test", tostring(host.given) .. " " .. host.started, "card A 1")
    local b2 = Advice.Controls.box
    if up(b2) then b2.use.OnClick(b2.use) end
    WaitFrames(3)
    check("Use recommended: the advice marked 2, the first match's check left to run", tostring(options().remaster_first_start_advice) .. " " .. tostring(options().remaster_first_start_check), "2 nil")
    logic.SetCurrent(before)

    -- another card: the kept line is not taken, the test runs again
    fresh()
    SetPreference(Advice.kSpeedKey, "card B")
    host.text, host.compiling, host.pending = "", 0, false
    Advice.Try()
    check("another card's result not taken: the test again", Advice.Try() .. " " .. tostring(host.given) .. " " .. host.started, "testing card B 2")
    host.pending, host.text, host.preset, host.ms, host.msNow = false, "card C", 4, 10, 10
    check("its result in, nothing lower to recommend", Advice.Try(), 'none')
    check("the new card's line replaces the other's", GetPreference(Advice.kSpeedKey), "card C")
    host.msNow = 17.5
    check("a time near 16.7 counts as fast enough in the box's words", table.concat(Advice.Lines({ remaster_preset = 3, texture_level = 1, shadow_quality = 3 }, top, 8192, nil, 17.5), " "),
        table.concat(Advice.Lines({ remaster_preset = 3, texture_level = 1, shadow_quality = 3 }, top, 8192, nil, nil), " "))

    check("and one past it (19.4 ms, over 16.7 x 1.15) is said", string.find(table.concat(Advice.Lines({ remaster_preset = 3, texture_level = 1, shadow_quality = 3 }, top, 8192, nil, 19.4), " "),
        "would take about 19 ms a frame", 1, true) ~= nil, true)

    -- the first match has checked already (a game begun while the menu still waited): no box
    fresh()
    local Prefs = import("/lua/user/prefs.lua")
    local o = options()
    o.remaster_first_start_check = 1
    Prefs.SetToCurrentProfile('options', o)
    host.preset, host.ms, host.msNow = 2, 15, 25
    check("the first match's check done before: no box", Advice.Try() .. " " .. tostring(up(Advice.Controls.box)), "before false")

    -- shaders never quiet: by memory alone after the looks allowed
    fresh()
    SetPreference(Advice.kSpeedKey, "")
    host.text, host.compiling, host.preset, host.ms, host.msNow = "", 1, 4, -1, -1
    local most = Advice.kQuietLooks
    Advice.kQuietLooks = 3
    local states = Advice.Try() .. " " .. Advice.Try() .. " " .. Advice.Try()
    check("shaders never quiet: after the looks allowed, by memory (nothing lower here), no test", states .. " " .. host.started, "testing testing none 2")
    Advice.kQuietLooks = most

    -- [fsr] on a made-up screen; the mouse for every button
    local realPixels, realRays = rawget(_G, 'moho64ui_WindowPixels'), rawget(_G, 'moho64ui_RayTracingSupported')
    local screen = { 2560, 1440 }
    rawset(_G, 'moho64ui_WindowPixels', function() return screen[1], screen[2] end)
    rawset(_G, 'moho64ui_RayTracingSupported', function() return true end)
    import("/moho64ui/lua/fsrnotice.lua").State.state = 'kept'  -- (the 4K screen's own question is fsr_4k.lua's)
    local function set(changes)
        local c = logic.GetCurrent()
        for key, value in import("/lua/options/options.lua").RemasterPresetValues(changes.remaster_preset or 4) or {} do c[key] = value end
        c.remaster_preset, c.texture_level, c.shadow_quality, c.remaster_look = 4, 0, 3, nil
        c.remaster_upscale, c.remaster_temporal_upscale = 1, 0
        for key, value in changes do c[key] = value end
        logic.SetCurrent(c)
    end
    local function five(t) return three(t) .. " " .. string.format("%.2f", t.remaster_upscale) .. " " .. tostring(t.remaster_temporal_upscale) end
    local function case(width, height, preset, ms, now, fsrPreset, fsrMs, changes)
        screen = { width, height }
        set(changes or {})
        fresh()
        host.text, host.compiling, host.pending, host.asked = "card A", 0, false, "no"
        host.preset, host.ms, host.msNow, host.fsrPreset, host.fsrMs = preset, ms, now, fsrPreset, fsrMs
        local state = Advice.Try()
        WaitFrames(2)
        local b = Advice.Controls.box
        return state .. " " .. (up(b) and (b.other and "3 buttons" or b.keep and "2 buttons" or "1 button") or "no box")
    end
    local function press(which)
        local button = Advice.Controls.box[which]
        local x, y = (button.Left() + button.Right()) / 2, (button.Top() + button.Bottom()) / 2
        moho64ui_MouseMove(x, y)
        WaitFrames(1)
        moho64ui_MouseButton("Left", true, x, y)
        moho64ui_MouseButton("Left", false, x, y)
        WaitFrames(3)
        return Advice.State.state .. " " .. tostring(up(Advice.Controls.box))
    end
    check("1440 lines, the card holds 60: no offer", case(2560, 1440, 4, 14, 14, 4, 8) .. ", asked " .. host.asked, "none no box, asked no")
    check("1440 lines, too slow: both ways to choose from", case(2560, 1440, 2, 15, 25, 4, 14), "asking 3 buttons")
    check("asked as if both were on", host.asked, "0.59 1")
    LOG("TEST note the box with FSR 3: " .. Advice.State.text)
    check("it says that every look stays, and the other way", string.find(Advice.State.text, "every look stays. Or keep the full sharpness with lower settings: Remastered Preset Medium.", 1, true) ~= nil, true)
    local b3 = Advice.Controls.box
    if pic == "fsr" then
        LOG("TEST done: " .. failed .. " failed")
        return
    end
    local wide = 0
    for _, t in b3.texts do wide = math.max(wide, t.Width()) end
    check("every line inside the box", wide <= b3.content.Width(), true)
    check("its three buttons side by side inside it", b3.content.Left() <= b3.use.Left() and b3.use.Right() <= b3.other.Left() and b3.other.Right() <= b3.keep.Left()
        and b3.keep.Right() <= b3.content.Right(), true)
    check("Keep my settings", press("keep") .. " " .. five(options()), "kept false 4 0 3 1.00 0")
    case(2560, 1440, 2, 15, 25, 4, 14)
    check("Use FSR 3: both rows, the looks as they were", press("use") .. " " .. five(options()), "used false 4 0 3 0.59 1")
    check("in force", moho64ui_Looks().temporalUpscale == true or moho64ui_Looks().temporalUpscale == 1, true)
    check("the first match's check is left to run", tostring(options().remaster_first_start_advice) .. " " .. tostring(options().remaster_first_start_check), "2 nil")
    case(2560, 1440, 2, 15, 25, 4, 14)
    check("Lower settings: the preset, no FSR 3", press("other") .. " " .. five(options()), "used false 2 0 3 1.00 0")
    check("and it is noted that FSR 3 was turned down (3)", options().remaster_first_start_advice, 3)
    for _, way in { { ENTER, "used false 4 0 3 0.59 1" }, { ESC, "kept false 4 0 3 1.00 0" } } do
        case(2560, 1440, 2, 15, 25, 4, 14)
        moho64ui_Key(way[1])
        WaitFrames(3)
        check(way[1] == ENTER and "Enter: FSR 3" or "Escape: nothing", Advice.State.state .. " " .. tostring(up(Advice.Controls.box)) .. " " .. five(options()), way[2])
    end
    host.older = true
    check("a program that does not know the question: the box as before", case(2560, 1440, 2, 15, 25, 4, 14), "asking 2 buttons")
    close()
    host.older = false
    check("started at Low on built-in graphics and too slow: FSR 3 recommended", case(2560, 1440, 1, 30, 30, 1, 17, { remaster_preset = 1, remaster_first_start_low = 2 }), "asking 2 buttons")
    LOG("TEST note the box after a start at Low: " .. Advice.State.text)
    check("and set", press("use") .. " " .. five(options()), "used false 1 0 3 0.59 1")
    local o2 = options()
    o2.remaster_first_start_low = nil
    Prefs.SetToCurrentProfile('options', o2)
    case(3440, 1440, 2, 15, 25, 3, 14)
    check("FSR 3 that holds only High: named", string.find(Advice.State.text, "sharpened up to your screen, with Remastered Preset High.", 1, true) ~= nil, true)
    check("and set", press("use") .. " " .. five(options()), "used false 3 0 3 0.59 1")
    check("too slow even at Low: FSR 3 is part of the recommendation", case(2560, 1440, 1, 30, 60, 1, 18), "asking 2 buttons")
    LOG("TEST note the box at Low: " .. Advice.State.text)
    check("and set with it", press("use") .. " " .. five(options()), "used false 1 0 3 0.59 1")
    check("FSR 3 helps to no higher preset, the lower one is fast enough: the box as before", case(2560, 1440, 3, 15, 25, 3, 12) .. " " .. tostring(Advice.State.fsr), "asking 2 buttons false")
    close()
    check("a small window: no FSR 3", case(1600, 900, 2, 15, 25, 4, 14) .. ", asked " .. host.asked, "asking 2 buttons, asked no")
    close()
    -- (a GTX 1080 at 1080 lines, 2026-12-29: 36 ms at Ultra, Low held by its estimate at full size, Medium with FSR 3)
    check("1080 lines: offered there too", case(1920, 1080, 1, 15, 36, 2, 16.4) .. ", asked " .. host.asked, "asking 3 buttons, asked 0.59 1")
    check("and set", press("use") .. " " .. five(options()), "used false 2 0 3 0.59 1")
    close()
    check("a window on a 1080-line desktop under Ubuntu's bars: there too", case(1920, 992, 1, 15, 36, 2, 16.4) .. ", asked " .. host.asked, "asking 3 buttons, asked 0.59 1")
    close()
    check("1680 x 1050: no FSR 3", case(1680, 1050, 1, 15, 36, 2, 16.4) .. ", asked " .. host.asked, "asking 2 buttons, asked no")
    close()
    check("a 4K screen, on by itself: no offer of it", case(3840, 2160, 2, 15, 25, 4, 14, { remaster_upscale = 0.59, remaster_temporal_upscale = 1 }) .. ", asked " .. host.asked, "asking 2 buttons, asked no")
    close()
    check("a 4K screen, switched off by the player: not offered here", case(3840, 2160, 2, 15, 25, 4, 14) .. ", asked " .. host.asked, "asking 2 buttons, asked no")
    close()
    check("the original's look: nothing", case(2560, 1440, 2, 15, 25, 4, 14, { remaster_preset = 0, remaster_look = 'original' }) .. ", asked " .. host.asked, "none no box, asked no")
    check("a Render Scale of the player's own: no FSR 3", case(2560, 1440, 2, 15, 25, 4, 14, { remaster_upscale = 0.77 }) .. ", asked " .. host.asked, "asking 2 buttons, asked no")
    close()
    rawset(_G, 'moho64ui_WindowPixels', realPixels)
    rawset(_G, 'moho64ui_RayTracingSupported', realRays)
    for _, n in names do rawset(_G, n, real[n]) end
    LOG("TEST done: " .. failed .. " failed")
end)
