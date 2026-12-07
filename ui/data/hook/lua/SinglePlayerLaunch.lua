-- FA Remastered: a campaign session gets the day, night and weather chosen on the briefing (/moho64ui/lua/campaignsky.lua;
-- Chris, 2026-12-07). This file is a hook: the program reads it after the game's own.
local RemasterSetupCampaignSession = SetupCampaignSession
function SetupCampaignSession(scenario, difficulty, inFaction, campaignFlowInfo, isTutorial)
    local session = RemasterSetupCampaignSession(scenario, difficulty, inFaction, campaignFlowInfo, isTutorial)
    import('/moho64ui/lua/campaignsky.lua').AddTo(session.scenarioInfo.Options)
    return session
end
