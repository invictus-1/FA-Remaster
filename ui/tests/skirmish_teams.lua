-- Teams in the skirmish setup without FAF (/moho64ui/lua/skirmishteams.lua; Chris, 2026-12-29), by the mouse as a player does it: the counts,
-- the five set-ups, a click on a place of the map, moving, closing, random places, the large map, maps of 2 to 8 places; then a
-- match is started and has the teams that were set, and has them still when started over, and saved and loaded.
--   moho64ui --files plain --stage frontend --no-world --lua ui/tests/skirmish_teams.lua --game-lua ui/tests/skirmish_teams.lua --frames 9000
-- After "--": /texts de|cn|tw: with our texts in that language (the plain game installs one language: a PC with the English files has no other);
-- /teamspic <1 the setup, 2 the large map>: only that, for a --screenshot.
local failed = GetPreference("moho64ui_test_teams_failed", 0)
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local ESC = 27
local lang = GetCommandLineArg("/texts", 1)
local function Said(text)  -- (the line of the counts in the language of the run)
    text = string.gsub(text, "Team (%d): (%d)", function(a, b) return string.format(LOC("Team %d: %d"), a, b) end)
    text = string.gsub(text, "Everyone alone: (%d)", function(a) return string.format(LOC("Everyone alone: %d"), a) end)
    text = string.gsub(text, "Alone: (%d)", function(a) return string.format(LOC("Alone: %d"), a) end)
    return (string.gsub(text, "Uneven", function() return LOC("Uneven") end))
end

-- in the match: who is allied with whom
if SessionIsActive() then
    ForkThread(function()
        WaitSeconds(2)
        local want, armies = GetPreference("moho64ui_test_teams", {}), GetArmiesTable()
        local got, count = "", 0
        for i, army in armies.armiesTable do if not army.civilian then count = count + 1 end end
        for i = 1, count do
            for k = i + 1, count do got = got .. (IsAlly(i, k) and "a" or "e") end
        end
        for i = 1, count do
            got = got .. " " .. (armies.armiesTable[i].nickname or "")
        end
        local round = want.round or 1
        local what = ({ "the match", "started over from the menu", "saved and loaded" })[round]
        check(what .. ": as many players", count, want.count)
        check(what .. ": the teams that were set (every pair: allied or enemy)", string.sub(got, 1, string.len(want.pairs)), want.pairs)
        want.names = want.names or got
        check(what .. ": the same players in the same order (an army is a place)", got, want.names)
        want.round = round + 1
        SetPreference("moho64ui_test_teams", want)
        SetPreference("moho64ui_test_teams_failed", failed)
        SavePreferences()
        if round == 1 then RestartSession() return end
        if round == 2 then
            local file, said = GetSpecialFilePath('Tester', 'teams', 'SaveGame'), nil
            InternalSaveGame(file, 'teams', function(worked) said = worked end)
            for i = 1, 100 do if said == nil then WaitSeconds(0.1) end end
            check("saved", said, true)
            LoadSavedGame(file)
            return
        end
        SetPreference("moho64ui_test_teams_failed", 0)
        LOG("TEST done: " .. failed .. " failed")
        ExitApplication()
    end)
    return
end

ForkThread(function()
    WaitSeconds(0.3)
    local Prefs = import('/lua/user/prefs.lua')
    if not Prefs.ProfilesExist() then Prefs.CreateProfile('Tester') end
    Prefs.SetToCurrentProfile('Lobby_Team_Spawn', nil)
    -- (the main menu slides out first, as for a player: until then it lies over the setup and takes the clicks)
    local Menu = import('/lua/ui/menus/main.lua')
    local function Away()
        Menu.MenuHide()
        for i = 1, 100 do if not Menu.RemasterMenuAway then WaitSeconds(0.1) end end
    end
    Away()
    check("the main menu is away", Menu.RemasterMenuAway, true)
    if lang then
        RemasterTextsForTests(moho64ui_Translation(lang[1]))
        check("our texts are in the language asked for", LOC("Two Sides") ~= "Two Sides", true)
    end
    local Teams = import('/moho64ui/lua/skirmishteams.lua')
    local State = Teams.State

    -- the halves, on places made up: 2 to 16 of them
    for n = 2, 16 do
        local places, slots = {}, {}
        for i = 1, n do
            places[i] = { math.mod(i * 7, n) / n, math.mod(i * 5, n) / n }
            table.insert(slots, i)
        end
        for _, way in { 'x', 'y', 'any' } do
            local t = Teams.Sides(places, slots, way ~= 'any' and way or nil, 1)
            local one, two = 0, 0
            for _, team in t do if team == 2 then one = one + 1 else two = two + 1 end end
            if one + two ~= n or math.abs(one - two) > 1 or (way == 'any' and t[1] ~= 2) then
                check("halves of " .. n .. " places, " .. way, one .. " " .. two .. " " .. tostring(t[1]), "halves")
            end
        end
    end
    check("one place has no halves", Teams.Sides({ { 0.5, 0.5 } }, { 1 }), nil)

    local lobby = import('/lua/ui/lobby/lobby.lua')
    local GUI, settings
    local over = moho64ui_ControlAt(GetFrame(0).Width() / 2, GetFrame(0).Height() / 2)  -- (what the menu opens it on)
    while over and over:GetName() ~= "topLevelGroup" do over = over:GetParent() end
    local function Open(map)
        lobby.CreateLobby('None', 0, 'Tester', nil, nil, over or GetFrame(0), function() end)
        lobby.HostGame("Tester's Skirmish", map, true)
        WaitSeconds(0.5)
        GUI, settings = State.lobby.Gui(), State.lobby.Settings()
    end
    Open('/maps/SCMP_009/SCMP_009_scenario.lua')
    check("a new player's start places are fixed", settings.GameOptions.TeamSpawn, 'fixed')
    check("and nothing is noted of it: a game over the network keeps the game's own", Prefs.GetFromCurrentProfile('Lobby_Team_Spawn'), nil)
    local me = lobby.FindIDForName('Tester')
    local function Fill(to) for slot = 2, to do if not settings.PlayerOptions[slot] then lobby.HostTryAddPlayer(me, slot, 'AI: Tech', false, 'tech', nil, nil, slot < 6 and 2 or 3) end end end
    Fill(8)
    WaitFrames(2)

    local function press(control, which)
        local x, y = (control.Left() + control.Right()) / 2, (control.Top() + control.Bottom()) / 2
        moho64ui_MouseMove(x, y)
        WaitFrames(1)
        moho64ui_MouseButton(which or "Left", true, x, y)
        moho64ui_MouseButton(which or "Left", false, x, y)
        WaitFrames(2)
    end
    local function teams()
        local line = ""
        for slot = 1, 8 do line = line .. (settings.PlayerOptions[slot] and settings.PlayerOptions[slot].Team - 1 or "-") end
        return line
    end
    local panel = State.panel
    if GetCommandLineArg("/teamspic", 1) then
        if GetCommandLineArg("/teamspic", 1)[1] == "2" then press(panel.buttons.sides) press(panel.large) end
        LOG("TEST done: " .. failed .. " failed")
        return
    end

    check("counted, and said to be uneven", State.status .. " / " .. tostring(State.uneven), Said("Team 1: 4  Team 2: 3  Alone: 1  Uneven") .. " / true")
    check("a mark for every place", table.getsize(State.marks), 8)
    press(panel.buttons.sides)
    check("Two Sides: four against four, corner against corner, the player's the first", teams() .. " " .. State.status, Said("12121212 Team 1: 4  Team 2: 4"))
    local before = GetSystemTimeSeconds()
    press(panel.buttons.alone)
    LOG(string.format("TEST note a set-up by its button: %.0f ms with the test's own frames", (GetSystemTimeSeconds() - before) * 1000))
    check("Everyone Alone", teams() .. " " .. State.status, Said("00000000 Everyone alone: 8"))
    press(panel.buttons.odd)
    check("Odd / Even", teams(), "12121212")
    for _, way in { 'x', 'y' } do
        press(panel.buttons[way])
        local one, two, most, least = 0, 0, -1, 2
        for slot, p in State.places do
            local at = p[way == 'x' and 1 or 2]
            if settings.PlayerOptions[slot].Team == 2 then one = one + 1 most = math.max(most, at) else two = two + 1 least = math.min(least, at) end
        end
        check(way == 'x' and "Left / Right" or "Top / Bottom", one .. " " .. two .. " " .. tostring(most <= least), "4 4 true")
    end

    -- an odd number of players, and a place the map lacks
    lobby.HostRemoveAI(8)
    WaitFrames(2)
    press(panel.buttons.sides)
    check("seven players: four against three, said to be uneven", State.status .. " / " .. tostring(State.uneven), Said("Team 1: 4  Team 2: 3  Uneven") .. " / true")
    local kept = State.places[7]
    State.places[7] = nil
    settings.PlayerOptions[7].Team = 1
    press(panel.buttons.sides)
    check("a player without a place on the map keeps the team, and it is said", teams() .. " " .. tostring(State.uneven), "1212120- true")
    check("its mark stays", State.marks[7] and true or false, true)
    State.places[7] = kept
    Fill(8)
    WaitFrames(2)

    -- a place of the map, by the mouse
    press(panel.buttons.alone)
    press(State.marks[3])
    check("a click on a place: team 1", teams(), "00100000")
    press(State.marks[3])
    check("again: team 2", teams(), "00200000")
    check("one team alone is no match: said", State.status, Said("Team 2: 1  Alone: 7  Uneven"))
    press(State.marks[3])
    check("again: none", teams(), "00000000")
    press(State.marks[3], "Right")
    check("a right click: back to the last", teams(), "00200000")
    GUI.slots[4].team:OnClick(5)
    WaitFrames(2)
    check("team 4 by the row's list is on the map", State.marks[4].number and State.marks[4].number:GetText(), "4")
    press(State.marks[3])
    press(State.marks[3])
    check("with a team 4 in use a click goes on to it", teams(), "00440000")
    check("one team only: said", string.find(State.status, LOC("Uneven"), 1, true) ~= nil, true)
    lobby.HostRemoveAI(8)
    WaitFrames(2)
    press(State.marks[8])
    check("a click on an open place: the player goes there", tostring(settings.PlayerOptions[1]) .. " " .. settings.PlayerOptions[8].PlayerName, "nil Tester")
    press(State.marks[1], "Right")
    check("a right click on an open place closes it", tostring(settings.ClosedSlots[1]) .. " " .. State.marks[1].number:GetText(), "true X")
    press(State.marks[1], "Right")
    check("and opens it again", settings.ClosedSlots[1], nil)
    press(State.marks[1])
    Fill(8)

    -- places by lot
    press(panel.places)
    check("Start Places: random", settings.GameOptions.TeamSpawn .. " " .. State.marks[2].number:GetText() .. " " .. Prefs.GetFromCurrentProfile('Lobby_Team_Spawn'), "random ? 1")
    press(panel.buttons.odd)
    check("odd and even needs no places", settings.GameOptions.TeamSpawn .. " " .. teams(), "random 12121212")
    local was = teams()
    press(State.marks[2])
    check("a click on the map fixes them and changes no team yet", settings.GameOptions.TeamSpawn .. " " .. teams(), "fixed " .. was)
    press(panel.places)
    press(panel.buttons.x)
    check("sides fix them too", settings.GameOptions.TeamSpawn, "fixed")

    -- everything in its place
    local function inside(c, p) return c.Left() >= p.Left() - 0.5 and c.Right() <= p.Right() + 0.5 and c.Top() >= p.Top() - 0.5 and c.Bottom() <= p.Bottom() + 0.5 end
    local function layout(strip, box, what)
        local wrong = ""
        for name, b in strip.buttons do if not inside(b.label, b) or not inside(b, box) then wrong = wrong .. " " .. name end end
        for _, b in { strip.places, strip.ai, strip.fill, strip.clear, strip.large } do if not inside(b.label, b) or not inside(b, box) then wrong = wrong .. " " .. b.label:GetText() end end
        for name, b in { sides = strip.buttons.sides, x = strip.buttons.x, y = strip.buttons.y, odd = strip.buttons.odd, alone = strip.buttons.alone, places = strip.places, ai = strip.ai, fill = strip.fill, clear = strip.clear, large = strip.large } do
            moho64ui_MouseMove((b.Left() + b.Right()) / 2, (b.Top() + b.Bottom()) / 2)
            WaitFrames(1)
            if strip.hint:GetText() == "" or not inside(strip.hint, box) then wrong = wrong .. " hint of " .. name end
        end
        moho64ui_MouseMove(2, 2)
        WaitFrames(1)
        if not inside(strip.hint, box) then wrong = wrong .. " the hint" end
        for _, chip in strip.chips do if not inside(chip, box) then wrong = wrong .. " a count" end end
        check(what, wrong, "")
    end
    layout(panel, GUI.observerPanel, "every button, hint and count inside the panel")
    check("the map's name in its box", GUI.mapName.Width() <= 208.5, true)
    press(GUI.mapView)
    -- (the map's middle is free on this one: a click beside the places)
    check("a click on the map beside the places: the large map", State.window and true or false, true)
    local window = State.window
    layout(window.strip, window.strip, "the large map's own strip")
    local out = ""
    for slot, mark in window.marks do
        if not inside(mark, window.view) then out = out .. " " .. slot end
        if not mark.name or mark.name:GetText() ~= LOC(settings.PlayerOptions[slot].PlayerName) then out = out .. " name " .. slot end
    end
    check("its marks inside the map, each with its name", out, "")
    was = settings.PlayerOptions[2].Team
    press(window.marks[2])
    check("a click there changes both", tostring(settings.PlayerOptions[2].Team ~= was) .. " " .. window.marks[2].number:GetText() .. " " .. State.marks[2].number:GetText(),
        "true " .. (settings.PlayerOptions[2].Team - 1) .. " " .. (settings.PlayerOptions[2].Team - 1))
    moho64ui_Key(ESC)
    WaitFrames(3)
    check("Escape closes it, and only it", tostring(State.window) .. " " .. tostring(IsDestroyed(window)) .. " " .. tostring(IsDestroyed(GUI.panel)), "false true false")
    press(panel.large)
    window = State.window
    moho64ui_MouseButton("Left", true, 5, 5)
    moho64ui_MouseButton("Left", false, 5, 5)
    WaitFrames(3)
    check("a click beside it closes it", State.window, false)

    -- maps of other sizes, the smallest first
    for _, m in { { 'SCMP_016', 2 }, { 'SCMP_010', 0 }, { 'SCMP_013', 0 }, { 'SCMP_011', 0 }, { 'SCMP_001', 8 } } do
        local file = '/maps/' .. m[1] .. '/' .. m[1] .. '_scenario.lua'
        lobby.SetGameOption('ScenarioFile', file)
        WaitFrames(2)
        local n = table.getn(import('/lua/ui/maputil.lua').GetArmies(import('/lua/ui/maputil.lua').LoadScenario(file)))
        Fill(n)
        WaitFrames(2)
        press(panel.buttons.sides)
        local apart, marks = true, State.marks
        for a, one in marks do
            for b, two in marks do
                if a < b and math.abs(one.Left() - two.Left()) < 9 and math.abs(one.Top() - two.Top()) < 9 then apart = false end
            end
        end
        local list, all = Teams.Counts(settings)
        check(m[1] .. " (" .. n .. " places): a mark each, apart, two halves", table.getsize(marks) .. " " .. tostring(apart) .. " " .. all .. " " .. tostring(math.abs(list[1][2] - list[2][2]) <= 1), n .. " true " .. n .. " true")
    end

    -- left, and in again
    lobby.ReturnToMenu()  -- (what "Yes" does after Back)
    WaitSeconds(1.5)
    Away()
    Open('/maps/SCMP_009/SCMP_009_scenario.lua')
    Fill(8)
    WaitFrames(2)
    panel = State.panel
    -- (above it: eight places by hand; from here: Fill Slots and Clear Slots)
    local function row()
        local line = ""
        for slot = 1, 8 do
            local p = settings.PlayerOptions[slot]
            line = line .. " " .. (p and (p.Human and "me" or p.AIPersonality) or settings.ClosedSlots[slot] and "closed" or "open")
        end
        return string.sub(line, 2)
    end
    local kinds = import('/lua/ui/lobby/aitypes.lua').aitypes
    press(panel.clear)
    check("Clear Slots: the player alone", row(), "me open open open open open open open")
    check("before anything is chosen: Adaptive", panel.ai.label:GetText(), LOC("<LOC lobui_0368>AI: Adaptive"))
    lobby.HostTryAddPlayer(me, 3, 'AI: Tech', false, 'tech', 7, nil, 4)
    lobby.HostCloseSlot(me, 5)
    WaitFrames(2)
    press(panel.ai)
    check("a list of all the game's computer players", table.getsize(State.list.rows), table.getn(kinds))
    local out, box = "", GetFrame(0)
    for key, entry in State.list.rows do
        if not inside(entry, box) or not inside(entry.label, entry) or entry.label:GetText() == "" then out = out .. " " .. key end
        for other, two in State.list.rows do
            if other ~= key and entry.Left() < two.Right() - 2 and two.Left() < entry.Right() - 2 and entry.Top() < two.Bottom() - 2 and two.Top() < entry.Bottom() - 2 then out = out .. " " .. key .. "/" .. other end
        end
    end
    check("the list on the screen, no entry over another", out, "")
    moho64ui_Key(ESC)
    WaitFrames(3)
    check("Escape closes the list, and only it", tostring(State.list) .. " " .. tostring(IsDestroyed(GUI.panel)), "false false")
    press(panel.ai)
    moho64ui_MouseButton("Left", true, 5, 5)
    moho64ui_MouseButton("Left", false, 5, 5)
    WaitFrames(3)
    check("a click beside it closes it", State.list, false)
    press(panel.ai)
    press(State.list.rows.rushcheat)
    check("chosen: its name on the button, kept in the profile", tostring(State.list) .. " " .. panel.ai.label:GetText() .. " " .. Prefs.GetFromCurrentProfile('Remaster_Fill_AI'),
        "false " .. LOC("<LOC lobui_0380>AIx: Rush") .. " rushcheat")
    before = GetSystemTimeSeconds()
    panel.fill:OnClick()
    LOG(string.format("TEST note Fill Slots, five places: %.0f ms", (GetSystemTimeSeconds() - before) * 1000))
    WaitFrames(2)
    check("Fill Slots: every open place; who is there and the closed one stay", row(), "me rushcheat tech rushcheat closed rushcheat rushcheat rushcheat")
    check("the one there keeps his team and colour", settings.PlayerOptions[3].Team .. " " .. settings.PlayerOptions[3].PlayerColor, "4 7")
    local colours, twice = {}, ""
    for slot, p in settings.PlayerOptions do
        if p then
            if colours[p.PlayerColor] then twice = twice .. " " .. slot end
            colours[p.PlayerColor] = true
        end
    end
    check("a colour of his own for everyone", twice, "")
    local filled = settings.PlayerOptions[8].PlayerName
    lobby.HostRemoveAI(8)
    WaitFrames(2)
    GUI.slots[8].name:OnClick(table.find(GUI.slots[8].name.slotKeys, 'rushcheat'), LOC("<LOC lobui_0380>AIx: Rush"))  -- (by the row's own list)
    WaitFrames(2)
    check("named as by the row's own list", filled, settings.PlayerOptions[8].PlayerName)
    check("each on the map and in its row", table.getsize(State.marks) .. " " .. tostring(GUI.slots[8].name:IsDisabled()), "8 false")
    press(panel.fill)
    check("again: nothing changes", row(), "me rushcheat tech rushcheat closed rushcheat rushcheat rushcheat")
    press(panel.buttons.sides)
    check("Two Sides after it: seven, four against three", State.status == Said("Team 1: 4  Team 2: 3  Uneven") or State.status == Said("Team 1: 3  Team 2: 4  Uneven"), true)
    -- (the player elsewhere, the same from the large map)
    press(panel.clear)
    check("Clear Slots: the closed place stays closed", row(), "me open open open closed open open open")
    press(State.marks[6])
    press(panel.large)
    window = State.window
    press(window.strip.ai)
    check("the list over the large map", State.list and State.list.Depth() > window.Depth(), true)
    press(State.list.rows.easy)
    check("chosen there: both buttons say it", tostring(State.window == window) .. " " .. tostring(window.strip.ai.label:GetText() == panel.ai.label:GetText()) .. " " .. panel.ai.label:GetText(),
        "true true " .. LOC("<LOC lobui_0347>AI: Easy"))
    press(window.strip.fill)
    check("Fill Slots there, around the player", row(), "easy easy easy easy closed me easy easy")
    check("the large map shows them", table.getsize(window.marks) .. " " .. window.marks[1].name:GetText(), "8 " .. LOC(settings.PlayerOptions[1].PlayerName))
    press(window.strip.clear)
    check("Clear Slots there", row(), "open open open open closed me open open")
    press(window.strip.large)
    -- (a map of two places)
    lobby.SetGameOption('ScenarioFile', '/maps/SCMP_016/SCMP_016_scenario.lua')
    WaitFrames(2)
    if lobby.IsObserver(me) then press(State.marks[1]) end
    press(panel.fill)
    check("a map of two places: one computer player", row(), "me easy open open closed open open open")
    lobby.SetGameOption('ScenarioFile', '/maps/SCMP_009/SCMP_009_scenario.lua')
    WaitFrames(2)
    lobby.HostOpenSlot(me, 5)
    press(panel.fill)
    check("back on eight places: filled up", row(), "me easy easy easy easy easy easy easy")
    -- (a map with twelve places, made up: this setup has eight rows)
    press(panel.clear)
    lobby.UpdateAvailableSlots(12)
    press(panel.fill)
    local seats = 0
    for slot, p in settings.PlayerOptions do if p then seats = math.max(seats, slot) end end
    check("a map of twelve places: nobody beyond the rows", row() .. " " .. seats, "me easy easy easy easy easy easy easy 8")
    press(panel.clear)
    check("and Clear Slots takes them all out", row(), "me open open open open open open open")
    lobby.UpdateAvailableSlots(8)
    press(panel.fill)

    check("a second visit has it too", table.getsize(State.marks) .. " " .. tostring(IsDestroyed(panel)), "8 false")
    -- (one team alone: a match of the kind without an end may have it)
    for i = 1, 8 do settings.PlayerOptions[i].Team = 2 end
    lobby.SetGameOption('Victory', 'sandbox')
    WaitFrames(2)
    check("one team, Sandbox: no warning", State.status, Said("Team 1: 8"))
    lobby.SetGameOption('Victory', 'demoralization')
    WaitFrames(2)
    check("one team, Assassination: a warning", State.status, Said("Team 1: 8") .. "  " .. LOC("A match needs at least two teams"))
    -- (a map with more places than the setup has rows, made up: no mark there)
    lobby.HostRemoveAI(8)
    WaitFrames(2)
    local row = GUI.slots[8]
    GUI.slots[8] = nil
    Teams.Refresh(State.lobby, State.scenario)
    check("no mark for a place without a row", table.getsize(State.marks) .. " " .. tostring(State.marks[8]), "7 nil")
    GUI.slots[8] = row
    Teams.Refresh(State.lobby, State.scenario)
    -- (the player on a place that the next map lacks looks on only: a click on an open place, and he plays again)
    press(State.marks[8])
    check("moved to the last place", settings.PlayerOptions[8] and settings.PlayerOptions[8].Human, true)
    lobby.SetGameOption('ScenarioFile', '/maps/SCMP_016/SCMP_016_scenario.lua')
    WaitFrames(2)
    check("a map of two places: the player looks on only", lobby.IsObserver(me), true)
    press(State.marks[1])
    check("a click on an open place: a player again", tostring(lobby.IsObserver(me)) .. " " .. tostring(settings.PlayerOptions[1] and settings.PlayerOptions[1].Human), "false true")
    lobby.SetGameOption('ScenarioFile', '/maps/SCMP_009/SCMP_009_scenario.lua')
    WaitFrames(2)
    Fill(8)
    WaitFrames(2)
    press(panel.buttons.x)
    press(State.marks[2])  -- (one of them elsewhere: not a set-up of a button)
    local pairs = ""
    for i = 1, 8 do for k = i + 1, 8 do
        local a, b = settings.PlayerOptions[i].Team, settings.PlayerOptions[k].Team
        pairs = pairs .. (a == b and a > 1 and "a" or "e")
    end end
    LOG("TEST note launched with " .. teams())
    SetPreference("moho64ui_test_teams", { count = 8, pairs = pairs })
    SetPreference("moho64ui_test_teams_failed", failed)
    SavePreferences()
    press(GUI.launchGameButton)
end)
