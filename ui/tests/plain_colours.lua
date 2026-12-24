-- The armies' colours from the game's own lobby without FAF to the game (outside reports 28 and 15: every army in one
-- colour): the player and five computer players on Seton's, three of the colours clicked, the others as the lobby gave
-- them (it writes only PlayerColor then; ArmyColor stays at 1). Every army shows its own in the game: the table the score
-- panel and the map read, its units' and icons' colour. The game stops with a view of it for a picture.
--   moho64ui --files plain --stage frontend --lua ui/tests/plain_colours.lua --game-lua ui/tests/plain_colours.lua --frames 6000
local KEY = "moho64ui_test_plain_colours"
local NAMED = { DarkGreen = "ff006400", Goldenrod = "ffdaa520", Darkslategray = "ff2f4f4f" }
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
if not rawget(_G, "SessionIsActive") or not SessionIsActive() then
    local function Walk(control, does)
        if not control or IsDestroyed(control) then return end
        control:ApplyFunction(function(c) does(c) end)
    end
    ForkThread(function()
        WaitSeconds(0.3)
        local Prefs = import('/lua/user/prefs.lua')
        if not Prefs.ProfilesExist() then Prefs.CreateProfile('Tester') end
        local lobby = import('/lua/ui/lobby/lobby.lua')
        lobby.CreateLobby('None', 0, 'Tester', nil, nil, GetFrame(0), function() end)
        lobby.HostGame("Tester's Skirmish", '/maps/SCMP_009/SCMP_009_scenario.lua', true)
        WaitSeconds(0.5)
        local names, colours = {}, {}
        Walk(GetFrame(0), function(c)
            if c.slotKeys and c.row then names[c.row] = c end
            if c.row and c.SetBitmap and c._isColor and not colours[c.row] then colours[c.row] = c end
        end)
        check("eight slots", table.getsize(names) >= 7 and names[8] ~= nil and colours[8] ~= nil, true)
        for slot = 2, 6 do
            for i, key in names[slot].slotKeys do
                if key == 'easy' then names[slot]:OnClick(i, "AI: Easy") end
            end
            WaitSeconds(0.1)
        end
        colours[3]:OnClick(7)
        colours[5]:OnClick(8)
        WaitSeconds(0.3)
        local list = {}
        for slot = 1, 6 do list[slot] = colours[slot]:GetItem() or 0 end
        for slot = 1, 6 do LOG("TEST note slot " .. slot .. ": " .. type(list[slot]) .. " " .. tostring(list[slot])) end
        SetPreference(KEY, { list = list, failed = failed })
        SavePreferences()
        Walk(GetFrame(0), function(c)
            if c.OnClick and c.label and c.label.GetText and c.label:GetText() == LOC("<LOC lobui_0212>Launch") then lobby.moho64ui_launch = c end
        end)
        lobby.moho64ui_launch:OnClick()
    end)
    return
end
ForkThread(function()
    WaitSeconds(6)
    local note = GetPreference(KEY)
    failed = note.failed
    local game = import('/lua/GameColors.lua').GameColors.PlayerColors
    local armies, seen, n = GetArmiesTable().armiesTable, {}, 0
    for i, a in armies do
        if not a.civilian then
            n = n + 1
            LOG("TEST note army " .. i .. ": " .. a.nickname .. " " .. a.color)
            check("army " .. i .. "'s colour is nobody else's", seen[a.color], nil)
            seen[a.color] = i
            local given, shown = moho64ui_ArmyColors(i)
            check("army " .. i .. "'s units and icons in it", string.lower(tostring(shown)), string.lower(a.color))
        end
    end
    check("six armies", n, 6)
    -- (the start places are dealt out at the launch: whose colour is whose is asked of the player's own)
    for slot, index in note.list do
        local want = string.lower(NAMED[game[index]] or game[index])
        check("the lobby's colour of slot " .. slot .. " is an army's", seen[want] ~= nil, true)
        if slot == 1 then check("the player's, the player's", armies[GetFocusArmy()].color, want) end
    end
    LOG("TEST done: " .. failed .. " failed")
    ConExecute("exit")
end)
