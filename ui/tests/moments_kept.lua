-- A replay's moments kept for the next time (ours: ui/user/replay_moments.h, ui/app/game_session.cpp NewScan). The
-- same replay is opened from the front end by several runs on one user folder (the suite's job moments_kept):
--   /mkcase first   nothing is kept: the scan plays the whole replay (the lab's 1v1, some 30 s), the watched replay held.
--   /mkcase kept    the second time: no scan at all, everything there at the interface's first look.
--                   Then the replay runs to its end: the host compares the game's own moments with them, all the way.
--   /mkcase wrong   the file with one number changed by the suite: taken, found out on the way, and gone at the end.
--   /mkcase cut     the file cut short by the suite: not used, scanned anew.
-- Every run writes what the interface is given, every moment and every stretch of fighting, as "MK ..." lines: the suite
-- compares them between the runs, which must be the same to the last digit.
--   moho64ui --init <init.lua> --prefs <a copy> --stage frontend --no-world --lua ui/tests/moments_kept.lua
--            --game-lua ui/tests/moments_kept.lua --frames 3000000 --log out.log -- /replay <file> /mkcase first
-- Every check logs "TEST ok ..." or "TEST FAIL ..."; the last line is "TEST done: <n> failed".
local function arg(name)
    local a = GetCommandLineArg(name, 1)
    return a and a[1]
end
local file, case = arg("/replay"), arg("/mkcase") or "first"
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function done()
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end

if not rawget(_G, "SessionIsActive") or not SessionIsActive() then
    ForkThread(function()
        WaitSeconds(1)
        check("the replay starts", file and LaunchReplaySession(file) and true or false, true)
        if failed > 0 then done() end
    end)
    return
end

ForkThread(function()
    local at = moho64ui_ReplayTimeline()
    check("the replay has a timeline", at ~= nil, true)
    if not at then return done() end
    local want = case == "kept" or case == "wrong"
    check("at the first look the moments are there without a scan: " .. tostring(want), not at.scanning, want)
    if want then
        check("the length is the scan's", at.scanned, at.ticks)
        check("and there is fighting in it", at.buckets > 10, true)
    end
    SessionRequestPause()
    local frames = 0
    while moho64ui_ReplayTimeline().scanning and frames < 2500000 do
        WaitFrames(1)
        frames = frames + 1
    end
    at = moho64ui_ReplayTimeline()
    check("the moments are through", at.scanning, false)
    check("some were found", at.moments > 0, true)
    LOG(string.format("MK ticks %d moments %d buckets %d", at.ticks, at.moments, at.buckets))
    for i, m in moho64ui_ReplayMoments(1) do
        local names, line = {}, ""
        for k, v in m do
            if type(v) == 'table' then
                local t = {}
                for k2, v2 in v do table.insert(t, tostring(k2) .. "=" .. (type(v2) == 'number' and string.format("%.9g", v2) or tostring(v2))) end
                table.sort(t)
                v = "{" .. table.concat(t, " ") .. "}"
            elseif type(v) == 'number' then
                v = string.format("%.9g", v)
            end
            table.insert(names, tostring(k) .. "=" .. tostring(v))
        end
        table.sort(names)
        LOG("MK moment " .. i .. " " .. table.concat(names, " "))
    end
    for i, f in moho64ui_ReplayFight(1) do
        LOG(string.format("MK fight %d %.9g %.9g %.9g %.9g", i, f.tick, f.damage, f.hits, f.deaths))
    end
    if want then  -- (the game itself played to its end beside them: the host compares)
        SessionResume()
        check("the jump to its end is taken", moho64ui_ReplaySeek(at.ticks) and true or false, true)
        frames = 0
        while (moho64ui_ReplayTimeline().seeking or moho64ui_ReplayTimeline().tick < at.ticks - 1) and frames < 200000 do
            WaitFrames(1)
            frames = frames + 1
        end
        WaitSeconds(60)  -- (a game that was over goes on in paused beats: the stream has them after its last tick)
        check("the replay is at its end", moho64ui_ReplayTimeline().tick >= at.ticks - 1, true)
    end
    done()
end)
