-- FA Remastered: a campaign session gets the day, night and weather chosen on the briefing (/moho64ui/lua/campaignsky.lua;
-- Chris, 2026-12-07). This file is a hook: the program reads it after the game's own.
local RemasterSetupCampaignSession = SetupCampaignSession
function SetupCampaignSession(scenario, difficulty, inFaction, campaignFlowInfo, isTutorial)
    local session = RemasterSetupCampaignSession(scenario, difficulty, inFaction, campaignFlowInfo, isTutorial)
    import('/moho64ui/lua/campaignsky.lua').AddTo(session.scenarioInfo.Options)
    return session
end

-- `/oneAi` beside `/map <name>` (Takumi's "Try in game"): one opponent, not one in every place: our M28 variant with its mod where it
-- is there (without FAF too since 2027-01-01, as the skirmish setup brings it there: m28plain.lua), else the game's own. The civilians stay.
local RemasterStartCommandLineSession = StartCommandLineSession
function StartCommandLineSession(mapName, isPerfTest)
    if HasCommandLineArg('/oneAi') then
        local m28 = import('/lua/mods.lua').AllMods()['0d29f3a8-74a8-4458-ad1e-a1609bca6973']
        local plain = not DiskGetFileInfo('/lua/version.lua')
        local launch = LaunchSinglePlayerSession
        LaunchSinglePlayerSession = function(session)
            local kept, opponent = {}, false
            for _, army in ipairs(session.teamInfo) do
                local ai = not army.Human and not army.Civilian
                if ai and not opponent then
                    army.AIPersonality = m28 and 'm28ai' or 'adaptive'
                    army.PlayerName = m28 and 'M28AI' or 'AI'
                    army.PlayerColor, army.ArmyColor = 10, 10  -- (the second place's red is too near to the first's)
                end
                if not ai or not opponent then table.insert(kept, army) end
                opponent = opponent or ai
            end
            session.teamInfo = kept
            local options = session.scenarioInfo.Options  -- (what a lobby's game has and M28 reads)
            options.Ratings = options.Ratings or {}
            options.ClanTags = options.ClanTags or {}
            options.UnitCap = '1000'
            if m28 and opponent then  -- (the player may have it on already; twice breaks it)
                local mods = {}
                for _, mod in ipairs(session.scenarioMods or {}) do
                    if mod.uid ~= m28.uid then table.insert(mods, mod) end
                end
                table.insert(mods, m28)
                session.scenarioMods = mods
                if plain then import('/moho64ui/lua/m28plain.lua').Choices(options, true) end
                local lobby = {}  -- (and its own choices, each as a lobby leaves it: without them it plays another way, and some scripts stop)
                local file = m28.location .. '/lua/AI/LobbyOptions/lobbyoptions.lua'
                if DiskGetFileInfo(file) then doscript(file, lobby) end
                for _, option in ipairs(lobby.AIOpts or {}) do
                    local value = option.values[option.default]
                    if type(value) == 'table' then value = value.key end
                    if options[option.key] == nil then options[option.key] = value end
                end
            end
            return launch(session)
        end
    end
    return RemasterStartCommandLineSession(mapName, isPerfTest)
end
