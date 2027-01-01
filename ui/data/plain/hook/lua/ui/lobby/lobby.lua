-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- (only for our hook to wrap: the plain lobby makes an AI's data itself, and our own AI does not play without FAF)
function GetAIPlayerData()
    return {}
end

-- Back from the lobby, Escape in the main menu asks about leaving again: the game left the lobby's own answer in place,
-- a script error by then.
do
    local gameReturn = ReturnToMenu
    function ReturnToMenu()
        gameReturn()
        local menu = import('/lua/ui/menus/main.lua')
        if rawget(menu, 'ButtonExit') then import('/lua/ui/uimain.lua').SetEscapeHandler(function() menu.ButtonExit() end) end
    end
end

-- The map played last is gone, or was one of FAF's (both ways to play share the profile): the lobby came up without a map, its
-- preview empty and "missing map" in its chat. The game's own first map then.
do
    local gameHost = HostGame
    function HostGame(name, scenario, ...)
        if scenario and scenario ~= "" and not DiskGetFileInfo(scenario) then
            local first = import('/lua/ui/uiutil.lua').defaultScenario
            if first and DiskGetFileInfo(first) then
                LOG("FA Remastered: the map played last is not here (" .. scenario .. "): " .. first)
                scenario = first
            end
        end
        return gameHost(name, scenario, unpack(arg))
    end
end

-- M28AI's two entries in a skirmish on this PC, and its mod in the match when a place has one of them (/moho64ui/lua/m28plain.lua has it).
-- `Mods` is this file's own name for the game's list of mods: the launch, the loading ahead and the options' text ask it.
do
    local there, M28 = pcall(import, '/moho64ui/lua/m28plain.lua')
    if not there then WARN("FA Remastered: M28AI in the skirmish setup: " .. tostring(M28)) end
    if there then
        local counting = false
        local GameMods = Mods
        Mods = setmetatable({
            GetGameMods = function(selected)
                local mods = GameMods.GetGameMods(selected)
                if selected and singlePlayer and not counting and gameInfo and M28.Plays(gameInfo.PlayerOptions) then return M28.With(mods) end
                return mods
            end,
        }, { __index = GameMods })

        -- ("1 Mod Enabled" is for the mods the player chose)
        local gameOptions = RefreshOptionDisplayData
        function RefreshOptionDisplayData(...)
            counting = true
            local ran, why = pcall(gameOptions, unpack(arg))
            counting = false
            if not ran then error(why, 0) end
        end

        local gameCreate = CreateUI
        function CreateUI(...)
            M28.Offer(import('/lua/ui/lobby/aitypes.lua').aitypes, singlePlayer)
            gameCreate(unpack(arg))
        end

        local gameLaunch = TryLaunch
        function TryLaunch(...)
            if singlePlayer then
                local ran, why = pcall(M28.Choices, gameInfo.GameOptions, M28.Plays(gameInfo.PlayerOptions))
                if not ran then WARN("FA Remastered: M28AI's choices: " .. tostring(why)) end
            end
            return gameLaunch(unpack(arg))
        end
    end
end

-- Teams in the skirmish setup: on the map, by one button, counted (Chris, 2026-12-29). /moho64ui/lua/skirmishteams.lua has it all; here
-- is what it needs of this file's locals. The lobby draws its map's places at the end of every change: so does ours, after it. A player who
-- has never chosen how the start places are given out begins with fixed ones (the game: random), or the map could show nobody; nothing is
-- noted in the profile for it, a game over the network has the game's own.
local remasterTeams, RemasterTeams = pcall(import, '/moho64ui/lua/skirmishteams.lua')
if not remasterTeams then WARN("FA Remastered: teams in the skirmish setup: " .. tostring(RemasterTeams)) end
if remasterTeams then
    local Teams = RemasterTeams
    -- (many slots changed at once: the lobby drawn anew once, at the end, not after each of them)
    local function Together(does)
        local gameUpdate = UpdateGame
        UpdateGame = function() end
        local ran, why = pcall(does)
        UpdateGame = gameUpdate
        UpdateGame()
        if not ran then WARN("FA Remastered: teams in the skirmish setup: " .. tostring(why)) end
    end
    local lobby = {
        Settings = function() return gameInfo end,
        Gui = function() return GUI end,
        Me = function() return FindSlotForID(localPlayerID) end,
        Colour = function(index) return gameColors.PlayerColors[index] end,
        SetTeams = function(teams)
            for slot, team in teams do
                local player = gameInfo.PlayerOptions[slot]
                if player and player.Team ~= team and IsLocallyOwned(slot) then
                    player.Team = team
                    lobbyComm:BroadcastData({ Type = 'PlayerOption', Key = 'Team', Value = team, Slot = slot })
                end
            end
            UpdateGame()
        end,
        SetRandom = function(on)
            Prefs.SetToCurrentProfile('Lobby_Team_Spawn', on and 1 or 2)
            SetGameOption('TeamSpawn', on and 'random' or 'fixed')
        end,
        MoveTo = function(slot)
            local mine = FindSlotForID(localPlayerID)
            if mine and mine ~= slot then
                HostTryMovePlayer(hostID, mine, slot)
            elseif not mine and IsObserver(localPlayerID) then  -- (a map with fewer places made the player an observer)
                HostConvertObserverToPlayer(hostID, localPlayerName, FindObserverSlotForID(localPlayerID), slot)
            end
        end,
        Close = function(slot)
            if gameInfo.ClosedSlots[slot] then HostOpenSlot(hostID, slot) else HostCloseSlot(hostID, slot) end
        end,
        -- (as an entry of a row's own list does it)
        Fill = function(key, name)
            Together(function()
                -- (a map may have more places than there are rows: a player put there could not be seen, nor taken out)
                for slot = 1, math.min(numOpenSlots, LobbyComm.maxPlayerSlots) do
                    if not gameInfo.PlayerOptions[slot] and not gameInfo.ClosedSlots[slot] then
                        HostTryAddPlayer(hostID, slot, LOC(name), false, key, false, false, false)
                    end
                end
            end)
        end,
        Clear = function()
            Together(function()
                for slot = 1, LobbyComm.maxPlayerSlots do
                    local player = gameInfo.PlayerOptions[slot]
                    if player and not player.Human then HostRemoveAI(slot) end
                end
            end)
        end,
    }
    -- (an error in ours leaves the game's own lobby as it was)
    local function Ours(what, does, a, b)
        local ran, why = pcall(does, a, b)
        if not ran then WARN("FA Remastered: teams in the skirmish setup: " .. what .. ": " .. tostring(why)) end
    end

    local gameCreate = CreateUI
    function CreateUI(...)
        gameCreate(unpack(arg))
        if not singlePlayer then return end
        Ours("made", Teams.Attach, lobby)
        if Prefs.GetFromCurrentProfile('Lobby_Team_Spawn') == nil then gameInfo.GameOptions.TeamSpawn = 'fixed' end
    end

    local gamePositions = ShowMapPositions
    function ShowMapPositions(mapCtrl, scenario, numPlayers)
        gamePositions(mapCtrl, scenario, numPlayers)
        if singlePlayer and GUI and GUI.uiCreated then Ours("drawn", Teams.Refresh, lobby, scenario or nil) end
    end
end
