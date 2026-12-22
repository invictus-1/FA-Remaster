-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- A loaded game's first news has none of the lists the simulation makes at each beat, and the plain script walks them
-- without looking.
local RemasterPlainOnSync = OnSync
function OnSync()
    for _, list in {'Sounds', 'UnitData', 'ReleaseIds'} do
        if not Sync[list] then Sync[list] = {} end
    end
    return RemasterPlainOnSync()
end
