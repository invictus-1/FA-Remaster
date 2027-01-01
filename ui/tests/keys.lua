-- Keyboard, checked from the script side: where key events go, who hears of a focus change, and
-- typing, selecting and deleting in an edit field. The host's debugging functions stand in for
-- the keyboard and the mouse. The clipboard keys are left out: a test must not touch the clipboard.
--   moho64ui --init <init.lua> --stage setup --size 1920x1080 --lua ui/tests/keys.lua --frames 2 --log out.log
-- Every check logs "TEST ok ..." or "TEST FAIL ..."; the last line is "TEST done: <n> failed".
local Group = import("/lua/maui/group.lua").Group
local Edit = import("/lua/maui/edit.lua").Edit

local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end

local BACK, ENTER, ESC, DEL, END, HOME, LEFT, UP, RIGHT = 8, 13, 27, 127, 314, 315, 316, 317, 318
local root = GetFrame(0)

-- key events go to the control with the keyboard focus only
local parent = Group(root, "keyparent")
parent.Left:Set(0) parent.Top:Set(0) parent.Width:Set(50) parent.Height:Set(50)
local child = Group(parent, "keychild")
child.Left:Set(0) child.Top:Set(0) child.Width:Set(50) child.Height:Set(50)
local seen, handle = {}, false
child.HandleEvent = function(self, event)
    table.insert(seen, event.Type .. event.KeyCode .. (event.Modifiers.Shift and "s" or ""))
    return handle
end
parent.HandleEvent = function(self, event) table.insert(seen, "parent") return true end
check("a key with no focus and no input capture is no error", pcall(moho64ui_Key, "a"), true)
child:AcquireKeyboardFocus(true)
check("AcquireKeyboardFocus gives the focus", child:GetCurrentFocusControl() == child, true)
moho64ui_Key("a")
check("key down, then the character when the key down was not handled, then key up; the parent hears none",
    table.concat(seen, " "), "KeyDown65 Char97 KeyUp65")
seen, handle = {}, true
moho64ui_Key("b", "Shift")
check("a handled key down gets no character", table.concat(seen, " "), "KeyDown66s KeyUp66s")
seen, handle = {}, false
moho64ui_Key(LEFT)
check("a key without a character has its key code in all three", table.concat(seen, " "), "KeyDown316 Char316 KeyUp316")

-- who hears of a focus change: the control that had the focus
local heard = {}
child.OnKeyboardFocusChange = function(self) table.insert(heard, "child") end
child.OnLoseKeyboardFocus = function(self) table.insert(heard, "child lost") end
local edit = Edit(root, "keyedit")
edit:SetFont("Arial", 14)
edit.Left:Set(100) edit.Top:Set(100) edit.Width:Set(400) edit.Height:Set(24)
edit.OnKeyboardFocusChange = function(self) table.insert(heard, "edit") end
edit.OnLoseKeyboardFocus = function(self) table.insert(heard, "edit lost") end
check("an edit field shows no caret before it has the focus", edit:IsCaretVisible(), false)
edit:AcquireFocus()
check("the control that had the focus hears OnKeyboardFocusChange, the new one nothing", table.concat(heard, " "), "child")
check("the edit field has the focus and shows its caret", tostring(edit:GetCurrentFocusControl() == edit) .. tostring(edit:IsCaretVisible()), "truetrue")

-- typing
local changes = {}
edit.OnTextChanged = function(self, newText, oldText) table.insert(changes, oldText .. ">" .. newText) end
moho64ui_Type("hello")
check("typed text", edit:GetText() .. edit:GetCaretPosition(), "hello5")
check("OnTextChanged(new, old) for every character", table.concat(changes, " "), ">h h>he he>hel hel>hell hell>hello")
moho64ui_Key(LEFT) moho64ui_Key(LEFT)
moho64ui_Type("X")
check("a character goes in at the caret", edit:GetText() .. edit:GetCaretPosition(), "helXlo4")
moho64ui_Key(HOME) moho64ui_Key(DEL)
check("Home, then Delete takes the character after the caret", edit:GetText() .. edit:GetCaretPosition(), "elXlo0")
moho64ui_Key(END) moho64ui_Key(BACK)
check("End, then Backspace takes the character before the caret", edit:GetText() .. edit:GetCaretPosition(), "elXl4")
changes = {}
moho64ui_Key(HOME) moho64ui_Key(BACK)
check("Backspace at the start changes nothing but still reports", edit:GetText() .. " " .. table.concat(changes, " "), "elXl elXl>elXl")
moho64ui_Key(RIGHT) moho64ui_Key(RIGHT) moho64ui_Key(RIGHT) moho64ui_Key(RIGHT) moho64ui_Key(RIGHT)
check("Right stops at the end", edit:GetCaretPosition(), 4)

-- selecting with Shift
local function state() return string.gsub(moho64ui_Describe(edit), "^.- caret ", "caret ") end
moho64ui_Key(LEFT, "Shift") moho64ui_Key(LEFT, "Shift")
check("Shift+Left selects back from the caret", (state()), "caret 2 selection 2..4")
moho64ui_Key(RIGHT, "Shift")
check("Shift+Right takes the caret's end of the selection back", (state()), "caret 3 selection 3..4")
moho64ui_Key(RIGHT, "Shift")
check("a selection that shrinks to nothing is gone", (state()), "caret 4")
moho64ui_Key(HOME, "Shift")
check("Shift+Home selects to the start", (state()), "caret 0 selection 0..4")
changes = {}
moho64ui_Type("Z")
check("a typed character takes the selection's place", edit:GetText() .. edit:GetCaretPosition(), "Z1")
check("the script hears of the removal and of the character", table.concat(changes, " "), "elXl> >Z")
moho64ui_Key(LEFT, "Shift")
changes = {}
moho64ui_Key(BACK)
check("Backspace removes the selection", edit:GetText() .. " " .. table.getn(changes), " 2")

-- words
edit:SetText("one two  three")
moho64ui_Key(LEFT, "Ctrl")
check("Ctrl+Left goes to the start of the word", edit:GetCaretPosition(), 9)
moho64ui_Key(LEFT, "Ctrl")
check("and from there to the start of the word before", edit:GetCaretPosition(), 4)
moho64ui_Key(RIGHT, "Ctrl")
check("Ctrl+Right goes to the start of the next word", edit:GetCaretPosition(), 9)
moho64ui_Key(LEFT, "Ctrl Shift")
check("Ctrl+Shift+Left selects the word before", (state()), "caret 4 selection 4..9")
moho64ui_Key(RIGHT)
check("an arrow key alone drops the selection", (state()), "caret 5")
moho64ui_Key(END)
changes = {}
moho64ui_Key(BACK, "Ctrl")
check("Ctrl+Backspace removes the word before the caret, without OnTextChanged", edit:GetText() .. "|" .. table.getn(changes), "one two  |0")
moho64ui_Key(HOME)
moho64ui_Key(DEL, "Ctrl")
check("Ctrl+Delete removes up to the next word", edit:GetText(), "two  ")

-- the maximum length
edit:SetText("")
edit:SetMaxChars(5)
moho64ui_Type("abcdefgh")
check("typing stops at the maximum length", edit:GetText(), "abcde")
edit:SetMaxChars(1024)

-- the script's say in keys
local calls = {}
edit.OnCharPressed = function(self, code) table.insert(calls, "char" .. code) return code == 113 end  -- swallow "q"
edit.OnNonTextKeyPressed = function(self, code, event) table.insert(calls, "key" .. code .. event.Type .. event.KeyCode) end
moho64ui_Type("qa")
moho64ui_Key(UP)
-- (the code as Windows has it, 38 for Up, as the original's 0x791ed6 converts it; the event keeps 317)
check("OnCharPressed can keep a character out; other keys go to OnNonTextKeyPressed(code, event)",
    edit:GetText() .. " " .. table.concat(calls, " "), "abcdea char113 char97 key38Char317")
edit.OnCharPressed = nil
-- (2026-12-21) a long text in a narrow field, all but its first word deleted: the rest is shown from its first
-- character, where a click at the field's left edge puts the caret (the field looked empty: its window stayed behind)
do
    local width = edit.Width()
    for _, how in { "Delete", "Ctrl+Backspace" } do
        edit.Width:Set(60)
        edit:SetText("The quick brown fox jumps over it")
        moho64ui_Key(HOME)
        if how == "Delete" then
            for i = 1, 3 do moho64ui_Key(RIGHT) end
            moho64ui_Key(END, "Shift")
            moho64ui_Key(DEL)
        else
            moho64ui_Key(END)
            for i = 1, 6 do moho64ui_Key(BACK, "Ctrl") end
        end
        local left = edit:GetText()
        moho64ui_MouseButton("Left", true, edit.Left() + 1, edit.Top() + 3)
        moho64ui_MouseButton("Left", false, edit.Left() + 1, edit.Top() + 3)
        check("what " .. how .. " leaves in a narrow field is shown from its first character", left .. " " .. edit:GetCaretPosition(),
            how == "Delete" and "The 0" or "The  0")
    end
    edit.Width:Set(width)
    edit:SetText("")
    local mine = edit.OnNonTextKeyPressed
    edit.OnNonTextKeyPressed = nil
    moho64ui_Key(128512)  -- (an emoji, as the window hands it on: one character)
    check("a character past 65535 is one character of four bytes", string.len(edit:GetText()) .. " " .. STR_Utf8Len(edit:GetText()), "4 1")
    edit.OnNonTextKeyPressed = mine
    edit:SetText("abcdea")
    calls = {}
end
edit.OnEnterPressed = function(self, text) table.insert(calls, "enter " .. text) return true end
calls = {}
moho64ui_Key(ENTER)
check("OnEnterPressed(text) returning true keeps the text", edit:GetText() .. " " .. table.concat(calls, " "), "abcdea enter abcdea")
edit.OnEnterPressed = function(self, text) end
moho64ui_Key(ENTER)
check("otherwise Enter clears the field", edit:GetText(), "")
moho64ui_Type("xy")
edit.OnEscPressed = function(self, text) table.insert(calls, "esc " .. text) return false end
calls = {}
moho64ui_Key(ESC)
check("Escape clears a field with text", edit:GetText() .. "|" .. table.concat(calls, " ") .. "|" .. tostring(edit:GetCurrentFocusControl() == edit), "|esc xy|true")
heard = {}
moho64ui_Key(ESC)
check("Escape in an empty field gives the focus up", tostring(edit:GetCurrentFocusControl()) .. tostring(edit:IsCaretVisible()) .. " " .. table.concat(heard, " "), "nilfalse edit")

-- the mouse in an edit field
edit:SetText("alpha beta gamma")
local function x(chars) return 100 + edit:GetStringAdvance(string.sub("alpha beta gamma", 1, chars)) + 1 end
moho64ui_MouseButton("Left", true, x(7), 110)
check("a click gives the focus, shows the caret and puts it at the click",
    tostring(edit:GetCurrentFocusControl() == edit) .. tostring(edit:IsCaretVisible()) .. edit:GetCaretPosition(), "truetrue7")
moho64ui_MouseMove(x(12), 110)
check("dragging selects from the click to the cursor", (state()), "caret 12 selection 7..12")
moho64ui_MouseMove(x(2), 110)
check("also backwards", (state()), "caret 2 selection 2..7")
moho64ui_MouseButton("Left", false, x(2), 110)
check("the selection stays when the button is let go", (state()), "caret 2 selection 2..7")
moho64ui_MouseButton("Left", true, x(3), 110)
moho64ui_MouseButton("Left", false, x(3), 110)
check("a click without dragging drops it", (state()), "caret 3")

-- text wider than the field: the window follows the caret
edit.Width:Set(60)
edit:SetText("0123456789012345678901234567890123456789")
local from = tonumber((string.gsub(moho64ui_Describe(edit), "^.- from (%d+).*$", "%1")))
check("after SetText the window shows the text's end", from ~= nil and from > 20, true)
moho64ui_Key(HOME)
check("Home brings the window back to the start", string.find(moho64ui_Describe(edit), " from ") == nil, true)
moho64ui_Key(END)
check("End moves it to the end again", string.find(moho64ui_Describe(edit), " from " .. tostring(from), 1, true) ~= nil, true)

-- a click elsewhere
heard = {}
moho64ui_MouseButton("Left", true, 10, 10)
moho64ui_MouseButton("Left", false, 10, 10)
check("a press on another control: the edit field gives the focus up and hears both callbacks",
    tostring(edit:GetCurrentFocusControl()) .. " " .. table.concat(heard, " "), "nil edit edit lost")

-- the caret's alpha cycles while frames pass (looked at through the frame update only: no error)
check("frame updates are on for an edit field", edit:NeedsFrameUpdate(), true)

-- key maps: bindings from key names to console commands
check("the game's default bindings are loaded at start", moho64ui_KeyMapAction("Esc") ~= nil or moho64ui_KeyMapAction("F1") ~= nil
    or moho64ui_KeyMapAction("Enter") ~= nil, true)
IN_ClearKeyMap()
check("IN_ClearKeyMap unbinds every key", tostring(moho64ui_KeyMapAction("F1")) .. tostring(moho64ui_KeyMapAction("Enter")), "nilnil")
rawset(_G, "keyRan", {})
IN_AddKeyMapTable({
    ["F5"] = {action = "UI_Lua table.insert(keyRan, 'f5' .. tostring(IsKeyDown('F5')))"},
    ["Ctrl-Shift-K"] = {action = "ui_lua table.insert(keyRan, 'csk')", keyRepeat = true},
    ["NoSuchKey"] = {action = "UI_Lua table.insert(keyRan, 'never')"},
})
check("a binding is found by its key name with modifiers in any order", moho64ui_KeyMapAction("Shift-Ctrl-K"), "ui_lua table.insert(keyRan, 'csk')")
moho64ui_Key(346)  -- F5
check("a bound key runs its action as a console command; the key counts as down meanwhile", table.concat(keyRan, " "), "f5true")
check("and as up afterwards", IsKeyDown("F5"), false)
moho64ui_Key("k", "Ctrl Shift")
moho64ui_Key("k")
moho64ui_Key("k", "Ctrl")
check("modifiers are part of the binding", table.concat(keyRan, " "), "f5true csk")
child:AcquireKeyboardFocus(true)
moho64ui_Key(346)
check("no binding runs while a control has the keyboard focus", table.getn(keyRan), 2)
child:AbandonKeyboardFocus()
IN_RemoveKeyMapTable({["F5"] = {action = ""}})
moho64ui_Key(346)
moho64ui_Key("k", "Shift Ctrl")
check("IN_RemoveKeyMapTable unbinds the table's keys", table.concat(keyRan, " "), "f5true csk csk")
ConExecute("UI_Lua table.insert(keyRan, 'console')")
check("ConExecute runs a console command", keyRan[4], "console")
-- mouse buttons 4 and 5 (ours, Chris 2026-11-13): keys with Windows' codes 5 and 6, which the game's own key names
-- call XButton1 and XButton2, so a binding can name them (the window sends them so: app/window.cpp)
IN_AddKeyMapTable({
    ["XButton1"] = {action = "UI_Lua table.insert(keyRan, 'x1')"},
    ["Ctrl-XButton2"] = {action = "UI_Lua table.insert(keyRan, 'cx2')"},
})
moho64ui_Key(5, "", "", 5)
moho64ui_Key(6, "Ctrl", "", 6)
moho64ui_Key(6, "", "", 6)
check("mouse buttons 4 and 5 are keys a binding can name", tostring(keyRan[5]) .. " " .. tostring(keyRan[6]) .. " " .. tostring(keyRan[7]), "x1 cx2 nil")
IN_RemoveKeyMapTable({["XButton1"] = {action = ""}, ["Ctrl-XButton2"] = {action = ""}})
check("an unknown console command is no error", pcall(ConExecute, "no_such_command 1 2"), true)
check("key codes: Windows to the engine's", KeycodeMSWToMaui(35) .. " " .. KeycodeMSWToMaui(46) .. " " .. KeycodeMSWToMaui(112) .. " " .. KeycodeMSWToMaui(65), "314 127 342 0")
check("key codes: the engine's to Windows", KeycodeMauiToMSW(314) .. " " .. KeycodeMauiToMSW(127) .. " " .. KeycodeMauiToMSW(342) .. " " .. KeycodeMauiToMSW(65), "35 46 112 65")
rawset(_G, "keyRan", nil)

-- ConTextMatches (FA exe 0x83db10): the console's names that begin with the text, the case not
-- counting, in the order of the original's registry ('_' before letters); none for no text
local function names(t)
    local out = {}
    for _, n in t do table.insert(out, n) end
    return table.concat(out, " ")
end
check("ConTextMatches: the names that begin so", names(ConTextMatches("wld_g")), "WLD_GameSpeed")
check("the case not counting, in the registry's order", names(ConTextMatches("UI_SELECT")),
    "UI_SelectAnything UI_SelectByCategory ui_SelectionSetNamesColor ui_SelectTolerance")
local ai = ConTextMatches("ai")
check("'_' comes before letters: the ai_ names, then Air...", ai[table.getn(ai)], "AirLookAheadMult")
check("no text, no names", table.getn(ConTextMatches("")), 0)
check("our own commands are among them", names(ConTextMatches("remaster_s")), "remaster_scorch remaster_sea_sparkle remaster_season remaster_sera_build remaster_shallow_light remaster_sharpen remaster_shield_bend remaster_ship_motion remaster_ship_waves remaster_shore_soak remaster_snow_bake remaster_snow_tracks remaster_soft_shadows remaster_sounds remaster_stats remaster_stealth_veil remaster_step remaster_storm_clouds")
check("the cinematic camera's, Colour Vision's, the glow colour's, the lens's, the palette's, the photo's, the photo mode's and Low Latency's too", names(ConTextMatches("remaster_c")) .. " " .. names(ConTextMatches("remaster_l")) .. " " ..
    names(ConTextMatches("remaster_p")), "remaster_cinecam remaster_clear_streams remaster_clear_water remaster_cloak_look remaster_cloud_layout remaster_color_vision remaster_contrail_vapour remaster_lamp_colour remaster_land_mirror remaster_legacy_campaign remaster_legacy_maps remaster_lens remaster_light_prototype remaster_look remaster_low_latency remaster_palette remaster_photo remaster_photo_look remaster_photo_mode remaster_place_echo")
check("the time of day's (2026-12-29)", names(ConTextMatches("timeofday")), "timeofday timeofday_auto timeofday_dawn timeofday_day timeofday_dusk timeofday_night")
check("the weather's (2026-12-29)", names(ConTextMatches("weather")), "weather weather_auto weather_clear weather_cloudy weather_fair weather_fog weather_overcast weather_rain weather_showers weather_snow weather_storm")
check("the head lamps' two (2026-12-29)", names(ConTextMatches("remaster_he")), "remaster_head_lamp_brightness remaster_head_lamp_colour")
check("Reload Bars' (2026-12-27)", names(ConTextMatches("remaster_rel")), "remaster_reload_bars")
check("Texture Streaming's (2026-12-18)", names(ConTextMatches("remaster_t")), "remaster_temporal_upscale remaster_texture_streaming remaster_timeline remaster_tracers")
check("one argument, no more", pcall(ConTextMatches), false)

parent:Destroy()
edit:Destroy()
LOG("TEST done: " .. failed .. " failed")
