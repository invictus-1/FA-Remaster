-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- (only for our hook to wrap: the plain lobby makes an AI's data itself, and our own AI does not play without FAF)
function GetAIPlayerData()
    return {}
end
