-- M28AI without FAF (/moho64ui/lua/m28plain.lua): its two entries in the skirmish setup, the mod in the match only when a place has one of
-- them, the player's unit cap kept, and in the match the computer players are M28AI, build, and the orders panel stays the game's.
--   moho64ui --files plain --stage frontend --no-world --lua ui/tests/m28_plain.lua --game-lua ui/tests/m28_plain.lua --frames 60000
-- After "--": /without: the same match with the game's own computer players (no M28AI): what the panel must look like.
-- /minutes <n>: how long the match goes on (3). /again: then saved, loaded, and started over.
local kUid = '0d29f3a8-74a8-4458-ad1e-a1609bca6973'
local failed = GetPreference("moho64ui_test_m28_failed", 0)
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local without = HasCommandLineArg("/without")
local minutes = tonumber((GetCommandLineArg("/minutes", 1) or { "3" })[1])
local function Done()
    SetPreference("moho64ui_test_m28_failed", 0)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end
local function upvalue(fn, name)
    for i = 1, 60 do
        local n, v = debug.getupvalue(fn, i)
        if not n then return end
        if n == name then return v end
    end
end

if SessionIsActive() then
    ForkThread(function()
        local round = GetPreference("moho64ui_test_m28_round", 1)
        WaitSeconds(2)
        local options = SessionGetScenarioInfo().Options
        check("the unit cap is the player's", tostring(options.UnitCap), "750")
        check("M28AI's own choices are there only with it", options.M28OvwR ~= nil, not without)
        LOG("TEST note thinking side by side: " .. tostring(options.RemasterThinkApart))
        if HasCommandLineArg("/four") then check("four teams of it think side by side", options.RemasterThinkApart, 'teams2') end
        if HasCommandLineArg("/teams") then check("two teams of it think side by side", options.RemasterThinkApart, 'teams2') end
        local armies = GetArmiesTable().armiesTable
        LOG("TEST note armies: " .. armies[1].nickname .. " | " .. armies[2].nickname .. " | " .. armies[3].nickname)
        if HasCommandLineArg("/chat") then  -- (only its line in the chat, for a picture)
            local seen, tries = false, 0
            while not seen and tries < 300 do
                for _, line in upvalue(import('/lua/ui/game/chat.lua').ReceiveChat, 'chatHistory') or {} do
                    if string.find(line.text, 'maudlin27', 1, true) then seen = true end
                end
                tries = tries + 1
                WaitSeconds(0.1)
            end
            check("its line is in the chat", seen, true)
            WaitSeconds(1)
            Done()
            return
        end
        -- the orders of the commander and, later, of everything of ours: the panel's buttons by name and place
        local Orders = import('/lua/ui/game/orders.lua')
        local map
        local function Panel(what)
            map = rawget(Orders, 'orderCheckboxMap') or upvalue(Orders.SetAvailableOrders, 'orderCheckboxMap') or {}
            local names = {}
            for name, button in map do
                if not IsDestroyed(button) then table.insert(names, name .. (button:IsDisabled() and "-" or "+")) end
            end
            table.sort(names)
            for i, name in names do if string.find(name, "^M28") then check("no button of M28AI's on the player's " .. what, name, nil) end end
            LOG("TEST panel " .. what .. ": " .. table.concat(names, " "))
            return table.getn(names)
        end
        WaitSeconds(10)  -- (the commander has arrived, its orders are there)
        UISelectionByCategory("COMMAND", false, false, false, false)
        WaitSeconds(0.5)
        check("the commander is selected", table.getn(GetSelectedUnits() or {}) > 0, true)
        check("its panel has buttons", Panel("commander") > 4, true)
        local view = import('/lua/ui/game/worldview.lua').viewLeft
        for _, blueprint in { 'url0107', 'url0104', 'ual0307', 'uel0101', 'ura0102', 'ual0001', 'xsl0001', 'uel0301', 'uab5202', 'ueb2305', 'uab4202', 'xeb0104', 'xeb0104', 'xea3204', 'xea3204', 'xrb0104', 'xrb0104', 'uel0401' } do
            local x, y = math.floor((view.Left() + view.Right()) / 2 + 40), math.floor((view.Top() + view.Bottom()) / 2 + 40)
            ConExecuteSave("CreateUnit " .. blueprint .. " 0 " .. x .. " " .. y)
            WaitSeconds(0.4)
            UISelectionByCategory("ALLUNITS", false, false, false, false)
            WaitSeconds(0.1)
            local mine = {}
            for _, unit in GetSelectedUnits() or {} do
                if unit:GetBlueprint().BlueprintId == blueprint then table.insert(mine, unit) end
            end
            SelectUnits(mine)
            WaitSeconds(0.4)
            -- (two of a kind too: two engineering stations have no drone's button)
            if mine[1] then Panel(table.getn(mine) .. " " .. blueprint) else LOG("TEST note no " .. blueprint) end
            SelectUnits(nil)
            WaitSeconds(0.1)
        end
        SelectUnits(nil)
        local till = GetGameTimeSeconds() + minutes * 60
        ConExecute("WLD_GameSpeed 10")
        while GetGameTimeSeconds() < till and not SessionIsGameOver() do WaitSeconds(1) end
        ConExecute("WLD_GameSpeed 0")
        local score = import('/lua/ui/game/score.lua')
        local told, lines = false, 0
        for _, line in upvalue(import('/lua/ui/game/chat.lua').ReceiveChat, 'chatHistory') or {} do
            LOG("TEST note chat: " .. tostring(line.name) .. " " .. tostring(line.text) .. " (" .. table.getn(line.wrappedtext) .. " lines)")
            if string.find(line.text, 'maudlin27', 1, true) then told, lines = true, lines + 1 end
        end
        if round ~= 2 then check("the chat says once whose computer player it is", told and lines, not without and 1) end
        LOG("TEST note the match went to " .. math.floor(GetGameTimeSeconds()) .. " s, round " .. round)
        check("the match ran on", GetGameTimeSeconds() >= till - 1, true)
        SetPreference("moho64ui_test_m28_failed", failed)
        SetPreference("moho64ui_test_m28_round", round + 1)
        SavePreferences()
        if not HasCommandLineArg("/again") or round == 3 then Done() return end
        if round == 1 then
            local file, said = GetSpecialFilePath('Tester', 'm28', 'SaveGame'), nil
            InternalSaveGame(file, 'm28', function(worked) said = worked end)
            for i = 1, 200 do if said == nil then WaitSeconds(0.1) end end
            check("saved", said, true)
            LoadSavedGame(file)
        else
            RestartSession()
        end
    end)
    return
end

ForkThread(function()
    WaitSeconds(0.3)
    local Prefs = import('/lua/user/prefs.lua')
    if not Prefs.ProfilesExist() then Prefs.CreateProfile('Tester') end
    SetPreference("moho64ui_test_m28_round", 1)
    SetPreference("moho64ui_test_m28_failed", 0)
    local types = import('/lua/ui/lobby/aitypes.lua').aitypes
    local Mods = import('/lua/mods.lua')
    check("the mod is here", Mods.AllMods()[kUid] and Mods.AllMods()[kUid].location or nil, '/mods/m28-variant')
    check("the mods window does not offer it", Mods.AllSelectableMods()[kUid], nil)
    local game = table.getn(types)
    local lobby = import('/lua/ui/lobby/lobby.lua')
    -- over the network: the game's own list
    lobby.CreateLobby('None', 0, 'Tester', nil, nil, GetFrame(0), function() end)
    lobby.HostGame("Tester's Game", '/maps/SCMP_009/SCMP_009_scenario.lua', false)
    WaitSeconds(0.5)
    check("a game over the network: the game's own computer players", table.getn(types) .. " " .. types[1].key, game .. " easy")
    lobby.ReturnToMenu()
    WaitSeconds(0.5)
    lobby.CreateLobby('None', 0, 'Tester', nil, nil, GetFrame(0), function() end)
    lobby.HostGame("Tester's Skirmish", '/maps/SCMP_009/SCMP_009_scenario.lua', true)
    WaitSeconds(0.5)
    check("a skirmish: two more, first", table.getn(types) .. " " .. types[1].key .. " " .. types[2].key .. " " .. types[3].key, (game + 2) .. " m28ai m28aie easy")
    local GUI, settings
    for _, f in lobby do
        if type(f) == 'function' then GUI = GUI or upvalue(f, 'GUI'); settings = settings or upvalue(f, 'gameInfo') end
    end
    local function Take(slot, key)
        local name = GUI.slots[slot].name
        for i, k in name.slotKeys do
            if k == key then  -- (as the player's click does it: the list open, the entry clicked)
                name:HandleEvent({ Type = 'ButtonPress', Modifiers = {} })
                WaitFrames(1)
                name._list:OnClick(i - 1)
                WaitFrames(3)
                return
            end
        end
        check("slot " .. slot .. " has " .. key .. " in its list", nil, key)
    end
    local real = upvalue(lobby.RefreshOptionDisplayData, 'gameOptions') or lobby.RefreshOptionDisplayData
    local function Counted()  -- (the line "1 Mod Enabled")
        local shown = upvalue(real, 'formattedOptions')
        for _, line in shown or {} do if line.mod then return true end end
        return false
    end
    lobby.SetGameOption('UnitCap', '750')
    lobby.SetGameOption("CheatsEnabled", "true")  -- (for the units the test makes)
    Take(2, without and 'easy' or 'm28ai')
    Take(3, without and 'easy' or 'm28aie')
    local four = HasCommandLineArg("/four")  -- (four of it, each for itself: from two teams on they think side by side)
    local teams = HasCommandLineArg("/teams")  -- (two teams: the player with one of it against two)
    Take(4, (four or teams) and 'm28ai' or 'adaptive')
    if four then Take(5, 'm28ai') end
    check("the places", settings.PlayerOptions[2].AIPersonality .. " " .. settings.PlayerOptions[3].AIPersonality .. " " .. settings.PlayerOptions[4].AIPersonality,
        without and "easy easy adaptive" or (four or teams) and "m28ai m28aie m28ai" or "m28ai m28aie adaptive")
    if teams then for i, team in { 2, 2, 3, 3 } do settings.PlayerOptions[i].Team = team end end
    check("no mod is counted that the player did not choose", Counted(), false)
    check("nothing is noted in the profile", GetPreference('active_mods_plain') and GetPreference('active_mods_plain')[kUid], nil)
    check("nor for games with FAF", GetPreference('remaster_m28_offered'), nil)
    LOG("TEST note the chosen mods: " .. table.getsize(settings.GameMods or {}))
    SavePreferences()
    local button = GUI.launchGameButton
    button:OnClick({})
end)
