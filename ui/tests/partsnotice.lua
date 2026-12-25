-- The main menu's message when files of the installed parts are gone (/moho64ui/lua/partsnotice.lua, called by the menu's hook;
-- 2026-12-25). What the program found is made up by MOHO64UI_PARTS_FAULT, or real in an installed copy.
-- Starts on one profile, `-- /turn <n>`: 1 the message comes by itself, OK, and does not come again in this run; 2 it comes again,
-- "Don't show again"; 3 it stays away; 4 (something else wrong) it comes again; 5 nothing to say, no message.
--   MOHO64UI_PARTS_FAULT="2|UEF units, Ground and effects|12" moho64ui --own ui/data --init <init.lua> --prefs <a copy>
--     --stage frontend --no-world --lua ui/tests/partsnotice.lua --frames 900 -- /turn 1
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
local want = (GetCommandLineArg("/kind", 1) or {})[1] or "2"
local part = (GetCommandLineArg("/part", 1) or {})[1]
local count = (GetCommandLineArg("/count", 1) or {})[1]
local pic = GetCommandLineArg("/pic", 0) and true or false
local Notice = import("/moho64ui/lua/partsnotice.lua")
local Advice = import("/moho64ui/lua/firstadvice.lua")
local function up() return Advice.Controls.box and not IsDestroyed(Advice.Controls.box) and true or false end

ForkThread(function()
    WaitSeconds(6)
    if turn == 5 then
        check("nothing to say", moho64ui_PartsFault(), nil)
        check("no message", Notice.State.state .. " " .. tostring(up()), "off false")
    elseif turn == 3 then
        check("chosen not to see it again: no message", Notice.State.state .. " " .. tostring(up()), "before false")
    else
        check("said once in a run", moho64ui_PartsFault(), nil)
        check("the message is up by itself", Notice.State.state .. " " .. tostring(up()), "asking true")
        local text = table.concat(Notice.State.lines, " ")
        LOG("TEST note " .. text)
        check("it says where to put it right", string.find(text, want == "1" and "choose Parts" or want == "3" and (string.find(part or "", ".scd", 1, true) and "Verify integrity" or "Let FAF repair") or "Check the files", 1, true) and true or string.find(text, "get-art.sh", 1, true) and true or false, true)
        if part then check("it names the part", string.find(text, string.gsub(part, "_", " "), 1, true) and true or false, true) end
        if count then check("and how many files", string.find(text, count, 1, true) and true or false, true) end
        local box = Advice.Controls.box
        if box and not pic then
            local wide = 0
            for _, t in box.texts do wide = math.max(wide, t.Width()) end
            check("every line inside the box", wide <= box.content.Width(), true)
            check("two buttons side by side", box.use.Right() <= box.keep.Left(), true)
            if turn == 1 then box.use.OnClick(box.use) else box.keep.OnClick(box.keep) end
            WaitSeconds(5)
            if turn == 1 then
                check("not for good", Notice.State.state .. " " .. tostring(GetPreference(want == '3' and 'remaster_parts_told_game' or 'remaster_parts_told')), "told nil")
                Notice.State.state = 'off'  -- (as the menu's Lua is after a game)
                Advice.Controls.box = false
                Notice.Try()
                check("after a game: it stays away", Notice.State.state .. " " .. tostring(up()), "off false")
            else
                check("Don't show again", Notice.State.state, "never")
                check("kept", string.sub(GetPreference(want == '3' and 'remaster_parts_told_game' or 'remaster_parts_told') or "", 1, 2), want .. "|")
            end
        end
    end
    LOG("TEST done: " .. failed .. " failed")
    if not pic then ExitApplication() end
end)
