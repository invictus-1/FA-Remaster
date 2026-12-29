-- FSR 3 by itself on a 4K screen (Chris, 2026-12-25; /lua/options/options.lua RemasterLargeScreen, /moho64ui/lua/fsrnotice.lua).
-- On the main menu, the screen by --size; the case after "--":
--   /fsr new      a profile without options: at 3840x2160 (and 3840x2054) Render Scale Quality and FSR 3 on before the menu
--                 is up, and never asked; at 2560x1440 both off, no box
--   /fsr old      a profile that has both rows as they were: at 4K the box by itself; Keep changes nothing and stays kept
--   /fsr use      the same, "Turn it on"
--   /fsr look     the original's look chosen by a new profile: both off, and on again with ours; Reset; the settings file
--   /fsr original the original's look: nothing by itself, no box
--   moho64ui --own ui/data --init <init.lua> --prefs <a copy> --stage frontend --no-world --size 3840x2160
--            --lua ui/tests/fsr_4k.lua --frames 1200 -- /fsr new
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local case = (GetCommandLineArg("/fsr", 1) or {})[1]
local Prefs, logic = import("/lua/user/prefs.lua"), import("/lua/options/optionslogic.lua")
local Options = import("/lua/options/options.lua")
local Notice, Advice = import("/moho64ui/lua/fsrnotice.lua"), import("/moho64ui/lua/firstadvice.lua")
local function saved() return Prefs.GetFromCurrentProfile('options') or {} end
local function two(t) return string.format("%.2f", t.remaster_upscale or -1) .. " " .. tostring(t.remaster_temporal_upscale) end
local function up() return Advice.Controls.box and not IsDestroyed(Advice.Controls.box) and true or false end
local function inForce() local on = moho64ui_Looks().temporalUpscale return (on == true or on == 1) and "on" or "off" end
local function profile(options)
    Prefs.SetToCurrentProfile('options', options)
    Notice.State.state = 'off'
end

ForkThread(function()
    WaitSeconds(1)
    if not Prefs.ProfilesExist() then Prefs.CreateProfile("Tester") end
    local width, height = moho64ui_WindowPixels(0)
    local large = width * height >= 7000000
    check("a 4K screen or not", Options.RemasterLargeScreen(), large)
    if case == 'new' then
        profile({})
        logic.GetCurrent()
        check("a new profile", two(saved()), large and "0.59 1" or "1.00 0")
        logic.Apply(true)
        check("in force", inForce(), large and "on" or "off")
        check("noted: not asked later", saved().remaster_fsr_told, large and 1 or nil)
        WaitSeconds(5)
        check("no box", Notice.State.state .. " " .. tostring(up()), (large and "before" or "off") .. " false")
        -- (the player switches it off again: that is his choice)
        local current = logic.GetCurrent()
        current.remaster_upscale, current.remaster_temporal_upscale = 1, 0
        logic.SetCurrent(current)
        WaitSeconds(5)
        check("switched off by the player: it stays off, no box", two(saved()) .. " " .. tostring(up()), "1.00 0 false")
        profile({ remaster_whatsnew_seen = 1 })
        logic.GetCurrent()
        check("What's new's own note is no choice", two(saved()), large and "0.59 1" or "1.00 0")
    elseif case == 'look' then
        profile({})
        logic.GetCurrent()
        local function look(level)
            local c = logic.GetCurrent()
            for key, value in Options.RemasterPresetValues(level) do c[key] = value end
            c.remaster_preset = level
            logic.SetCurrent(c)
            return two(saved()) .. " " .. inForce()
        end
        local on, off = large and "0.59 1 on" or "1.00 0 off", "1.00 0 off"
        logic.Apply(true)
        check("a new profile", two(saved()) .. " " .. inForce(), on)
        check("the original's look chosen: both off", look(0), off)
        check("High chosen: both as they were", look(3), on)
        check("the original's look again", look(0), off)
        logic.ResetToDefaults()
        check("Reset from the original's look: as a new profile", two(saved()) .. " " .. inForce(), on)
        -- (with the Options open: Apply, then OK, and what its rows say)
        local dialogs, frame = import("/lua/ui/dialogs/options.lua"), GetFrame(0)
        dialogs.CreateDialog(frame, function() end)
        WaitFrames(5)
        local set = dialogs.RemasterWorkingSet and dialogs.RemasterWorkingSet()
        check("the Options dialog's own set is there", set and true or false, true)
        if set then
            for key, value in Options.RemasterPresetValues(0) do set[key] = value end
            set.remaster_preset = 0
            logic.SetCurrent(set)
            check("Apply with the original's look: off, in the dialog's set too", two(saved()) .. " " .. two(set), "1.00 0 1.00 0")
            logic.SetCurrent(set)
            check("then OK: still off", two(saved()) .. " " .. inForce(), off)
            for key, value in Options.RemasterPresetValues(4) do set[key] = value end
            set.remaster_preset = 4
            logic.SetCurrent(set)
            check("our look again: as before", two(saved()) .. " " .. inForce(), on)
        end
        moho64ui_Key(27)
        WaitFrames(5)
        local real, Saved = moho64ui_WindowPixels, function() return tostring(saved().remaster_fsr_told) end
        look(0)
        rawset(_G, 'moho64ui_WindowPixels', function() return 1920, 1080 end)
        check("our look again while the window is small: they come back all the same", look(4), on)
        rawset(_G, 'moho64ui_WindowPixels', real)
        look(0)
        local c = logic.GetCurrent()
        c.remaster_upscale, c.remaster_temporal_upscale = 0.59, 1
        logic.SetCurrent(c)
        c = logic.GetCurrent()
        c.remaster_upscale, c.remaster_temporal_upscale = 1, 0
        logic.SetCurrent(c)
        check("both changed by hand with the original's look, and off again: they stay off with ours", look(4) .. " " .. Saved(), off .. (large and " 1" or " nil"))
        logic.ResetToDefaults()
        look(0)
        c = logic.GetCurrent()
        for key, value in Options.RemasterPresetValues(4) do c[key] = value end
        c.remaster_preset, c.remaster_upscale, c.remaster_temporal_upscale, c.remaster_fsr_told = 4, 1, 0, 3
        logic.SetCurrent(c)
        check("a settings file that says off: off with our look", two(saved()) .. " " .. Saved(), "1.00 0 1")
        logic.ResetToDefaults()
        c = logic.GetCurrent()
        c.remaster_upscale, c.remaster_temporal_upscale = 1, 0
        logic.SetCurrent(c)
        look(0)
        check("switched off by the player: it stays off with our looks again", look(4), off)
        c = logic.GetCurrent()
        c.remaster_upscale = 0.59
        logic.SetCurrent(c)
        check("a Render Scale of the player's own stays with the original's look", look(0), "0.59 0 off")
        if large then  -- (a profile of before 2026-12-29: Quality by itself)
            c = logic.GetCurrent()
            c.remaster_upscale, c.remaster_temporal_upscale = 0.67, 1
            c.remaster_fsr_told = 1
            look(4)
            logic.SetCurrent(c)
            look(4)
            check("such a screen's own then: not in the settings file", string.find((import("/moho64ui/lua/settingsfile.lua").Text(logic.GetCurrent())), "remaster_upscale", 1, true) == nil, true)
            check("Quality with FSR 3, the original's look chosen: both off", look(0), off)
            check("and back with ours, as it was", look(4), "0.67 1 on")
            c = logic.GetCurrent()
            c.remaster_upscale, c.remaster_temporal_upscale = 0.59, 0
            logic.SetCurrent(c)
            look(0)
        end
        local File = import("/moho64ui/lua/settingsfile.lua")
        check("the player's own goes with the settings file", string.find((File.Text(logic.GetCurrent())), "remaster_upscale = 0.59", 1, true) ~= nil, true)
        look(4)
        logic.ResetToDefaults()
        check("the screen's own does not", string.find((File.Text(logic.GetCurrent())), "remaster_upscale", 1, true) == nil, true)
        profile({ remaster_look = 'original', remaster_preset = 0 })
        logic.GetCurrent()
        check("an older profile with the original's look", two(saved()), "1.00 0")
    elseif case == 'original' then
        profile({ remaster_look = 'original', remaster_preset = 0, remaster_upscale = 1, remaster_temporal_upscale = 0, remaster_first_start_advice = 1 })
        WaitSeconds(5)
        check("the original's look: no box", Notice.State.state .. " " .. tostring(up()) .. " " .. two(saved()), "off false 1.00 0")
    elseif case ~= 'old' and case ~= 'use' then
        check("a case of this test", tostring(case), "one of its five")
    else
        profile({ remaster_preset = 4, remaster_upscale = 0.59, remaster_temporal_upscale = 0, remaster_first_start_advice = 1 })
        WaitSeconds(5)
        check("a Render Scale of the player's own: kept, no box", two(saved()) .. " " .. tostring(up()), "0.59 0 false")
        profile({ remaster_preset = 4, remaster_upscale = 1, remaster_temporal_upscale = 0, remaster_first_start_advice = 1 })
        logic.Apply(true)  -- (in force too, as at a start)
        -- (another screen of the menu is open, as the Options: not over it)
        local Menu = import("/lua/ui/menus/main.lua")
        Menu.MenuHide()  -- (as the Options' button does)
        WaitSeconds(5)
        check("the menu says so", Menu.RemasterMenuAway, true)
        check("no box while another screen is open", Notice.State.state .. " " .. tostring(up()), "off false")
        Menu.MenuShow()
        logic.RemasterVerifyUntil = CurrentTime() + 5
        WaitSeconds(3)
        check("nor while a new resolution is asked about", Notice.State.state .. " " .. tostring(up()), "off false")
        WaitSeconds(6)
        check("both as they were: the box by itself", Notice.State.state .. " " .. tostring(up()), large and "asking true" or "off false")
        check("nothing changed without a click", two(saved()), "1.00 0")
        local box = Advice.Controls.box
        if large and box and not GetCommandLineArg("/pic", 0) then
            local wide = 0
            for _, t in box.texts do wide = math.max(wide, t.Width()) end
            check("every line inside the box", wide <= box.content.Width(), true)
            local button = case == 'use' and box.use or box.keep
            local x, y = button.Left() + button.Width() / 2, button.Top() + button.Height() / 2
            moho64ui_MouseMove(x, y)
            moho64ui_MouseButton("Left", true, x, y)
            moho64ui_MouseButton("Left", false, x, y)
            WaitSeconds(1)
            check("answered by the mouse", Notice.State.state .. " " .. tostring(up()), (case == 'use' and "used" or "kept") .. " false")
            check("the options", two(saved()) .. " " .. inForce(), case == 'use' and "0.59 1 on" or "1.00 0 off")
            Notice.State.state = 'off'  -- (as at the next start)
            WaitSeconds(5)
            check("never again", Notice.State.state .. " " .. tostring(up()), "before false")
        end
    end
    LOG("TEST done: " .. failed .. " failed")
end)
