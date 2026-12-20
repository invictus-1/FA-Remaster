-- Day, night and weather in the campaign (ui/data/lua/campaignsky.lua; Chris, 2026-12-07). The case after "--" (/skycase):
--   default: the briefing's panel: on, the lobby's defaults; left open for a picture
--   night:   Night, Time Stands Still and Always Snow chosen, Launch; in the game the options are the chosen ones;
--            restarted: still the chosen ones
--   off:     (the same profile after) the choices are remembered; the switch off, Launch: the map's own light
--   on:      (the same profile after) the switch on again, for the next run
--   old:     a mission's replay recorded without these options (/skyreplay <file>): it starts, with the map's own light
-- The runner reads the picture's hour and weather in the log.
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function Arg(name) return (GetCommandLineArg(name, 1) or {})[1] end
local case, op = Arg("/skycase"), Arg("/skyop") or "X1CA_002"
local failedKey, restartKey = "moho64ui_test_campaign_sky", "moho64ui_test_campaign_sky_restart"
local function Finish()
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end
local function Says(o) return tostring(o.RemasterDayStart) .. " " .. tostring(o.RemasterDayLength) .. " " .. tostring(o.RemasterWeather) end

if not rawget(_G, "SessionIsActive") or not SessionIsActive() then
    ForkThread(function()
        WaitSeconds(0.5)
        if case == "old" then
            check("the old replay starts", LaunchReplaySession(Arg("/skyreplay")) and true, true)
            return
        end
        local Sky = import("/moho64ui/lua/campaignsky.lua")
        local make, panel = Sky.CreatePanel, nil
        Sky.CreatePanel = function(parent) panel = make(parent) return panel end
        local UIUtil = import("/lua/ui/uiutil.lua")
        local makeButton, launch = UIUtil.CreateButtonStd, nil
        UIUtil.CreateButtonStd = function(p, f, label, a, b, c, d, e, g)
            local button = makeButton(p, f, label, a, b, c, d, e, g)
            if label == "<LOC opbrief_0003>Launch" then launch = button end
            return button
        end
        import("/lua/ui/campaign/operationbriefing.lua").CreateUI(nil, "/maps/" .. op .. "/" .. op .. "_scenario.lua")
        UIUtil.CreateButtonStd = makeButton
        WaitFrames(5)
        check("the briefing has the panel", panel ~= nil, true)
        local function Pick(key, index)
            panel.combos[key]:SetItem(index)
            panel.combos[key]:OnClick(index)
        end
        if case == "default" then
            check("on", panel.switch:IsChecked(), true)
            check("the lobby's defaults", Says(Sky.Chosen()), "morning 20 changing")
            check("no Map's Own Light in the list", panel.combos.RemasterDayStart:GetItem(), 2)
            WaitSeconds(3)
            return Finish()
        elseif case == "night" then
            Pick("RemasterDayStart", 6)
            Pick("RemasterDayLength", 1)
            Pick("RemasterWeather", 11)
            check("chosen", Says(Sky.Chosen()), "night still snow")
        else
            check("the choices are remembered", Says(Sky.Chosen()), "night still snow")
            panel.switch:SetCheck(case ~= "off")
            check("the switch", Sky.Chosen().on, case ~= "off")
            check("the lists go off with it", panel.combos.RemasterWeather:IsDisabled(), case == "off")
            if case == "on" then
                import('/lua/user/prefs.lua').SetOption('remaster_path_work', 'fast')  -- (for the replay of the case "old")
                return Finish()
            end
        end
        -- (Options > Gameplay's "Big Groups in New Games", written by the launch: ui/app/game_session.cpp LaunchSinglePlayer)
        -- ("night" leaves it at its default, set off together; the others choose the original's way)
        if case == "night" then check("big groups: the default, which the start stored", GetOptions('remaster_path_work'), 'fast')
        else import('/lua/user/prefs.lua').SetOption('remaster_path_work', 'original') end
        WaitSeconds(0.5)
        SetPreference(failedKey, failed)
        launch.OnClick(launch)
    end)
else
    ForkThread(function()
        if case == "old" then
            check("a replay without the options", Says(SessionGetScenarioInfo().Options), "nil nil nil")
            check("big groups set off together is chosen for new games", GetOptions('remaster_path_work'), 'fast')
            check("and not added to a replay made without it", SessionGetScenarioInfo().Options.RemasterPathWork, nil)
            WaitSeconds(4)
            return Finish()
        end
        failed = GetPreference(failedKey) or 0
        local again = GetPreference(restartKey)
        check("the game's options" .. (again and " after a restart" or ""), Says(SessionGetScenarioInfo().Options),
            case == "off" and "map still snow" or "night still snow")
        check("big groups" .. (again and " after a restart" or ""), SessionGetScenarioInfo().Options.RemasterPathWork,
            case == "night" and 'fast' or nil)
        WaitSeconds(4)
        if case == "night" and not again then
            SetPreference(failedKey, failed)
            SetPreference(restartKey, true)
            import('/lua/user/prefs.lua').SetOption('remaster_path_work', 'original')  -- (the restart keeps the game's own)
            return RestartSession()
        end
        SetPreference(restartKey, nil)
        SetPreference(failedKey, nil)
        Finish()
    end)
end
