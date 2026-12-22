-- FA Remastered: a saved game's music goes on where it was (/moho64ui/lua/savedgame.lua; docs/ui-saveload.md). The
-- original begins every game with the quiet music, one of its pieces by chance, also a loaded one. This hook (read
-- with the game's /lua/UserMusic.lua as one chunk, so it knows that file's locals) tells the save whether the battle's
-- or the quiet music plays, the battle's count and times, the piece and the place in it; a loaded game's start
-- then plays that instead.

local remasterSaved, remasterFrom = false, false

function RemasterMusicToSave()
    local saved = { battle = BattleStart ~= 0, notify = LastBattleNotify, events = BattleEventCounter }
    -- (without FAF the script's local has another name: ui/data/plain/hook/lua/usermusic.lua tells it)
    local now, playing = rawget(getfenv(1), 'RemasterMusicNow'), nil
    if now then playing = now() else playing = currentMusic end
    if playing then saved.wave, saved.seconds = moho64ui_SoundWhere(playing) end
    return saved
end

-- (called before the loaded game's first frame, which starts the music)
function RemasterMusicFromSave(saved)
    remasterSaved = saved
end

-- (PlayMusic above plays its cue by this name)
local RemasterPlaySound = PlaySound
function PlaySound(cue, prepareOnly)
    local from = remasterFrom
    remasterFrom = false
    return from and from.wave and moho64ui_PlaySoundFrom(cue, from.wave, from.seconds) or RemasterPlaySound(cue, prepareOnly)
end

local RemasterStartPeaceMusic = StartPeaceMusic
function StartPeaceMusic()
    local saved = remasterSaved
    if not saved then return RemasterStartPeaceMusic() end
    remasterSaved, remasterFrom = false, saved
    if saved.battle then StartBattleMusic() else RemasterStartPeaceMusic() end
    -- (the game's ticks go on from the save's)
    LastBattleNotify, BattleEventCounter = saved.notify, saved.events
end
