-- A front-end screen opened and left up, for the lab's layout check (layout.sh: the run ends by its frames, the
-- interface is dumped with --dump-ui and read): `-- /screen mods` the mods manager, `-- /screen replays` the Replay
-- dialog, `-- /screen campaign` the campaign's operations, all as the main menu's buttons open them; `-- /screen
-- briefing` the first operation's briefing, from the operations' Select button.
--   moho64ui --own ui/data --init <init.lua> --prefs <a copy> --stage frontend --size 3840x2160 --quiet --no-world
--            --lua ui/tests/layout_front.lua --frames 600 --dump-ui --log out.log -- /screen mods
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local screen = (GetCommandLineArg("/screen", 1) or {})[1] or "mods"
ForkThread(function()
    WaitSeconds(3)
    local main = import("/lua/ui/menus/main.lua")
    local open = screen == "replays" and main.ButtonReplay or main.ButtonMod
    local UIUtil = import("/lua/ui/uiutil.lua")
    local make, choose = UIUtil.CreateButtonStd, nil
    if screen == "campaign" or screen == "briefing" then
        -- (the questions of a first visit answered: no tutorial, the timeline film seen)
        local Prefs = import("/lua/user/prefs.lua")
        Prefs.SetToCurrentProfile("MenuTutorialPrompt", true)
        Prefs.SetToCurrentProfile("ViewedTimeline", true)
        UIUtil.CreateButtonStd = function(parent, file, label, a, b, c, d, e, f)
            local button = make(parent, file, label, a, b, c, d, e, f)
            if label == "<LOC sel_campaign_0013>Select" then choose = button end
            return button
        end
        open = main.ButtonCampaign
    end
    check("the screen opens without a script error (" .. screen .. ")", pcall(open), true)
    WaitSeconds(2)
    if screen == "campaign" or screen == "briefing" then
        UIUtil.CreateButtonStd = make
        check("the campaign's operations are up", choose ~= nil, true)
        if choose and screen == "briefing" then
            check("Select opens the operation's briefing", pcall(choose.OnClick, choose), true)
            WaitSeconds(2)
        end
    end
    LOG("TEST done: " .. failed .. " failed")
end)
