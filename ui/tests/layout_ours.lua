-- One of our own windows left open, for a look at it and for the lab's layout check in another language: does a longer text
-- still fit? The run ends by its frames; the interface is dumped with --dump-ui and drawn with --screenshot.
--   moho64ui --own ui/data --init <init.lua> --prefs <a copy> --stage frontend --no-world --size 1920x1080 --lua ui/tests/layout_ours.lua
--            --frames 600 --dump-ui --log out.log -- /screen palette|settings|report|advice|whatsnew|keys|tip|release
--   in a game: --stage setup --session session_ai.lua --seed 7 --game-lua ui/tests/layout_ours.lua --frames 900 -- /screen photo|palette|follow
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local kScreens = {
    palette = function() import("/moho64ui/lua/palette.lua").Open() end,
    settings = function() import("/moho64ui/lua/settingsfile.lua").Choose() end,
    report = function() import("/moho64ui/lua/reportopen.lua").Choose() end,
    advice = function()
        local Advice = import("/moho64ui/lua/firstadvice.lua")
        Advice.Show({ remaster_preset = 1 }, Advice.Lines({ remaster_preset = 1 }, { remaster_preset = 4 }, 6144, false, 25), true)
    end,
    whatsnew = function() import("/moho64ui/lua/whatsnew.lua").Show() end,
    release = function()
        local Notice = import("/moho64ui/lua/releasenotice.lua")
        SetPreference(Notice.kKey, false)
        Notice.State.state = 'off'  -- (the menu's own look has found it told in the test's settings)
        if Notice.Try() ~= 'asking' then error("the word did not come: " .. Notice.State.state) end
    end,
    keys = function() import("/lua/ui/dialogs/keybindings.lua").CreateUI() end,
    photo = function() import("/moho64ui/lua/photomode.lua").Open() end,
    follow = function()  -- (on the player's commander)
        UISelectionByCategory("COMMAND", false, false, false, false)
        import("/moho64ui/lua/followcam.lua").Open()
    end,
    tip = function()  -- (the longest tip of our options, at its option)
        local Dialog = import("/lua/ui/dialogs/options.lua")
        Dialog.CreateDialog(GetFrame(0))
        local longest = false
        for _, tab in import("/lua/options/optionslogic.lua").GetOptionsData() do
            for _, item in tab.items do
                if item.key and string.find(item.key, "^remaster") and item.tip
                    and (not longest or string.len(LOC(item.tip)) > string.len(LOC(longest.tip))) then longest = item end
            end
        end
        local at = Dialog.RemasterOptionsTabButtons(GetFrame(0))[1]
        import("/lua/ui/game/tooltip.lua").CreateMouseoverDisplay(at, { text = longest.title, body = longest.tip }, 0, true)
    end,
}
ForkThread(function()
    local screen = (GetCommandLineArg("/screen", 1) or {})[1]
    WaitSeconds(2)
    check("a window of ours is named: " .. tostring(screen), kScreens[screen] ~= nil, true)
    local opened, why = pcall(kScreens[screen])
    check("and it opens", opened and "yes" or why, "yes")
    LOG("TEST done: " .. failed .. " failed")
end)
