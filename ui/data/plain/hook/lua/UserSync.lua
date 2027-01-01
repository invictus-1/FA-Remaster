-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- A loaded game's first news has none of the lists the simulation makes at each beat, and the plain script walks them
-- without looking. (The lists of its /lua/SimSync.lua.)
local RemasterPlainOnSync = OnSync
function OnSync()
    for _, list in {'CameraRequests', 'Sounds', 'Voice', 'GameResult', 'PlayerQueries', 'QueryResults', 'Score', 'UnitData', 'ReleaseIds'} do
        if not Sync[list] then Sync[list] = {} end
    end
    -- (M28AI's lines in the chat: the plain script has no reader for them; another mod that wants one brings its own)
    local said = Sync.AIChat
    RemasterPlainOnSync()
    if said and import('/moho64ui/lua/m28plain.lua').InMatch() then import('/moho64ui/lua/aichat.lua').Show(said) end
end
