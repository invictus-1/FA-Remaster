-- Our windows on the main menu of a game without FAF, one after the other: each opens, and each closes by Escape as the
-- player presses it, the game's own Escape left as it was.
--   moho64ui --files plain --stage frontend --no-world --lua ui/tests/plain_windows.lua --frames 420
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end

ForkThread(function()
    WaitSeconds(1)
    local Prefs = import('/lua/user/prefs.lua')
    if not Prefs.ProfilesExist() then Prefs.CreateProfile('Tester') end
    local uimain = import('/lua/ui/uimain.lua')
    uimain.StartFrontEndUI()
    WaitSeconds(1)
    local Escape = import('/lua/ui/dialogs/eschandler.lua')
    local before = uimain.RemasterEscapeCount()
    -- (the handler under every box: none of them may take it off)
    local under = 0
    Escape.PushEscapeHandler(function() under = under + 1 end)

    local function Box(name, open, byGame)
        local ok, box = pcall(open)
        check(name .. " opens", ok and box ~= nil and box ~= false or tostring(box), true)
        WaitSeconds(0.5)
        if not ok or not box then return end
        if byGame then Escape.HandleEsc() else box:Close() end
        WaitSeconds(0.2)
        check(name .. (byGame and " closes by Escape" or " closes"), IsDestroyed(box), true)
    end
    local whatsnew, report = import('/moho64ui/lua/whatsnew.lua'), import('/moho64ui/lua/report.lua')
    Box("What's New", whatsnew.Show, true)
    Box("What's New again", whatsnew.Show, false)
    Box("the report's question", function() report.Ask() return report.Controls.ask end, true)
    Box("the report's question again", function() report.Ask() return report.Controls.ask end, false)
    -- (a box that goes with its parent leaves no Escape behind)
    local Group = import('/lua/maui/group.lua').Group
    local parent = Group(GetFrame(0))
    import('/lua/maui/layouthelpers.lua').FillParent(parent, GetFrame(0))
    local content = Group(parent)
    import('/lua/maui/layouthelpers.lua').SetDimensions(content, 100, 100)
    import('/lua/ui/controls/popups/popup.lua').Popup(parent, content)
    parent:Destroy()
    WaitSeconds(0.2)
    local ok, why = pcall(function() import('/lua/ui/dialogs/options.lua').CreateDialog(GetFrame(0)) end)
    check("Options opens", ok or tostring(why), true)
    WaitSeconds(1)
    local palette = import('/moho64ui/lua/palette.lua')
    ok, why = pcall(function() (rawget(palette, 'Toggle') or rawget(palette, 'Open') or rawget(palette, 'Show'))() end)
    check("the command palette opens", ok or tostring(why), true)
    WaitSeconds(0.5)

    check("the menu's own Escape is as it was", uimain.RemasterEscapeCount() >= before, true)
    Escape.HandleEsc()
    check("the handler under the boxes is still there", under, 1)
    Escape.PopEscapeHandler()
    LOG("TEST done: " .. failed .. " failed")
end)
