-- A paused replay stepped on by beats (the debugger's step C, first half; ui/user/replay_timeline.cpp StepCommand, the
-- console's remaster_step [n] and the key actions remaster_step_1 / remaster_step_10): in a paused replay a step runs
-- exactly n beats by the timeline's own jump forward and the replay stays paused; two steps asked while the first
-- still runs make the sum of both (the second goes on from the first one's beat); a step while another jump of the
-- timeline runs is refused; a number out of 1..600 is refused; in a replay that plays, and in a live game, nothing
-- happens and the console says "remaster_step: only in a paused replay". Two runs with one preferences folder:
--   record: a live game (--stage setup --session session_ai.lua --seed 7 --game-lua ui/tests/replay_step.lua
--           --frames 6000): the game kept as the replay "moho64_step" once it is 45 s long, then the live game's
--           checks (paused and unpaused), then the run ends itself
--   play:   the front end (--stage frontend --lua ui/tests/replay_step.lua --game-lua ui/tests/replay_step.lua
--           --frames 6000): the kept replay launched as the game's Replay dialog does, and stepped; the run ends itself
-- Every check logs "TEST ok ..." or "TEST FAIL ..."; the last line is "TEST done: <n> failed".
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function WaitFor(cond, frames)
    for i = 1, frames do
        if cond() then return true end
        WaitFrames(1)
    end
    return cond() and true or false
end
local replayName = "moho64_step"
local notHere = "remaster_step: only in a paused replay"

if not rawget(_G, "SessionIsActive") or not SessionIsActive() then
    -- the front end: the kept replay starts as from the game's own Replay dialog
    local profile = import("/lua/user/prefs.lua").GetCurrentProfile().Name
    local file = GetSpecialFilePath(profile, replayName, "Replay")
    ForkThread(function()
        WaitSeconds(1)
        local heard = {}
        AddConsoleOutputReciever(function(text) table.insert(heard, text) end)
        ConExecute("remaster_step")
        check("in the front end: the console's line", table.concat(heard, "|"), notHere)
        local started = LaunchReplaySession(file)
        check("LaunchReplaySession starts the kept replay (" .. tostring(file) .. ")", started, true)
        if not started then
            LOG("TEST done: " .. failed .. " failed")
            ExitApplication()
        end
    end)
    return
end

local heard = {}
AddConsoleOutputReciever(function(text) table.insert(heard, text) end)
local function take()
    local t = heard
    heard = {}
    return table.concat(t, "|")
end
-- the tick once it stands still (a beat on its thread finishes first)
local function settled()
    local last, same = GameTick(), 0
    for i = 1, 120 do
        WaitFrames(1)
        local now = GameTick()
        if now == last then same = same + 1 else same, last = 0, now end
        if same >= 10 then return now end
    end
    return GameTick()
end
local function stepDone(frames)
    WaitFrames(1)
    return WaitFor(function() local s = moho64ui_ReplayTimeline() return s and not s.seeking end, frames)
end

if not SessionIsReplay() then
    -- the live game: kept as a replay once long enough, then the step's refusals here
    ForkThread(function()
        check("a live game: no replay timeline", moho64ui_ReplayTimeline(), nil)
        WaitFor(function() return GameTick() >= 450 end, 5400)
        check("the live game ran 45 s", GameTick() >= 450, true)
        local profile = import("/lua/user/prefs.lua").GetCurrentProfile().Name
        CopyCurrentReplay(profile, replayName)
        local kept = GetSpecialFileInfo(profile, replayName, "Replay")
        check("the game kept as the replay " .. replayName, kept and kept.SizeBytes > 100, true)
        take()
        -- unpaused: the console's line, and the game goes on as it would
        ConExecute("remaster_step")
        check("a live game that plays: the console's line", take(), notHere)
        -- paused: the console's line, and not a beat runs
        SessionRequestPause()
        check("the live game pauses", WaitFor(function() return SessionIsPaused() end, 120), true)
        local t0 = settled()
        ConExecute("remaster_step 10")
        check("a paused live game: the console's line", take(), notHere)
        WaitFrames(60)
        check("a paused live game: no beat ran", GameTick(), t0)
        SessionResume()
        LOG("TEST done: " .. failed .. " failed")
        ExitApplication()
    end)
    return
end

-- the replay
ForkThread(function()
    check("the game is a replay", SessionIsReplay(), true)
    check("the host has the replay's timeline", WaitFor(function() return moho64ui_ReplayTimeline() ~= nil end, 300), true)
    check("the replay plays to beat 60", WaitFor(function() return GameTick() >= 60 end, 1200), true)
    -- playing: nothing happens, the console says so
    take()
    ConExecute("remaster_step")
    check("a replay that plays: the console's line", take(), notHere)
    check("a replay that plays: no jump begun", moho64ui_ReplayTimeline().seeking, false)
    check("and it plays on", SessionIsPaused(), false)

    SessionRequestPause()
    check("the replay pauses", WaitFor(function() return SessionIsPaused() end, 120), true)
    local t = settled()
    LOG("TEST note the replay paused at beat " .. t .. " of " .. moho64ui_ReplayTimeline().ticks)

    -- one beat
    ConExecute("remaster_step")
    check("remaster_step: nothing said", take(), "")
    stepDone(120)
    check("remaster_step: exactly one beat", settled(), t + 1)
    check("and the replay still paused", SessionIsPaused(), true)
    WaitFrames(30)
    check("and it stays where it is", GameTick(), t + 1)
    t = t + 1

    -- ten beats
    ConExecute("remaster_step 10")
    stepDone(120)
    check("remaster_step 10: exactly ten beats", settled(), t + 10)
    check("and the replay still paused", SessionIsPaused(), true)
    t = t + 10

    -- two steps asked at once, and a second asked while the first still runs: the sum of both
    ConExecute("remaster_step 1")
    ConExecute("remaster_step 10")
    stepDone(120)
    check("two steps asked in one frame (1 and 10): eleven beats", settled(), t + 11)
    t = t + 11
    ConExecute("remaster_step 150")
    WaitFrames(1)
    local s = moho64ui_ReplayTimeline()
    LOG("TEST note one frame into a step of 150: at beat " .. GameTick() .. ", " .. (s.seeking and "still running" or "done"))
    check("a step of 150 still runs one frame later (at most 50 beats a frame)", s.seeking, true)
    ConExecute("remaster_step 1")
    stepDone(240)
    check("a step asked while one runs (150, then 1): 151 beats", settled(), t + 151)
    check("and the replay still paused", SessionIsPaused(), true)
    t = t + 151

    -- refused: a number out of range, a word; a jump of the timeline under way
    take()
    ConExecute("remaster_step 0")
    ConExecute("remaster_step 601")
    ConExecute("remaster_step ten")
    check("out of range or not a number: refused, said three times", take(),
        "remaster_step [n]: n is a number of beats from 1 to 600|remaster_step [n]: n is a number of beats from 1 to 600|remaster_step [n]: n is a number of beats from 1 to 600")
    WaitFrames(20)
    check("and no beat ran", GameTick(), t)
    check("the timeline's own jump forward 100 beats", moho64ui_ReplaySeek(t + 100), true)
    ConExecute("remaster_step")
    check("a step while the timeline's jump runs: refused", take(), "remaster_step: a jump of the replay timeline is under way")
    stepDone(240)
    check("the timeline's jump lands at its beat (the step added nothing)", settled(), t + 100)
    check("and the replay still paused", SessionIsPaused(), true)
    t = t + 100

    -- the key actions: their commands, their names
    local KeyMapper = import("/lua/keymap/keymapper.lua")
    local one, ten = KeyMapper.GetKeyActions()['remaster_step_1'], KeyMapper.GetKeyActions()['remaster_step_10']
    check("the key action remaster_step_1", one and one.action, "remaster_step 1")
    check("the key action remaster_step_10", ten and ten.action, "remaster_step 10")
    check("their names", KeyMapper.GetActionName('remaster_step_1') .. " / " .. KeyMapper.GetActionName('remaster_step_10'),
        "Replay paused: step on 1 beat / Replay paused: step on 10 beats (1 second)")
    check("their keys in the host's key map", tostring(moho64ui_KeyMapAction("Ctrl-RightBracket")) .. " / " .. tostring(moho64ui_KeyMapAction("Ctrl-Shift-RightBracket")),
        "remaster_step 1 / remaster_step 10")
    ConExecute(ten.action)
    stepDone(120)
    check("the key action's command steps ten beats", settled(), t + 10)
    t = t + 10

    -- resumed: plays on; a step now does nothing
    SessionResume()
    check("the replay resumes", WaitFor(function() return not SessionIsPaused() end, 120), true)
    take()
    ConExecute("remaster_step 5")
    check("resumed: the console's line", take(), notHere)
    check("resumed: no jump begun", moho64ui_ReplayTimeline().seeking, false)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
