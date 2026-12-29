-- The first release's word on the main menu, in red, once and never again (/moho64ui/lua/releasenotice.lua; Chris, 2026-12-29).
-- Starts on one profile that has not seen it, `-- /turn <n>`: 1 it comes by itself, before the other boxes, inside the window; the
-- click (`/by ok|escape|beside`) closes it and is kept; 2 a later start: it does not come; `/by report|news`: it waits while the player has opened
-- the report's question or What's new, and comes when that is closed.
--   moho64ui --own ui/data --init <init.lua> --prefs <a copy without remaster_first_release_told> --stage frontend --no-world
--            --lua ui/tests/releasenotice.lua --frames 900 -- /turn 1 /by ok
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local turn = tonumber((GetCommandLineArg("/turn", 1) or {})[1] or 1)
local by = (GetCommandLineArg("/by", 1) or {})[1] or "ok"
local pic = GetCommandLineArg("/pic", 0) and true or false
local Notice = import("/moho64ui/lua/releasenotice.lua")
local Advice = import("/moho64ui/lua/firstadvice.lua")
local function up() return Advice.Controls.box and not IsDestroyed(Advice.Controls.box) and true or false end

ForkThread(function()
    if turn == 1 and (by == "report" or by == "news") then
        WaitSeconds(0.5)
        local Report, News = import("/moho64ui/lua/report.lua"), import("/moho64ui/lua/whatsnew.lua")
        if by == "report" then Report.Ask() else News.Show() end
        WaitFrames(15)
        local opened = by == "report" and Report.Controls.ask or by == "news" and News.Controls.box
        check("the player's own box is up first", opened and not IsDestroyed(opened) and true or false, true)
        WaitSeconds(5)
        check("the word waits for it (" .. by .. ")", Notice.State.state, "off")
        if by == "report" then opened:OnEscapePressed() else opened:Close() end
    end
    WaitSeconds(6)
    if turn == 2 then
        check("seen before: it does not come", Notice.State.state, "before")
        check("and it is still kept", GetPreference(Notice.kKey), true)
    else
        check("it is up by itself", Notice.State.state .. " " .. tostring(up()), "asking true")
        local box = Advice.Controls.box
        if box then
            LOG("TEST note " .. LOC(box.texts[1]:GetText()) .. " | " .. table.concat(Notice.State.lines, " | "))
            check("the card's message and the recommendation wait", import("/moho64ui/lua/cardnotice.lua").State.state .. " " .. tostring(Advice.State.state ~= 'asking'), "off true")
            check("not kept before the click", GetPreference(Notice.kKey) and true or false, false)
            local wide, low = 0, 0
            for _, t in box.texts do
                wide = math.max(wide, t.Width())
                low = math.max(low, t.Bottom())
            end
            check("every line inside the box", wide <= box.content.Width(), true)
            check("the text ends above the button", low <= box.use.Top() + 12, true)
            local frame = GetFrame(0)
            check("the box inside the window", box.content.Left() >= 0 and box.content.Right() <= frame.Right() and box.content.Top() >= 0 and box.content.Bottom() <= frame.Bottom(), true)
            check("one button", box.keep or box.other, false)
            if pic then return end
            if by ~= "escape" and by ~= "beside" then box.use.OnClick(box.use)
            elseif by == "escape" then box:OnEscapePressed()
            else box:Close() end
            WaitFrames(3)
            check("one click closes it (" .. by .. ")", Notice.State.state .. " " .. tostring(Advice.Controls.box == box), "told false")
            check("and it is kept", GetPreference(Notice.kKey), true)
            WaitSeconds(5)
            check("it does not come again in this run", Notice.State.state, "told")
            Notice.State.state = 'off'  -- (as the menu's Lua is after a game)
            Notice.Try()
            check("nor after a game", Notice.State.state, "before")
        end
    end
    LOG("TEST done: " .. failed .. " failed")
    if not pic then ExitApplication() end
end)
