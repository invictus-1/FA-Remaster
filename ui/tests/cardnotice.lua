-- The main menu's message when something other than the player's graphics card draws the picture (/moho64ui/lua/cardnotice.lua,
-- called by the menu's hook; Chris, 2026-12-24). What the renderer says is made up by MOHO64UI_CARD_CONCERN. Starts on one
-- profile, `-- /turn <n>`: 1 the message comes by itself, OK, and does not come again in this run, after a game either (whose
-- menu has Lua made anew); 2 it comes again, Escape closes it, the same; 6 it comes again, "Don't show again"; 3 it stays away;
-- 4 (another card named) it comes again. 8: a second card can be used (MOHO64UI_CARDS): the message names the option, not the driver. 5: nothing to say, no message. 7: no profile yet, its dialog up: no message over it.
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
    -- (the message waits for the list of cards, three looks at most: longer where the card is busy)
    local waited = 6
    while turn ~= 5 and turn ~= 7 and Notice.State.state == 'off' and waited < 16 do
        WaitSeconds(0.5)
        waited = waited + 0.5
    end
    LOG("TEST note the message's state after " .. waited .. " s: " .. Notice.State.state)
    local kind, taken, passed = moho64ui_CardConcern()
    if turn ~= 3 and turn ~= 5 and turn ~= 7 then  -- (the message is up: said in this run)
        check("said once in a run", kind, nil)
        kind, taken, passed = 2, "Intel(R) UHD Graphics 630 (CFL GT2)", "NVIDIA GeForce RTX 3060"
        if turn == 4 then kind, taken, passed = 1, "llvmpipe (LLVM 19.1.0, 256 bits)", "" end
    end
    if turn == 5 then
        check("nothing to say", kind, nil)
        check("no message", Notice.State.state .. " " .. tostring(up()), "off false")
    elseif turn == 7 then
        check("no profile yet", Advice.ProfileUnsure(), true)
        check("something to say, and no message over the dialog", tostring(kind) .. " " .. Notice.State.state .. " " .. tostring(up()), "2 off false")
    elseif turn == 3 then
        check("chosen not to see it again: no message", Notice.State.state .. " " .. tostring(up()), "before false")
    else
        check("the message is up by itself", Notice.State.state .. " " .. tostring(up()), "asking true")
        local text = table.concat(Notice.State.lines, " ")
        check("it points to the option only where that has a card to offer", string.find(text, "Options, Remastered, Graphics Card", 1, true) and true or false, turn == 8)
        check("and else to the driver", string.find(text, "driver", 1, true) and true or false, turn ~= 8)
        check("it names what draws the picture", string.find(text, taken, 1, true) and true or false, true)
        check("and the card", passed == "" or string.find(text, passed, 1, true) and true or false, true)
        local box = Advice.Controls.box
        if box and not pic then
            local wide = 0
            for _, t in box.texts do wide = math.max(wide, t.Width()) end
            check("every line inside the box", wide <= box.content.Width(), true)
            check("two buttons side by side", box.use.Right() <= box.keep.Left(), true)
            LOG("TEST note buttons " .. box.use.Left() .. " to " .. box.use.Right() .. ", " .. box.keep.Left() .. " to " .. box.keep.Right() .. " in " .. box.content.Left() .. " to " .. box.content.Right())
            check("and inside the box", box.use.Left() >= box.content.Left() and box.keep.Right() <= box.content.Right(), true)
            check("their words inside", box.use.label.Width() < box.use.Width() and box.keep.label.Width() < box.keep.Width(), true)
            if turn == 1 then box.use.OnClick(box.use)
            elseif turn == 2 or turn == 8 then moho64ui_Key(ESC)
            else box.keep.OnClick(box.keep) end
            WaitSeconds(5)
            check("answered, and the message stays away in this run", Notice.State.state ~= 'asking', true)
            if turn == 6 or turn == 4 then
                check("Don't show again", Notice.State.state, "never")
                check("kept", GetPreference('remaster_card_told'), kind .. "|" .. taken .. "|" .. passed)
            else
                check("not for good", Notice.State.state .. " " .. tostring(GetPreference('remaster_card_told')), "told nil")
                Notice.State.state = 'off'  -- (as the menu's Lua is after a game)
                Advice.Controls.box = false
                Notice.Try()
                check("after a game: it stays away", Notice.State.state .. " " .. tostring(up()), "off false")
            end
        end
    end
    LOG("TEST done: " .. failed .. " failed")
    if not pic then ExitApplication() end
end)
