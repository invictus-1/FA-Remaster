-- The main menu's message when something other than the player's graphics card draws the picture (/moho64ui/lua/cardnotice.lua,
-- called by the menu's hook; Chris, 2026-12-24). What the renderer says is made up by MOHO64UI_CARD_CONCERN. Four starts on one
-- profile, `-- /turn <n>`: 1 the message comes by itself, OK, and does not come again in this run; 2 it comes again, Escape closes
-- it, the same; then "Don't show again" (its answer asked for directly); 3 it stays away; 4 (another card named) it comes again.
-- 5: nothing to say, no message.
--   MOHO64UI_CARD_CONCERN="2|Built-in|My Card" moho64ui --own ui/data --init <init.lua> --prefs <a copy> --stage frontend --no-world
--     --lua ui/tests/cardnotice.lua --frames 600 -- /turn 1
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
local pic = GetCommandLineArg("/pic", 0) and true or false
local Notice = import("/moho64ui/lua/cardnotice.lua")
local Advice = import("/moho64ui/lua/firstadvice.lua")
local ESC = 27
local function up() return Advice.Controls.box and not IsDestroyed(Advice.Controls.box) and true or false end

ForkThread(function()
    WaitSeconds(6)
    local kind, taken, passed = moho64ui_CardConcern()
    if turn == 5 then
        check("nothing to say", kind, nil)
        check("no message", Notice.State.state .. " " .. tostring(up()), "off false")
    elseif turn == 3 then
        check("chosen not to see it again: no message", Notice.State.state .. " " .. tostring(up()), "before false")
    else
        check("the message is up by itself", Notice.State.state .. " " .. tostring(up()), "asking true")
        local text = table.concat(Notice.State.lines, " ")
        check("it names what draws the picture", string.find(text, taken, 1, true) and true or false, true)
        check("and the card", passed == "" or string.find(text, passed, 1, true) and true or false, true)
        local box = Advice.Controls.box
        if box and not pic then
            local wide = 0
            for _, t in box.texts do wide = math.max(wide, t.Width()) end
            check("every line inside the box", wide <= box.content.Width(), true)
            check("two buttons side by side", box.use.Right() <= box.keep.Left(), true)
            check("their words inside", box.use.label.Width() < box.use.Width() and box.keep.label.Width() < box.keep.Width(), true)
            if turn == 1 then box.use.OnClick(box.use)
            elseif turn == 2 then moho64ui_Key(ESC)
            else box.keep.OnClick(box.keep) end
            WaitSeconds(5)
            check("answered, and the message stays away in this run", Notice.State.state ~= 'asking', true)
            if turn == 2 then
                check("Escape: not for good", Notice.State.state, "told")
                Notice.State.state = 'off'
                Advice.Controls.box = false
                Notice.Try()
                check("asked again: it comes", up(), true)
                if up() then Advice.Controls.box.keep.OnClick(Advice.Controls.box.keep) end
                check("Don't show again", Notice.State.state, "never")
                check("kept", GetPreference('remaster_card_told'), kind .. "|" .. taken .. "|" .. passed)
            elseif turn == 1 then
                check("OK: not for good", Notice.State.state .. " " .. tostring(GetPreference('remaster_card_told')), "told nil")
            end
        end
    end
    LOG("TEST done: " .. failed .. " failed")
    if not pic then ExitApplication() end
end)
