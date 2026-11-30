-- GitHub issue 10 ("Cant select Any AI to fill a slot in Skirmish", a player on FAF of late November 2026): our lobby
-- hook (ui/data/hook/lua/ui/lobby/lobby.lua) wrapped FAF's GetAIPlayerData and called the lobby's GetGameSettings,
-- which FAF's newer lobby no longer has; the game's config makes reading an unset global an error, so every AI picked
-- for a slot failed. In ONE skirmish lobby, every AI put in by the player's way (a click on the slot's name, a click
-- on the AI in its list: the slot's OnClick, FAF's DoSlotBehavior, HostUtils.AddAI, GetAIPlayerData):
--   (a) with the lobby as it is: one of our AIs and one of the game's fill their slots, no click raises an error;
--   (b) the lobby's GetGameSettings taken out of its module, as a newer FAF lacks it (reading it is then the error the
--       player saw): another of ours and another of the game's, the same checks;
--   (c) still without it: our AI's settings dialog opened from its slot's list, one setting changed there and found in
--       the slot's options; another of ours picked over it keeps it; the hook's fallback read the lobby's own gameInfo,
--       and its "no local" warning was not given.
--   moho64ui --init <init.lua> --prefs <a copy> --stage setup --size 1920x1080 --quiet
--            --lua ui/tests/lobby_issue10.lua --frames 1500 --no-world --log out.log
--   (the suite's way: front lobby_issue10 lobby_issue10 1500 --no-world)
-- Every check logs "TEST ok ..." or "TEST FAIL ..."; the last line is "TEST done: <n> failed".
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end

local function upvalue(fn, name)
    if type(fn) ~= 'function' then return nil end
    for i = 1, 200 do
        local n, v = debug.getupvalue(fn, i)
        if not n then break end
        if n == name then return v end
    end
end
local function click(x, y)
    moho64ui_MouseMove(x, y)
    WaitFrames(3)
    moho64ui_MouseButton("Left", true, x, y)
    WaitFrames(2)
    moho64ui_MouseButton("Left", false, x, y)
    WaitFrames(3)
end
local function clickOn(c)
    click(math.floor((c.Left() + c.Right()) / 2), math.floor((c.Top() + c.Bottom()) / 2))
end
local function topRow(list)
    local _, _, top = string.find(moho64ui_Describe(list), "top (%d+)")
    return tonumber(top) or 0
end
local function clickRow(list, row)
    local h = list:GetRowHeight()
    local lines = math.max(1, math.floor(list.Height() / h))
    for i = 1, list:GetItemCount() do
        local top = topRow(list)
        if row < top then moho64ui_MouseWheel(list.Left() + 20, list.Top() + 2, 1)
        elseif row >= top + lines then moho64ui_MouseWheel(list.Left() + 20, list.Top() + 2, -1)
        else break end
    end
    click(list.Left() + 20, list.Top() + (row - topRow(list)) * h + math.floor(h / 2))
end

-- Every error a click's handler raises is noted here and raised again unchanged (the program logs it as before): the
-- handler stays the game's (and the hook's), only seen through. Put on a combo again whenever its OnClick was replaced.
local clickErrors = {}
local seers = {}
local function seeErrors(combo, label)
    if seers[combo.OnClick] then return end
    local inner = combo.OnClick
    local seer = function(self, index, text)
        local ok, err = pcall(inner, self, index, text)
        if not ok then
            table.insert(clickErrors, label .. ": " .. tostring(err))
            LOG("TEST note: " .. label .. "'s click raised: " .. tostring(err))
            error(err, 0)
        end
    end
    seers[seer] = true
    combo.OnClick = seer
end
local function pick(combo, text, label)
    seeErrors(combo, label or "a combo")
    clickOn(combo)
    local list = combo._list
    for r = 0, list:GetItemCount() - 1 do
        if list:GetItem(r) == text then
            clickRow(list, r)
            -- a handler that raised leaves the list open (the Combo's list.OnClick hides it only after OnClick
            -- returns), over the rows below: closed here as that click would have, so the next pick reaches its own
            -- slot (the error is counted by seeErrors)
            if not combo._dropdown:IsHidden() then
                LOG("TEST note: " .. (label or "a combo") .. "'s list stayed open after the click: closed by the test")
                combo._listhidden = true
                combo._dropdown:SetHidden(true)
                WaitFrames(2)
            end
            return true
        end
    end
    clickOn(combo)
    return false
end
local function settings(p)
    return p and (tostring(p.RemasterPersonality) .. " " .. tostring(p.RemasterAggression) .. " " ..
        tostring(p.RemasterEconomy) .. " " .. tostring(p.RemasterTeacher))
end
local function who(p)
    if not p then return "nobody" end
    return (p.Human and "human " or "ai ") .. tostring(p.AIPersonality)
end

ForkThread(function()
    WaitFrames(3)
    local lobby = import('/lua/ui/lobby/lobby.lua')
    lobby.CreateLobby('None', 0, 'Tester', nil, nil, GetFrame(0), function() end)
    lobby.HostGame("Tester's Skirmish", '/maps/SCMP_009/SCMP_009_scenario.lua', true)
    WaitFrames(30)
    local GUI = upvalue(lobby.SetRuleTitleText, 'GUI')
    local getSettings = rawget(lobby, 'GetGameSettings')
    local gameInfo = upvalue(getSettings, 'gameInfo')
    check("the lobby is up", type(GUI) == 'table' and type(gameInfo) == 'table' and GUI.slots ~= nil, true)
    check("this FAF's lobby has its GetGameSettings (the older lobby, which gives its gameInfo)",
        type(getSettings) == 'function' and getSettings() == gameInfo, true)
    check("our hook is loaded into the lobby", type(rawget(lobby, 'ShowRemasterAISettings')), 'function')
    -- the hook's getfenv(1) is the lobby's module table: what the hook reads its globals from is what is taken out below
    check("the hook's environment is the lobby's module table", getfenv(lobby.ShowRemasterAISettings) == lobby, true)
    local changelog = import('/lua/ui/lobby/changelog/changelogdialog.lua')
    if changelog.IsOpen() then changelog.CloseChangelogDialog() WaitFrames(3) end
    local players, slots = gameInfo.PlayerOptions, GUI.slots
    local function slotLabel(i) return "slot " .. i end

    ---------------------------------------------------------------------------------------------------
    -- (a) the lobby as it is
    local mark = table.getn(clickErrors)
    check("(a) our AI: Commander picked into slot 2", pick(slots[2].name, "Remastered AI: Commander", slotLabel(2)), true)
    check("(a) slot 2 holds it", who(players[2]), "ai remastered_commander")
    check("(a) at the defaults", settings(players[2]), "random 0 0 off")
    check("(a) its row shows its name", slots[2].name._text:GetText(), "Remastered AI: Commander")
    check("(a) the game's AI: Adaptive picked into slot 3", pick(slots[3].name, "AI: Adaptive", slotLabel(3)), true)
    check("(a) slot 3 holds it", who(players[3]), "ai adaptive")
    check("(a) its row shows its name", slots[3].name._text:GetText(), "AI: Adaptive")
    check("(a) no click raised an error", table.getn(clickErrors) - mark, 0)

    ---------------------------------------------------------------------------------------------------
    -- (b) GetGameSettings gone, as in FAF's newer lobby: reading it is the config's error
    rawset(lobby, 'GetGameSettings', nil)
    local ok, err = pcall(function() return lobby.GetGameSettings end)
    check("(b) the lobby has no GetGameSettings now, and reading it is an error",
        tostring(rawget(lobby, 'GetGameSettings')) .. " " .. tostring(not ok and string.find(tostring(err), "nonexistent global variable") ~= nil),
        "nil true")
    -- the hook's own way to the settings (the fix's GameSettings; an older hook has none): the lobby's gameInfo itself
    local hookSettings = upvalue(lobby.ShowRemasterAISettings, 'GameSettings')
    check("(b) the hook's settings, without GetGameSettings, are the lobby's gameInfo",
        type(hookSettings) == 'function' and hookSettings() == gameInfo, true)
    mark = table.getn(clickErrors)
    check("(b) our AI: Recruit picked into slot 4", pick(slots[4].name, "Remastered AI: Recruit", slotLabel(4)), true)
    check("(b) slot 4 holds it", who(players[4]), "ai remastered_recruit")
    check("(b) at the defaults", settings(players[4]), "random 0 0 off")
    check("(b) its row shows its name", slots[4].name._text:GetText(), "Remastered AI: Recruit")
    check("(b) the game's AI: Normal picked into slot 5", pick(slots[5].name, "AI: Normal", slotLabel(5)), true)
    check("(b) slot 5 holds it", who(players[5]), "ai medium")
    check("(b) its row shows its name", slots[5].name._text:GetText(), "AI: Normal")
    check("(b) no click raised an error", table.getn(clickErrors) - mark, 0)
    for i = mark + 1, table.getn(clickErrors) do LOG("TEST note: (b) error " .. clickErrors[i]) end

    ---------------------------------------------------------------------------------------------------
    -- (c) still without it: the settings dialog of slot 2's AI (put in at (a)) from its list, one setting changed there
    mark = table.getn(clickErrors)
    check("(c) Remastered AI Settings... picked from slot 2's list", pick(slots[2].name, "Remastered AI Settings...", slotLabel(2)), true)
    WaitFrames(3)
    local dialog = GUI.remasterAISettings
    check("(c) the dialog opens (it needs the slots' options: read from gameInfo)", dialog ~= nil and not IsDestroyed(dialog), true)
    if dialog then
        local combos = dialog.combos
        check("(c) it shows slot 2's defaults", combos.RemasterPersonality._text:GetText() .. " / " .. combos.RemasterAggression._text:GetText(),
            "Random / 0  Normal")
        check("(c) Turtle picked", pick(combos.RemasterPersonality, "Turtle", "the dialog's personality"), true)
        check("(c) aggression -1 picked", pick(combos.RemasterAggression, "-1", "the dialog's aggression"), true)
        check("(c) slot 2's options have them", settings(players[2]), "turtle -1 0 off")
        check("(c) the dialog shows them", combos.RemasterPersonality._text:GetText(), "Turtle")
        clickOn(dialog.closeButton)
        WaitFrames(3)
        check("(c) Close closes it", tostring(IsDestroyed(dialog)) .. " " .. tostring(GUI.remasterAISettings), "true nil")
    end
    local row = slots[2].name._text:GetText()
    LOG("TEST note: slot 2's row: " .. row)
    local forms = { ["Remastered AI: Commander (Turtle, A-1)"] = true, ["Remastered AI: Commander (Turtle A-1)"] = true,
        ["Remastered AI: Commander (...)"] = true }
    check("(c) slot 2's row shows them after the name, as much as fits", forms[row] == true, true)
    -- another of ours over it keeps them (GetAIPlayerData's read of the slot's old options, without GetGameSettings)
    check("(c) our AI: Supreme Commander picked for slot 2", pick(slots[2].name, "Remastered AI: Supreme Commander", slotLabel(2)), true)
    check("(c) keeps slot 2's settings", who(players[2]) .. " " .. settings(players[2]), "ai remastered_supreme turtle -1 0 off")
    check("(c) slots 3 to 5 as they were", who(players[3]) .. " / " .. who(players[4]) .. " / " .. who(players[5]),
        "ai adaptive / ai remastered_recruit / ai medium")
    check("(c) no click raised an error", table.getn(clickErrors) - mark, 0)
    for i = mark + 1, table.getn(clickErrors) do LOG("TEST note: (c) error " .. clickErrors[i]) end
    -- the hook's LobbyLocal says once when the lobby has no local it reads (RemasterGoneSaid): gameInfo is there here
    local gone = upvalue(upvalue(lobby.ShowRemasterAISettings, 'LobbyLocal'), 'RemasterGoneSaid')
    check("(c) the hook's \"no local\" warning was not given for gameInfo, GUI nor lobbyComm",
        type(gone) == 'table' and tostring(gone.gameInfo) .. " " .. tostring(gone.GUI) .. " " .. tostring(gone.lobbyComm), "nil nil nil")

    rawset(lobby, 'GetGameSettings', getSettings)
    LOG("TEST done: " .. failed .. " failed")
end)
