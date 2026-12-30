-- The lobby's lists of AIs as the release offers them (FAF): our own AI is in none of them, M28AI (our variant, switched on once in a new
-- profile) stands first, an older game's slot with our AI gets M28AI or the game's Adaptive, and every name fits its list, beside the scroll
-- bar, in the slots' lists and in "Choose AI for autofilling"; filled and picked by the mouse.
--   moho64ui --init <init.lua> --prefs <a copy> --stage setup --size 1920x1080 --no-world --lua ui/tests/lobby_ais.lua --frames 3000
--            [-- /fresh | /ownAi]    (/fresh: a profile without any mod chosen; /ownAi: with our own AI, first and with its long names)
-- Every check logs "TEST ok ..." or "TEST FAIL ..."; the last line is "TEST done: <n> failed".
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local function upvalue(fn, name)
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
local function open(combo)  -- (the box itself, near its left end)
    click(math.floor(combo.Left() + 20), math.floor((combo.Top() + combo.Bottom()) / 2))
end
local function ours(text) return string.find(tostring(text), "emastered") ~= nil end
local withOurs = HasCommandLineArg('/ownAi')
local variant = "0d29f3a8-74a8-4458-ad1e-a1609bca6973"

-- what is wrong with an open list: names of ours, names under the scroll bar, outside the window
local function look(what, combo)
    local list, drop, bar = combo._list, combo._dropdown, combo._scrollbar
    local right = bar and bar.Left() or list.Right()
    local bad, own, longest = "", "", 0
    for i = 0, list:GetItemCount() - 1 do
        local name = list:GetItem(i)
        local wide = list:GetStringAdvance(name)
        longest = math.max(longest, wide)
        if list.Left() + wide > right then bad = bad .. " [" .. name .. "]" end
        if ours(name) then own = own .. " [" .. name .. "]" end
    end
    local screen = GetFrame(0)
    LOG("TEST note " .. what .. ": " .. list:GetItemCount() .. " names, the longest " .. longest .. " of " .. (right - list.Left()) .. ", box " .. combo.Width() .. ", list " .. drop.Width())
    check(what .. ": our own AI is " .. (withOurs and "offered" or "not offered"), own ~= "", withOurs and true or false)
    if withOurs then check(what .. ": the list grew over its box's right end", drop.Right() > combo.Right(), true) end
    check(what .. ": every name fits beside the scroll bar", bad, "")
    check(what .. ": the list is open, inside the window, and no narrower than its box",
        tostring(drop:IsHidden()) .. " " .. tostring(drop.Right() <= screen.Right() and drop.Bottom() <= screen.Bottom() and drop.Left() >= 0) .. " " .. tostring(drop.Width() + 8 >= combo.Width()),
        "false true true")
end

ForkThread(function()
    WaitFrames(3)
    local mods = import('/lua/mods.lua')
    if HasCommandLineArg('/fresh') then
        SetPreference('active_mods', nil)
        SetPreference('remaster_m28_offered', nil)
        check("a new profile: M28AI (our variant) is switched on", mods.GetSelectedMods()[variant], true)
        local active = GetPreference('active_mods')
        active[variant] = nil
        mods.SetSelectedMods(active)
        check("switched off by the player, it stays off", mods.GetSelectedMods()[variant], nil)
        SetPreference('active_mods', { ["fnewm028-v326-55b4-92b6-64398e7ge43f"] = true })
        SetPreference('remaster_m28_offered', nil)
        local both = mods.GetSelectedMods()
        check("a player's original M28AI becomes the variant, once", tostring(both[variant]) .. " " .. tostring(both["fnewm028-v326-55b4-92b6-64398e7ge43f"]), "true nil")
        local other
        for uid, mod in mods.AllMods() do
            if uid ~= variant and not string.find(uid, "^fnewm028%-") and mod.selectable ~= false and not mod.ui_only then other = other or uid end
        end
        SetPreference('active_mods', { [other or 'none'] = true })
        SetPreference('remaster_m28_offered', nil)
        check("a profile with another mod on has made its choice: M28AI is not switched on", tostring(other ~= nil) .. " " .. tostring(mods.GetSelectedMods()[variant]), "true nil")
        SetPreference('active_mods', {})
        SetPreference('remaster_m28_offered', nil)
        check("one with none is a new one", mods.GetSelectedMods()[variant], true)
        SetPreference('active_mods', nil)
        SetPreference('remaster_m28_offered', nil)
    end
    local lobby = import('/lua/ui/lobby/lobby.lua')
    lobby.CreateLobby('None', 0, 'Tester', nil, nil, GetFrame(0), function() end)
    lobby.HostGame("Tester's Skirmish", '/maps/SCMP_009/SCMP_009_scenario.lua', true)
    WaitFrames(30)
    local GUI = upvalue(lobby.SetRuleTitleText, 'GUI')
    local gameInfo = upvalue(lobby.GetGameSettings, 'gameInfo')
    check("the lobby is up", type(GUI) == 'table' and type(gameInfo) == 'table' and GUI.slots ~= nil, true)
    local changelog = import('/lua/ui/lobby/changelog/changelogdialog.lua')
    if changelog.IsOpen() then changelog.CloseChangelogDialog() WaitFrames(3) end
    local players, slots = gameInfo.PlayerOptions, GUI.slots

    local types = import('/lua/ui/lobby/aitypes.lua').GetAItypes()
    local own, last, seen = 0, 0, {}
    for i, t in types do
        if ours(t.key) or ours(t.name) then own = own + 1 end
        if string.sub(t.key, 1, 5) == 'm28ai' then last = i seen[t.key] = (seen[t.key] or 0) + 1 end
    end
    local twice = 0
    for _, n in seen do if n > 1 then twice = twice + 1 end end
    if withOurs then
        check("the lobby's AIs: our eight, first", own .. " " .. types[1].key, "8 remastered_recruit")
    else
        check("the lobby's AIs: none of ours, M28AI first, all of it together, none twice", own .. " " .. types[1].key .. " " .. last .. " " .. twice, "0 m28ai 18 0")
    end

    -- the slots' lists, an open slot's and one with an AI (its list has "Move AI to slot" too)
    open(slots[2].name)
    look("slot 2, open", slots[2].name)
    open(slots[2].name)
    -- "Choose AI for autofilling": opened, then another AI than the first picked at the right end of its row, and the slots filled
    open(GUI.AIFillCombo)
    look("autofill", GUI.AIFillCombo)
    local list = GUI.AIFillCombo._list
    local h = list:GetRowHeight()
    local right = (GUI.AIFillCombo._scrollbar and GUI.AIFillCombo._scrollbar.Left() or list.Right()) - 6
    local want = list:GetItem(2)
    click(math.floor(right), math.floor(list.Top() + 2.5 * h))
    check("a click at the right end of a row picks that name", GUI.AIFillCombo._text:GetText(), want)
    check("and closes the list", GUI.AIFillCombo._dropdown:IsHidden(), true)
    click(math.floor((GUI.AIFillButton.Left() + GUI.AIFillButton.Right()) / 2), math.floor((GUI.AIFillButton.Top() + GUI.AIFillButton.Bottom()) / 2))
    WaitFrames(5)
    local filled, wrong = 0, ""
    for i = 2, 16 do
        local p = players[i]
        if p then
            filled = filled + 1
            if p.Human or p.AIPersonality ~= types[3].key or p.PlayerName ~= LOC(types[3].name) then wrong = wrong .. " " .. i .. ":" .. tostring(p.AIPersonality) end
        end
    end
    check("Fill Slots puts it into every open slot", filled .. wrong, "7")
    open(slots[3].name)
    look("slot 3, an AI", slots[3].name)
    open(slots[3].name)
    -- an older game's slot with ours, as a game set up again after a match asks for it (the lobby's AddAI)
    for key, to in withOurs and { remastered_recruit = 'remastered_recruit', m28ai = 'm28ai' } or { remastered_recruit = 'm28ai', remastered_supreme = 'm28ai', remastered_commander_cheat = 'm28aicheat', adaptive = 'adaptive', m28aiair = 'm28aiair' } do
        local data = lobby.GetAIPlayerData("Remastered AI: X", key, 3)
        local name = data.PlayerName
        check("a slot kept from an older game: " .. key, data.AIPersonality .. " " .. tostring(ours(name)) .. " " .. tostring(data.AILobbyProperties ~= nil), to .. " " .. tostring(to == key) .. " true")
    end
    LOG("TEST done: " .. failed .. " failed")
end)
