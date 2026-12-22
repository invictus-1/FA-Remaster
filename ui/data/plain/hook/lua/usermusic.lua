-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- The plain script keeps the piece that plays in a local of another name; our hook (a saved game's music) asks for it.
function RemasterMusicNow()
    return Music
end
