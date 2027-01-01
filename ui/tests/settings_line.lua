-- The line shown while changed graphics settings are made ready in a match (/moho64ui/lua/settingsline.lua): nothing under
-- 0.3 s, then the line, fading in, over the open Options and without taking a click; gone with the hold.
--   moho64ui --no-world --stage setup --session <a match> --game-lua ui/tests/settings_line.lua
-- With "/real" (a run with a WINDOW, the only kind whose picture is held): the preset really changed from Low to Ultra, and what was said meanwhile.
local failed, ok = 0, 0
local function check(name, got, want)
    if got == want then ok = ok + 1 LOG("ok   " .. name) else failed = failed + 1 LOG("FAIL " .. name .. ": " .. tostring(got) .. ", expected " .. tostring(want)) end
end
ForkThread(function()
    WaitSeconds(2)
    local line = import("/moho64ui/lua/settingsline.lua")
    local S = line.State
    check("the program has the function", rawget(_G, 'moho64ui_SettingsHeld') ~= nil, true)
    check("no hold, no line", line.Held() .. S.text, "0")
    if GetCommandLineArg("/real", 0) then
        local options = import('/lua/options/options.lua')
        local function Preset(number)  -- (every look the preset names, as the options give them)
            for key, value in options.RemasterPresetValues(number) do
                for _, tab in options.options do
                    for _, item in tab.items do
                        if item.key == key and item.set then item.set(key, value, false) end
                    end
                end
            end
        end
        Preset(1)
        WaitSeconds(6)
        local t, most, said, second = moho64ui_WallSeconds(), 0, "", ""
        Preset(4)
        repeat
            WaitFrames(1)
            moho64ui_PixelAt(640, 360)  -- (a run without a window draws its world only for who asks)
            most = math.max(most, line.Held())
            if S.text ~= "" then said, second = S.text, S.second end
        until moho64ui_WallSeconds() - t > 8 and line.Held() == 0
        LOG(string.format("held %.2f s, said \"%s\" / \"%s\", lines made %d", most, said, second, S.shown))
        check("said exactly when it was held for longer", said ~= "", most > 0.35)
        check("and gone", S.text, "")
    else
        local held, real = 0, line.Held
        line.Held = function() return held end
        local function At(seconds) held = seconds WaitFrames(2) return S.text end
        check("held for 0.2 s: nothing", At(0.2), "")
        local dialog = import('/lua/ui/dialogs/options.lua').CreateDialog(GetFrame(0))
        check("held for 0.45 s: the line", At(0.45), LOC("Preparing the new graphics settings"))
        check("half faded in", math.floor(S.alpha * 10 + 0.5), 5)
        check("and that the game goes on", S.second, LOC("The picture stands still meanwhile, the game goes on"))
        check("whole after that", At(5) ~= "" and S.alpha, 1)
        SessionRequestPause()
        WaitSeconds(1)
        check("not said of a paused game", SessionIsPaused() and S.second, "")
        check("one line all the time", S.shown, 1)
        SessionResume()
        WaitSeconds(1)
        check("gone with the hold", At(0), "")
        check("and again at the next", At(1) ~= "" and S.shown, 2)
        At(0)
        line.Held = real
    end
    LOG("TEST done: " .. failed .. " failed (" .. ok .. " ok)")
    ExitApplication()
end)
