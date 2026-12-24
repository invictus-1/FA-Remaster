-- A first start on graphics built into the processor begins at Low (ours; /moho64ui/lua/firstadvice.lua StartLow; Chris,
-- 2026-12-22). Which profiles are lowered and which are not, the main menu's own way there, the box after it (why it
-- started so; more is offered only by the card's measured speed; one button when nothing is), and that everything else
-- starts as before. The device's kind is made up here (moho64ui_CardKind replaced), and at the program's start
-- (MOHO64UI_CARD_KIND=2: the menu has then lowered the test's fresh profile before this script looks: `-- /menu low`;
-- 3: `low3`; 1 or none: it has not: `-- /menu high`; 2 with a profile used before: `-- /menu old`). So too in a game begun
-- without the menu (--stage setup --session ..: the loading screen has lowered it).
--   moho64ui --own ui/data --init <init.lua> --prefs <a copy> --stage frontend --no-world --lua ui/tests/builtin_low.lua --frames 500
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
local Prefs = import("/lua/user/prefs.lua")
local logic = import("/lua/options/optionslogic.lua")
local menuRun = (GetCommandLineArg("/menu", 1) or {})[1]
local pic = (GetCommandLineArg("/pic", 1) or {})[1] or "none"
local function up(control) return control and not IsDestroyed(control) and true or false end
local function saved() return Prefs.GetFromCurrentProfile('options') or {} end
local function three(t) return tostring(t.remaster_preset) .. " " .. tostring(t.texture_level) .. " " .. tostring(t.shadow_quality) end
local function own(t) return tostring(t.antialiasing) .. " " .. tostring(t.fidelity) .. " " .. tostring(t.level_of_detail) end
local kind = nil
local function profile(options)
    Prefs.SetToCurrentProfile('options', options)
    Advice.State.state = 'off'
end

ForkThread(function()
    WaitSeconds(1)
    if menuRun == "old" then  -- (built-in graphics, a profile with choices of ours: as it was)
        check("the main menu alone, a profile used before: untouched", tostring(saved().remaster_first_start_low) .. " " .. logic.GetCurrent().remaster_preset, "nil 4")
        LOG("TEST done: " .. failed .. " failed")
        return
    end
    if menuRun then
        local low = menuRun ~= "high"
        check("the program alone: the profile's preset", tostring(saved().remaster_preset), low and "1" or "4")
        check("the options in force", logic.GetCurrent().remaster_preset, low and 1 or 4)
        local rays = moho64ui_Looks().rayTracing
        check("the looks themselves: ray tracing asked for", rays == true or rays == 1, not low)
        check("no longer counted as untouched once lowered", tostring(saved().remaster_untouched), low and "nil" or "31")
        check("noted in the profile", tostring(saved().remaster_first_start_low), menuRun == "low" and "2" or low and "3" or "nil")
        LOG("TEST done: " .. failed .. " failed")
        return
    end
    local real = {}
    for _, n in { 'moho64ui_CardKind', 'moho64ui_SuggestedPreset', 'moho64ui_StartSpeedTest', 'moho64ui_SpeedTestText' } do real[n] = rawget(_G, n) end
    rawset(_G, 'moho64ui_CardKind', function() return kind end)
    local before = logic.GetCurrent()

    -- who is lowered
    profile({})
    check("the device not known yet: nothing", tostring(Advice.StartLow()) .. " " .. tostring(saved().remaster_preset), "false nil")
    kind = 1
    check("a card of its own (also beside built-in graphics that are not in use): nothing", tostring(Advice.StartLow()) .. " " .. tostring(saved().remaster_preset), "false nil")
    kind = 2
    check("built-in graphics, a fresh profile: lowered", Advice.StartLow(), true)
    check("Low, Medium textures, the small shadow map, saved", three(saved()), "1 1 1")
    check("and in force", three(logic.GetCurrent()), "1 1 1")
    check("no anti-aliasing of the scene, Fidelity and Level of Detail as the original's Low", own(saved()), "0 1 1")
    check("the renderer has them", tostring(moho64ui_Looks().sceneSamples) .. " " .. tostring(moho64ui_Looks().fidelity), "1 1")
    local same = true
    for key, value in import("/lua/options/options.lua").RemasterPresetValues(1) do
        if saved()[key] ~= value then
            same = false
            LOG("TEST note not Low's: " .. key .. " " .. tostring(saved()[key]) .. ", want " .. tostring(value))
        end
    end
    check("with every look of the level", same, true)
    check("noted", saved().remaster_first_start_low, 2)
    check("once only", Advice.StartLow(), false)
    check("the player's choice after it stays", (function()
        local o = logic.GetCurrent()
        o.remaster_preset = 4
        logic.SetCurrent(o)
        return tostring(Advice.StartLow()) .. " " .. saved().remaster_preset
    end)(), "false 4")
    kind = 3
    profile({})
    check("the processor alone, without graphics: lowered too", tostring(Advice.StartLow()) .. " " .. three(saved()), "true 1 1 1")
    kind = 2
    -- a profile taken over from the original game: its own Texture Detail and Shadow Fidelity stay
    profile({ texture_level = 0, shadow_quality = 3, primary_adapter = 'windowed' })
    check("a profile of the original game: Low, but its own textures and shadows", tostring(Advice.StartLow()) .. " " .. three(saved()), "true 1 0 3")
    check("what it had not goes down with it", own(saved()), "0 1 1")
    profile({ remaster_untouched = 3, remaster_preset = 4, texture_level = 0, shadow_quality = 3, antialiasing = 2, fidelity = 2, level_of_detail = 0 })
    check("a profile marked before those three were in the mark: another value than our default is its own, and stays",
        tostring(Advice.StartLow()) .. " " .. three(saved()) .. " " .. own(saved()), "true 1 0 3 2 1 0")
    profile({ antialiasing = 2, level_of_detail = 0 })
    logic.GetCurrent()
    check("the original game's own Anti-Aliasing and Level of Detail stay, the rest goes down", tostring(Advice.StartLow()) .. " " .. three(saved()) .. " " .. own(saved()), "true 1 1 1 2 1 0")
    profile({})
    local smooth = logic.GetCurrent()
    smooth.antialiasing = 2
    logic.SetCurrent(smooth)
    check("Anti-Aliasing changed first is a choice: untouched", tostring(Advice.StartLow()) .. " " .. three(saved()) .. " " .. own(saved()), "false 4 0 3 2 2 2")
    profile({})
    logic.GetCurrent()
    -- the program's own way: the defaults are filled in and saved before anyone asks for the kind of the graphics
    profile({})
    kind = 1
    logic.GetCurrent()
    check("a fresh profile after the defaults were filled in: Ultra, marked untouched", tostring(Advice.StartLow()) .. " " .. three(saved()) .. " " .. tostring(saved().remaster_untouched), "false 4 0 3 0")
    kind = 2
    check("the graphics known later, or at the next start: lowered", tostring(Advice.StartLow()) .. " " .. three(saved()) .. " " .. tostring(saved().remaster_untouched), "true 1 1 1 nil")
    profile({ shadow_quality = 2 })
    logic.GetCurrent()
    check("the original game's Shadow Fidelity alone is kept, the filled in textures are not", tostring(Advice.StartLow()) .. " " .. three(saved()), "true 1 1 2")
    profile({ texture_level = 2 })
    logic.GetCurrent()
    check("and the other way round", tostring(Advice.StartLow()) .. " " .. three(saved()), "true 1 2 1")
    profile({})
    logic.SetCurrent(logic.GetCurrent())
    check("OK with nothing changed is no choice (the profile dialog's): still marked", tostring(saved().remaster_untouched), "0")
    local chosen = logic.GetCurrent()
    chosen.remaster_weather_effects = 0
    logic.SetCurrent(chosen)
    check("one look changed is a choice: untouched", tostring(Advice.StartLow()) .. " " .. three(saved()) .. " " .. tostring(saved().remaster_untouched), "false 4 0 3 nil")
    profile({})
    local lens = logic.GetCurrent()  -- (a look no level holds: Low does not touch it)
    lens.remaster_lens = lens.remaster_lens == 0 and 1 or 0
    logic.SetCurrent(lens)
    check("a look that no level holds: lowered, and it stays as chosen", tostring(Advice.StartLow()) .. " " .. three(saved()) .. " " .. tostring(saved().remaster_lens == lens.remaster_lens), "true 1 1 1 true")
    profile({})
    local louder = logic.GetCurrent()
    louder.master_volume = (louder.master_volume or 100) == 50 and 60 or 50
    logic.SetCurrent(louder)
    check("a volume changed first says nothing about the picture: lowered", tostring(Advice.StartLow()) .. " " .. three(saved()) .. " " .. tostring(saved().master_volume == louder.master_volume), "true 1 1 1 true")

    -- no profile yet: Low's looks are in force without being saved; the profile that comes is lowered, or its own are put in force
    local function rays() local on = moho64ui_Looks().rayTracing return on == true or on == 1 end
    local exist = Prefs.ProfilesExist
    local function none(options, before)
        profile({ remaster_preset = 4 })
        logic.Apply(true)
        local there = rays()
        Prefs.ProfilesExist = function() return false end
        Advice.StartLow()
        local without = rays()
        Prefs.ProfilesExist = exist
        profile(options)
        logic.GetCurrent()
        if before then before() end
        return tostring(there) .. " " .. tostring(without) .. " "
    end
    check("no profile, then one that is left alone: Low from the first moment on", none({}) .. tostring(Advice.StartLow()) .. " " .. tostring(rays()) .. " " .. three(saved()), "true false true false 1 1 1")
    check("no profile, then one with a look chosen in the dialog's Options: all its looks are in force", none({}, function()
        local o = logic.GetCurrent()
        o.remaster_weather_effects = 0
        logic.SetCurrent(o)
    end) .. tostring(Advice.StartLow()) .. " " .. tostring(rays()) .. " " .. three(saved()), "true false false true 4 0 3")
    -- the question whether to start again for an option: nothing is changed while it is open
    profile({})
    local answer = false
    logic.SetSummonRestartDialogCallback(function(proceed, cancel) answer = cancel end)
    local item = false
    for _, section in logic.GetOptionsData() do
        for _, i in section.items do if i.restart == true and not item then item = i end end
    end
    local other = {}
    for key, value in logic.GetCurrent() do other[key] = value end
    other[item.key] = 'another'
    logic.SetCurrent(logic.GetCurrent(), other)
    check("the question to start again is open: nothing yet", tostring(answer and true or false) .. " " .. tostring(Advice.StartLow()) .. " " .. three(saved()), "true false 4 0 3")
    logic.RemasterRestartAsked = false
    logic.SetSummonRestartDialogCallback(nil)
    check("answered: lowered", tostring(Advice.StartLow()) .. " " .. three(saved()), "true 1 1 1")
    -- (an older build of ours on the same preferences, or a mod that writes the options itself, leaves the mark in)
    for what, chosen in {["a preset"] = {remaster_untouched = 0, remaster_preset = 2}, ["one look"] = {remaster_untouched = 0, remaster_preset = 4, remaster_weather_effects = 0}} do
        profile(chosen)
        check("the mark left in beside " .. what .. " somebody chose: nothing is lowered, the mark goes", tostring(Advice.StartLow()) .. " " .. tostring(saved().remaster_preset) .. " " .. tostring(saved().remaster_untouched), "false " .. chosen.remaster_preset .. " nil")
    end
    -- existing profiles of ours
    profile({ remaster_preset = 4 })
    check("a profile with a choice of ours: untouched", tostring(Advice.StartLow()) .. " " .. saved().remaster_preset, "false 4")
    profile({ remaster_first_start_advice = 1 })
    check("a profile asked before: untouched", tostring(Advice.StartLow()) .. " " .. tostring(saved().remaster_preset), "false 4")
    profile({ remaster_first_start_check = 1 })
    check("a profile whose first match has measured: untouched", tostring(Advice.StartLow()) .. " " .. tostring(saved().remaster_preset), "false 4")

    -- what is offered after it
    local low = { remaster_preset = 1, texture_level = 1, shadow_quality = 1 }
    local function offer(p, t, s, ms)
        local w = Advice.OfferAfterLow({ preset = p, texture_level = t, shadow_quality = s, card_ms = ms }, low)
        return w and three(w) or "nil"
    end
    check("more by the measured speed: offered", offer(2, 1, 2, 15), "2 1 2")
    check("Medium: what else went down with Low stays down", own(Advice.OfferAfterLow({ preset = 2, texture_level = 1, shadow_quality = 2, card_ms = 15 },
        { remaster_preset = 1, texture_level = 1, shadow_quality = 1, antialiasing = 0, fidelity = 1, level_of_detail = 1 })), "nil nil nil")
    check("High: it goes back up, but for what was changed meanwhile", own(Advice.OfferAfterLow({ preset = 3, texture_level = 0, shadow_quality = 3, card_ms = 9 },
        { remaster_preset = 1, texture_level = 1, shadow_quality = 1, antialiasing = 2, fidelity = 1, level_of_detail = 1 })), "nil 2 2")
    check("more by memory alone: not offered", offer(3, 0, 3, -1), "nil")
    check("Low by the measured speed: nothing", offer(1, 1, 1, 40), "nil")
    check("Low with lower textures: these", offer(1, 2, 1, 40), "1 2 1")
    check("no suggestion: nothing", tostring(Advice.OfferAfterLow(nil, low)), "nil")

    -- the box, by the menu's try, the host's answers made up
    local s = { preset = 1, texture_level = 1, shadow_quality = 1, reason = "made up", pending = false, card_ms = 40, card_ms_now = 40 }
    rawset(_G, 'moho64ui_SuggestedPreset', function() return s end)
    rawset(_G, 'moho64ui_StartSpeedTest', function() return false end)
    rawset(_G, 'moho64ui_SpeedTestText', function() return "" end)
    profile({})
    Advice.Speed.asked = true
    check("a try on a fresh profile lowers it and asks", Advice.Try() .. " " .. saved().remaster_preset, "asking 1")
    WaitFrames(2)
    local box = Advice.Controls.box
    check("the box says why", string.find(Advice.State.text, "built into its processor", 1, true) and true or false, true)
    check("nothing to recommend: one button", tostring(up(box)) .. " " .. tostring(box and box.keep), "true false")
    if pic == "one" then LOG("TEST done: " .. failed .. " failed") return end
    if up(box) then box.use.OnClick(box.use) end
    WaitFrames(3)
    check("OK: gone, asked, nothing changed", tostring(up(box)) .. " " .. tostring(Advice.Asked()) .. " " .. three(saved()), "false true 1 1 1")
    check("the first match still measures", Advice.CheckDone(), false)
    s = { preset = 2, texture_level = 1, shadow_quality = 2, reason = "made up", pending = false, card_ms = 15, card_ms_now = 9 }
    profile({})
    check("a stronger one: the box again", Advice.Try(), 'asking')
    WaitFrames(2)
    box = Advice.Controls.box
    check("it offers Medium", string.find(Advice.State.text, "Remastered Preset Medium", 1, true) and true or false, true)
    if up(box) then
        local inside = true
        for _, t in box.texts do if t.Left() < box.content.Left() or t.Right() > box.content.Right() then inside = false end end
        check("every line lies inside the box, two buttons", tostring(inside) .. " " .. tostring(up(box.keep)), "true true")
    end
    if pic == "two" then LOG("TEST done: " .. failed .. " failed") return end
    if up(box) then box.use.OnClick(box.use) end
    WaitFrames(3)
    check("Use recommended: put in", three(saved()), "2 1 2")
    s = { preset = 3, texture_level = 0, shadow_quality = 3, reason = "made up", pending = false, card_ms = 9, card_ms_now = 4 }
    profile({})
    Advice.Try()
    WaitFrames(2)
    box = Advice.Controls.box
    if up(box) then
        local inside = true
        for _, t in box.texts do if t.Left() < box.content.Left() or t.Right() > box.content.Right() then inside = false end end
        check("High: every line lies inside the box", inside, true)
        LOG("TEST note " .. Advice.State.text)
        box.use.OnClick(box.use)
    end
    WaitFrames(3)
    check("High: put in, with what else had gone down", three(saved()) .. " " .. own(saved()), "3 0 3 4 2 2")
    profile({})
    Advice.Try()
    WaitFrames(2)
    moho64ui_Key(27)
    WaitFrames(3)
    check("Escape: Low stays", tostring(up(Advice.Controls.box)) .. " " .. three(saved()), "false 1 1 1")

    -- the Options' strip there (/moho64ui/lua/memory_strip.lua): a preset above Low is said to be slow, unless the measured
    -- speed carries it (the host made up as the renderer answers: `speed` the milliseconds of each preset, false not known)
    local strip = import("/moho64ui/lua/memory_strip.lua")
    local speed, rays = false, true
    real.moho64ui_RayTracingSupported = moho64ui_RayTracingSupported
    rawset(_G, 'moho64ui_RayTracingSupported', function() return rays end)
    rawset(_G, 'moho64ui_SuggestedPreset', function(now)
        return { preset = s.preset, texture_level = s.texture_level, shadow_quality = s.shadow_quality, reason = "made up", pending = false,
            card_ms = speed and speed[s.preset] or -1, card_ms_now = speed and now and speed[now] or -1 }
    end)
    local function slow(preset) return strip.SlowPreset({ remaster_preset = preset }) and "said" or "-" end
    local function all() return slow(0) .. " " .. slow(1) .. " " .. slow(2) .. " " .. slow(3) .. " " .. slow(4) .. " " .. slow(5) end
    s = { preset = 1, texture_level = 1, shadow_quality = 1 }
    check("the speed not known: Medium, High and Ultra are said to be slow", all(), "- - said said said -")
    s = { preset = 3, texture_level = 0, shadow_quality = 3 }
    kind = 3
    local rec = strip.Recommendation({ remaster_preset = 4, texture_level = 0, shadow_quality = 3 })
    check("the processor itself, High by its memory: Low is recommended", rec and three(rec.want) .. " " .. tostring(rec.differs), "1 1 1 true")
    check("and the others said to be slow", all(), "- - said said said -")
    kind = 2
    s = { preset = 2, texture_level = 1, shadow_quality = 2 }
    speed = { 8, 15, 25, 40 }
    check("measured, good for Medium: only above that", all(), "- - - said said -")
    check("and Medium recommended", three(strip.Recommendation({}).want), "2 1 2")
    speed = { 5, 9, 15, 40 }
    check("good for High: only Ultra", all(), "- - - - said -")
    rays = false
    check("without ray tracing Ultra is High's picture: not said", all(), "- - - - - -")
    rays = true
    -- (a result kept from an earlier start is given back once, and counts)
    local kept, given = GetPreference(Advice.kSpeedKey), 0
    local set = rawget(_G, 'moho64ui_SetSpeedTest')
    speed = false
    SetPreference(Advice.kSpeedKey, "made up")
    rawset(_G, 'moho64ui_SetSpeedTest', function(text) given, speed = given + 1, { 8, 15, 25, 40 } return text == "made up" end)
    check("a kept result is given back", all() .. " " .. given, "- - - said said - 1")
    rawset(_G, 'moho64ui_SetSpeedTest', set)
    SetPreference(Advice.kSpeedKey, kept)
    speed = false
    local ask = moho64ui_SuggestedPreset
    rawset(_G, 'moho64ui_SuggestedPreset', function() return nil end)
    check("no suggestion at all: still said", slow(4) .. " " .. slow(1), "said -")
    rawset(_G, 'moho64ui_SuggestedPreset', ask)
    kind, s = 1, { preset = 3, texture_level = 0, shadow_quality = 3 }
    check("a card of its own: never", all(), "- - - - - -")
    check("and the renderer's suggestion as it is", three(strip.Recommendation({}).want), "3 0 3")
    kind, s = 2, { preset = 1, texture_level = 1, shadow_quality = 1 }

    -- the line in the dialog itself, on the Remastered tab, inside the screen
    local Dialog = import('/lua/ui/dialogs/options.lua')
    local O = import('/lua/options/options.lua')
    local working = logic.GetCurrent()
    working.remaster_preset = 3
    logic.SetCurrent(working)
    Dialog.CreateDialog(GetFrame(0))
    local dialog
    for _, b in Dialog.RemasterOptionsTabButtons(GetFrame(0)) do
        dialog = b:GetParent()
        if b.tabData == O.options.remaster then b:OnClick() end
    end
    WaitFrames(40)
    local S, line = strip.State, false
    for i, l in S.lines do if string.find(l, "built into its processor", 1, true) then line = i end end
    check("High chosen: the strip's second line says it", line, 2)
    LOG("TEST note the strip: " .. table.concat(S.lines, " / "))
    if up(S.panel) then
        LOG("TEST note the dialog " .. dialog.Top() .. " to " .. dialog.Bottom() .. ", the strip " .. S.panel.Top() .. " to " .. S.panel.Bottom() .. ", the screen " .. GetFrame(0).Height())
        local rows = ""
        for _, t in S.texts do rows = rows .. t:GetText() .. " " end
        check("the warning is among the rows drawn", string.find(rows, "built into its", 1, true) ~= nil, true)
        if GetFrame(0).Height() >= 1000 then
            check("the strip ends on the screen", S.panel.Bottom() <= GetFrame(0).Height(), true)
        else  -- (a small screen: the lines of detail made way)
            check("no line of detail is drawn", string.find(rows, "Largest", 1, true) or string.find(rows, "made ahead", 1, true) or false, false)
        end
    end
    if pic == "strip" then LOG("TEST done: " .. failed .. " failed") return end
    logic.SetValue('remaster_preset', 1)
    WaitFrames(40)
    line = false
    for i, l in S.lines do if string.find(l, "built into its processor", 1, true) then line = i end end
    check("Low chosen in the dialog: gone", line, false)
    if up(dialog) then dialog:Destroy() end

    for n, f in real do rawset(_G, n, f) end
    logic.SetCurrent(before)
    LOG("TEST done: " .. failed .. " failed")
end)
