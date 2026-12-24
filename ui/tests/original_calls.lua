-- What the original's program does by itself and ours did not (READ 2026-12-24, after an outside report that the console
-- does not open): a key without an action opens the console (the one left of the 1, uimain.ToggleConsole) or, Enter, the
-- chat (chat.ActivateChat); the close button asks (uimain.ShowEscapeDialog); the end of the game is said
-- (uimain.NoteGameOver). A launched game with cheats (session_ai_cheats.lua), with FAF and with --files plain; --frames 9000.
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local TILDE, ENTER = 192, 13
local function focus() return GetFrame(0):GetCurrentFocusControl() end
-- a press as a keyboard makes it: the key, then its character when nobody took the key, then the key's release
local function press(code, windowsKey, mods) moho64ui_Key(code, mods or "", "", windowsKey) WaitSeconds(0.2) end
local function shown(control) return control and not IsDestroyed(control) and not control:IsHidden() or false end

ForkThread(function()
    WaitSeconds(6)
    local main = import("/lua/ui/uimain.lua")
    local console
    local make = import("/lua/ui/dialogs/console.lua")
    local create = make.CreateDialog
    make.CreateDialog = function() console = create() return console end

    check("no key's focus at first", focus(), nil)
    local chat = import("/lua/ui/game/chat.lua")
    local asked
    local activate = chat.ActivateChat
    chat.ActivateChat = function(modifiers) asked = modifiers return activate(modifiers) end
    press(96, TILDE)
    check("the console's key opens the console", shown(console), true)
    local line = focus()
    check("its line has the keyboard", line and true or false, true)
    check("and is empty: the key itself is not typed", line and line:GetText(), "")
    press(string.byte("a"), 65)
    check("a letter is typed there", line and line:GetText(), "a")
    press(ENTER, ENTER)
    check("Enter there is the line's, not the chat's", shown(console) and asked == nil, true)
    press(96, TILDE)
    check("the same key closes it", shown(console), false)
    check("and the keyboard is free", focus(), nil)
    press(96, TILDE)
    check("and opens it again", shown(console), true)
    press(96, TILDE)
    check("and closes it", shown(console), false)
    press(126, TILDE, "Shift")
    check("with Shift too, as in the original", shown(console), true)
    press(96, TILDE)

    press(ENTER, ENTER)
    check("Enter opens the chat", asked and true or false, true)
    check("without modifiers", asked and tostring(asked.Shift) .. tostring(asked.Ctrl) .. tostring(asked.Alt), "falsefalsefalse")
    line = focus()
    check("whose line has the keyboard", line and true or false, true)
    check("and is empty", line and line:GetText(), "")
    asked = nil
    press(string.byte("h"), 72)
    press(string.byte("i"), 73)
    check("a word is typed", line and line:GetText(), "hi")
    press(ENTER, ENTER)
    check("Enter there sends it and opens nothing anew", asked, nil)
    if focus() then press(ENTER, ENTER) end  -- (the chat stays for the next word: Enter on its empty line closes it)
    check("Enter on the empty line closes the chat", focus(), nil)
    press(ENTER, ENTER, "Shift")
    check("Shift and Enter: for the allies", asked and asked.Shift, true)
    press(27, 27)
    if focus() then focus():AbandonKeyboardFocus() end

    -- the Stop key: without FAF it is the console's IssueCommand (FAF's calls its script)
    SelectUnits(GetArmyAvatars())
    WaitSeconds(0.2)
    moho64ui_SentMessages()
    press(string.byte("s"), 83)
    local stops = 0
    for _, m in moho64ui_SentMessages() do
        -- (an IssueCommand: the units' number and ids, the order's id, -1, then its type: 1 is Stop)
        if m.type == 12 and string.byte(m.payload, 1 + 4 + 4 * string.byte(m.payload, 1) + 4 + 4) == 1 then stops = stops + 1 end
    end
    -- (FAF's key sets give S to a building)
    local bound = import("/lua/keymap/keymapper.lua").GetCurrentKeyMap()["S"]
    if bound == "stop" then check("S stops the selected units", stops, 1) else LOG("TEST note S is " .. tostring(bound)) end
    SelectUnits(nil)

    local note, times = main.NoteGameOver, 0
    main.NoteGameOver = function() times = times + 1 return note() end
    check("the game is not over", SessionIsGameOver(), false)
    SessionEndGame()
    WaitSeconds(2)
    check("the end of the game is said, once", times, 1)
    check("and all of the map is seen", GetFocusArmy(), -1)
    LOG("TEST done: " .. failed .. " failed")
    ConExecute("exit")
end)
