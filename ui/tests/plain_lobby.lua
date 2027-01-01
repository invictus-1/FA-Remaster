-- The plain game's lobby (no FAF) with our game options, as a player uses it: Game Options opens, two of our options and
-- the map are changed, OK keeps all three, a second visit shows them, and the game started has them.
--   moho64ui --files plain --stage frontend --no-world --lua ui/tests/plain_lobby.lua --session-out game.lua --frames 900
-- The table the launch wrote is asked by the caller (RemasterWeather = storm, RemasterDayLength = 60, UnitCap = 10000, RemasterFreeCap = walls_storage, FogOfWar = unexplored, the map).
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end

local function Walk(control, does)
    if not control or IsDestroyed(control) then return end
    does(control)
    if control.ApplyFunction then control:ApplyFunction(function(c) if c ~= control then does(c) end end) end
end

-- the button of a label below the screen's root, the newest made
local function Button(text)
    local found
    Walk(GetFrame(0), function(c)
        if c.label and c.OnClick and c.label.GetText and c.label:GetText() == LOC(text) then found = c end
    end)
    return found
end

-- the options list of the open dialog, and the row that shows an option of a key's value
local function List()
    local found
    Walk(GetFrame(0), function(c) if c.CalcVisible and c.ScrollSetTop and c.GetScrollValues then found = c end end)
    return found
end
local function Row(list, value, other)
    for top = 0, 40 do
        list:ScrollSetTop('Vert', top)
        local found
        Walk(list, function(c)
            if c.keyMap and c.keyMap[value] and c.keyMap[other] and not c:IsHidden() then found = c end
        end)
        if found then return found end
    end
end

ForkThread(function()
    WaitSeconds(0.3)
    do
        local Prefs = import('/lua/user/prefs.lua')
        if not Prefs.ProfilesExist() then Prefs.CreateProfile('Tester') end
        -- (the mods chosen with FAF are not touched by the choice made here)
        SetPreference('active_mods', { ['chosen-with-faf'] = true })
        local Mods = import('/lua/mods.lua')
        check("the mods chosen with FAF are not on here", Mods.GetSelectedMods()['chosen-with-faf'], nil)
        Mods.AllMods()
        Mods.SetSelectedMods({})
        check("the mods chosen with FAF stay chosen", (GetPreference('active_mods') or {})['chosen-with-faf'], true)

        local lobby = import('/lua/ui/lobby/lobby.lua')
        lobby.CreateLobby('None', 0, 'Tester', nil, nil, GetFrame(0), function() end)
        lobby.HostGame("Tester's Skirmish", '/maps/SCMP_009/SCMP_009_scenario.lua', true)
        WaitSeconds(0.5)
        local open = Button("<LOC map_sel_0000>Game Options")
        check("the lobby is up", open ~= nil, true)

        -- (the plain lobby looks for help texts by these names; without one it shows "No Description" and warns)
        do
            local Tooltips = import('/lua/ui/help/tooltips.lua').Tooltips
            local ours, lacking = 0, ""
            local function has(name)
                local t = Tooltips[name]
                if not (t and t.title and t.title ~= "" and t.description and t.description ~= "") then lacking = lacking .. " " .. name end
            end
            for _, option in import('/lua/ui/lobby/lobbyOptions.lua').globalOpts do
                if string.find(option.key, '^Remaster') then
                    ours = ours + 1
                    has(option.pref)
                    for _, value in option.values do has('lob_' .. option.key .. '_' .. value.key) end
                elseif option.key == 'UnitCap' or option.key == 'FogOfWar' then  -- (the game's own, with values of ours)
                    for _, value in option.values do has('lob_' .. option.key .. '_' .. value.key) end
                end
            end
            check("each of our game options and values has its help text", tostring(ours > 5) .. lacking, "true")
        end

        open:OnClick()
        WaitSeconds(0.3)
        local list = List()
        check("Game Options is up", list ~= nil, true)
        local length = Row(list, '45', 'still')
        check("Length of Day is there with its default, 20 minutes", length and length:GetItem(), length and length.keyMap['20'])
        length:OnClick(length.keyMap['60'], '')
        local weather = Row(list, 'storm', 'fog')
        weather:OnClick(weather.keyMap['storm'], '')
        local cap = Row(list, '10000', '250')
        cap:OnClick(cap.keyMap['10000'], '')
        local walls = Row(list, 'walls_storage', 'count')
        check("Walls and Storage in the Unit Cap is there, counting unless chosen", walls and walls:GetItem(), walls and walls.keyMap['count'])
        walls:OnClick(walls.keyMap['walls_storage'], '')
        local fog = Row(list, 'unexplored', 'explored')
        check("Fog of War has black ground as a choice, the game's own default stays", fog and fog:GetItem(), fog and fog.keyMap['explored'])
        fog:OnClick(fog.keyMap['unexplored'], '')
        local victory = Row(list, 'sandbox', 'demoralization')  -- (alone in the lobby: only a sandbox game may start)
        victory:OnClick(victory.keyMap['sandbox'], '')
        local maps
        Walk(GetFrame(0), function(c) if c.OnClick and c.GetItemCount and c.GetSelection and c:GetItemCount() > (maps and maps:GetItemCount() or 0) then maps = c end end)
        check("the list of maps is there", maps ~= nil, true)
        local before = Prefs.GetFromCurrentProfile('LastScenario')
        for row = 0, maps:GetItemCount() - 1 do  -- (one of the game's own maps, whatever maps the player has)
            if maps:GetItem(row) == "Theta Passage" then maps:OnClick(row, true) end
        end
        Button("<LOC _OK>"):OnClick()
        WaitSeconds(0.3)
        local chosen = Prefs.GetFromCurrentProfile('LastScenario')
        check("OK took the other map", chosen ~= nil and chosen ~= before, true)
        check("the dialog is closed", IsDestroyed(list), true)
        LOG("TEST note the map is " .. tostring(chosen))
        check("the weather is kept", Prefs.GetFromCurrentProfile('Lobby_RemasterWeather') ~= nil, true)

        Button("<LOC map_sel_0000>Game Options"):OnClick()
        WaitSeconds(0.3)
        list = List()
        weather = Row(list, 'storm', 'fog')
        check("a second visit shows the storm", weather:GetItem(), weather.keyMap['storm'])
        cap = Row(list, '10000', '250')
        check("and the unit cap of 10000", cap:GetItem(), cap.keyMap['10000'])
        Button("<LOC _Cancel>"):OnClick()
        WaitSeconds(0.3)
        Button("<LOC lobui_0212>Launch"):OnClick()
    end
    LOG("TEST done: " .. failed .. " failed")
end)
