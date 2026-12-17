-- FA Remastered: what the simulation tells the interface only once is kept for a saved game
-- (/moho64ui/lua/savedgame.lua; docs/ui-saveload.md: the scripts' own OnPostLoad does not tell it again).
local RemasterSavedOnSync = OnSync
local RemasterSavedFields = {'Restrictions', 'NewPlayableArea', 'StartPositions', 'GameHasAIs', 'MaxPingMarkers', 'CampaignMode'}
moho64ui_keptSync = {}
function OnSync()
    for _, field in RemasterSavedFields do
        if Sync[field] ~= nil then moho64ui_keptSync[field] = Sync[field] end
    end
    if Sync.ObjectiveTimer ~= nil then
        moho64ui_keptTimer = Sync.ObjectiveTimer and {left = Sync.ObjectiveTimer, at = GameTick()}
    end
    if Sync.PlayMFDMovie then moho64ui_keptMovie = {movie = Sync.PlayMFDMovie, text = Sync.VideoText} end
    if Sync.RecallRequest and Sync.RecallRequest.CannotRequest ~= nil then moho64ui_recallTold = true end
    -- (a loaded game's news, the scripts' OnPostLoad)
    if Sync.RemasterLoaded then import('/moho64ui/lua/savedgame.lua').News(Sync) end
    return RemasterSavedOnSync()
end
