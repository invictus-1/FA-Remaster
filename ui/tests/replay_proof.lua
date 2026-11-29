-- The replay proof (ours; the debugger's step A, Chris 2026-11-28; ui/app/game_session.h ReplayProof, the engine's
-- light fingerprint src/sim/fingerprint.h GameFingerprint): every game that writes its replay writes
-- <replay>.gfp beside it; a replay with one beside it compares as it plays; moho64ui_ReplayProof("state") says how it
-- stands and the replay timeline's line shows it (ui/data/lua/timeline.lua ProofLine). The case after "--":
--   record:  a live game (--stage setup --session session_ai.lua --seed 7 --game-lua ui/tests/replay_proof.lua
--            --frames 6000 -- /proofcase record): the proof writes LastGame.SCFAReplay.gfp; at 45 s the game is kept as
--            the replay "moho64_proof" (its .gfp beside it); at 50 s a report by hand (report.lua's Write: the .gfp in
--            the zip); at 60 s the run ends itself (the program's end: the file's end mark)
--   off:     a live game as record's with the proof off (-- /proofcase off /proofoff <why>: "switch" with
--            MOHO64UI_NO_REPLAY_PROOF=1, "option" after the option was set to 0): mode "off" and why; no
--            LastGame.SCFAReplay.gfp (one of an earlier game in that folder is removed)
--   play:    the front end (--stage frontend --lua ... --game-lua ... -- /proofcase play): LastGame launched; at beat
--            200 identical; paused, a step of 10 beats: identical; a jump back to beat 100 (the replay starts over):
--            identical, the totals counted afresh; a jump to the end: identical at its last beat, the file ended in
--            order; the timeline's line "Proof: identical so far (beat <n>)" in the bar's grey
--   damaged: the front end (-- /proofcase damaged /proofbeat <tick>): "moho64_proof_bad" (the runner's copy of LastGame,
--            its .gfp's total of that tick flipped): at the end it differs from that tick, the line amber "Proof:
--            differs from beat <tick>"; a jump back keeps the parting as the verdict (kept)
--   cut:     the front end (-- /proofcase cut /proofbeat <tick>): "moho64_proof_cut" (its .gfp cut in the middle of a
--            record after the total of that tick): identical as far as it goes, "compared up to m:ss", not a "differs"
--   report:  the front end (-- /proofcase report): the record's report opened (moho64ui_ReportFile "open"): its .gfp
--            beside the opened replay; that replay, once Open a Report's own jump has arrived, played to its end:
--            identical up to the record's end (the report was made while the game ran: no end mark)
--   head:    the front end (-- /proofcase head): "moho64_proof_head", its .gfp cut inside its header: mode "none", why
--   short:   a live game of another seed run to beat 100 (-- /proofcase short)
--   other:   the front end (-- /proofcase other): "moho64_proof_other" (the record's replay with the short game's .gfp
--            beside it): "the record is of another game, not a proof", same nil
--   older:   the front end (-- /proofcase older): "moho64_proof_form1", a FORM 1 file of an earlier build beside its
--            replay (the runner's fixture): compared as any, identical, the tooltip notes the older build
--   build:   the front end (-- /proofcase build): "moho64_proof_build", the record's form 2 file with its stamp changed
--            in a copy: "record from another build, not a proof", same nil, both stamps in the tooltip
--   (record also gives three failing sim callbacks at about ticks 460, 470 and 480: the runner checks the report's
--   warnings.txt and README for them, check_warnings.py)
--   options: the front end (--stage setup --lua ... -- /proofcase options): the Options' Interface tab, the row Replay
--            Proof under Crash Reports, On by default; left open (for a picture)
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
local function Exists(file)
    local f = file and io.open(file, "rb")
    if not f then return false end
    local size = f:seek("end")
    f:close()
    return size and size > 0
end
local function Arg(name) return (GetCommandLineArg(name, 1) or {})[1] end
local case = Arg("/proofcase")
local failedKey = "moho64ui_test_replay_proof_failed"
local phaseKey = "moho64ui_test_replay_proof_phase"
local P = function() return moho64ui_ReplayProof("state") or {} end
local function Line(p) return "mode " .. tostring(p.mode) .. ", kind " .. tostring(p.kind) .. ", same " .. tostring(p.same) ..
    ", beat " .. tostring(p.beat) .. ", compared " .. tostring(p.ticksCompared) .. ", file to " .. tostring(p.fileTicks) ..
    (p.fileEnded and " (ended)" or " (cut)") .. ", other " .. tostring(p.other) .. ", kept " .. tostring(p.kept) ..
    ", made " .. tostring(p.ticksMade) .. " mean " .. string.format("%.4f", p.meanMs or 0) .. " ms worst " .. string.format("%.4f", p.worstMs or 0) ..
    " ms; verdict: " .. tostring(p.verdict) end
local function Finish()
    SetPreference(phaseKey, nil)
    SetPreference(failedKey, nil)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end
local function Replays(profile, name) return GetSpecialFilePath(profile, name, "Replay") end

-- ===== the front end: the replay to play =====
if (not rawget(_G, "SessionIsActive") or not SessionIsActive()) and case == "options" then
    -- the Options' Interface tab: the row Replay Proof right under Crash Reports, On by default, its tip; scrolled to
    -- it and left open for the picture (the run ends by its --frames)
    ForkThread(function()
        WaitSeconds(0.5)
        local O = import('/lua/options/options.lua')
        local Dialog = import('/lua/ui/dialogs/options.lua')
        local logic = import('/lua/options/optionslogic.lua')
        local items, at = O.options.ui.items, false
        for i, item in items do if item.key == 'remaster_replay_proof' then at = i end end
        check("the Interface tab has the row Replay Proof", at ~= false, true)
        local item = at and items[at] or {}
        check("right under Crash Reports", at and items[at - 1] and items[at - 1].key, 'remaster_crash_reports')
        check("its title", item.title, "Replay Proof")
        check("a toggle, On by default", tostring(item.type) .. " " .. tostring(item.default), "toggle 1")
        check("its tip says what it is for", string.find(item.tip or "", "^Writes a small file beside each replay so that a replay or a report can be proven to play back exactly") ~= nil, true)
        Dialog.CreateDialog(GetFrame(0))
        local buttons = Dialog.RemasterOptionsTabButtons(GetFrame(0))
        for _, b in buttons do if b.tabData == O.options.ui then b:OnClick() end end
        WaitFrames(2)
        local function Row(key)
            local row = false
            GetFrame(0):ApplyFunction(function(control)
                if not row and control._label and control._label._tipText == key then row = control end
            end)
            return row
        end
        local any = Row(items[1].key)
        local grid = any and any:GetParent()
        if grid and grid.ScrollSetTop then grid:ScrollSetTop('Vert', math.max(0, at - 6)) end
        WaitFrames(2)
        local row = Row('remaster_replay_proof')
        check("scrolled to it: the row shows", row ~= false, true)
        local found = logic.FindOptionItem('remaster_replay_proof')
        local combo = found and found.control
        check("it shows On", combo and combo.keyMap and combo.keyMap[combo:GetItem()], 1)
        LOG("TEST done: " .. failed .. " failed")
    end)
    return
end

if not rawget(_G, "SessionIsActive") or not SessionIsActive() then
    local profile = import("/lua/user/prefs.lua").GetCurrentProfile().Name
    ForkThread(function()
        WaitSeconds(1)
        local p = moho64ui_ReplayProof and moho64ui_ReplayProof("state")
        check("the front end: moho64ui_ReplayProof is there, no game: mode none", p and p.mode, "none")
        SetPreference(phaseKey, nil)
        local file
        if case == "play" then
            file = Replays(profile, "LastGame")
        elseif case == "damaged" then
            file = Replays(profile, "moho64_proof_bad")
        elseif case == "cut" then
            file = Replays(profile, "moho64_proof_cut")
        elseif case == "head" then
            file = Replays(profile, "moho64_proof_head")
        elseif case == "other" then
            file = Replays(profile, "moho64_proof_other")
        elseif case == "older" then
            file = Replays(profile, "moho64_proof_form1")
        elseif case == "build" then
            file = Replays(profile, "moho64_proof_build")
        elseif case == "report" then
            local list = moho64ui_ReportFile("list") or {}
            local game = false
            for _, r in list do if r.replay then game = r end end
            check("the record's report is listed, with its game", game and game.replay, true)
            local why
            file, why = moho64ui_ReportFile("open", game and game.name or "")
            check("it opens", type(file), "string")
            LOG("TEST note the report opened into " .. tostring(file) .. " " .. tostring(why))
            check("its replay proof is beside the opened replay", Exists(type(file) == 'string' and file .. ".gfp"), true)
        end
        check("a case is named (" .. tostring(case) .. ")", file ~= nil, true)
        check("its .gfp is there (" .. tostring(file) .. ".gfp)", Exists(file and file .. ".gfp"), true)
        SetPreference(failedKey, failed)
        local started = file and LaunchReplaySession(file)
        check("LaunchReplaySession starts it", started, true)
        if not started then Finish() end
    end)
    return
end

local Timeline = import("/moho64ui/lua/timeline.lua")
local profile = import("/lua/user/prefs.lua").GetCurrentProfile().Name

-- ===== a live game =====
if not SessionIsReplay() then
    ForkThread(function()
        check("a live game: no replay timeline", moho64ui_ReplayTimeline(), nil)
        local p = P()
        local last = Replays(profile, "LastGame")
        if case == "off" then
            local why = Arg("/proofoff")
            check("the proof is off", p.mode, "off")
            check("and says why (" .. tostring(why) .. ")", p.why, why == "switch" and "MOHO64UI_NO_REPLAY_PROOF is set" or "the option Replay Proof is off")
            WaitFor(function() return GameTick() >= 100 end, 1200)
            check("the game runs (beat 100)", GameTick() >= 100, true)
            check("its replay is written", Exists(last), true)
            check("no LastGame.SCFAReplay.gfp beside it", Exists(last .. ".gfp"), false)
            Finish()
            return
        end
        if case == "short" then  -- (a second game of another seed: its .gfp is laid beside the first game's replay)
            check("the proof writes", p.mode, "writing")
            WaitFor(function() return GameTick() >= 100 end, 1200)
            check("the game runs (beat 100)", GameTick() >= 100, true)
            Finish()
            return
        end
        check("a case is named (record)", case, "record")
        check("the proof writes", p.mode, "writing")
        check("beside the replay: <replay>.gfp", type(p.file) == 'string' and string.lower(string.gsub(p.file, "\\", "/")) ==
            string.lower(string.gsub(last .. ".gfp", "\\", "/")), true)
        LOG("TEST note writing " .. tostring(p.file))
        check("the game runs to 45 s", WaitFor(function() return GameTick() >= 450 end, 5400), true)
        p = P()
        check("at 45 s: still writing, its beat the game's", p.mode .. " " .. tostring(p.beat >= 449), "writing true")
        check("totals made: one every second tick (about 225)", p.ticksMade >= 200 and p.ticksMade <= 240, true)
        LOG("TEST note at 45 s: " .. Line(p))
        check("the file has content", Exists(p.file), true)
        CopyCurrentReplay(profile, "moho64_proof")
        check("kept as moho64_proof: its .gfp went with it", Exists(Replays(profile, "moho64_proof") .. ".gfp"), true)
        -- three failing sim callbacks at known ticks (FAF's SimCallbacks.Rebuild given no arguments: it indexes its nil
        -- `data`, and the sim says "Error running sim lua callback function 'Rebuild':"), for the report's warnings.txt
        -- (the runner reads it)
        local at = {}
        for _, t in { 460, 470, 480 } do
            WaitFor(function() return GameTick() >= t end, 1200)
            table.insert(at, tostring(GameTick()))
            SimCallback({ Func = 'Rebuild' })
        end
        LOG("TEST note the callback errors at ticks: " .. table.concat(at, " "))
        WaitFor(function() return GameTick() >= 500 end, 1200)
        local Report = import("/moho64ui/lua/report.lua")
        local zip = Report.Write("the replay proof's test", GetGameTimeSeconds())
        check("a report by hand is written", type(zip) == 'string' and string.find(zip, "remaster_report_", 1, true) ~= nil, true)
        LOG("TEST note the report: " .. tostring(zip))
        WaitFor(function() return GameTick() >= 600 end, 1200)
        p = P()
        LOG("TEST note at 60 s: " .. Line(p))
        check("the cost: mean under 0.3 ms a tick", p.meanMs < 0.3, true)
        Finish()  -- (the program's end: the session's end writes the file's end mark)
    end)
    return
end

-- ===== the replay =====
local phase = GetPreference(phaseKey)
failed = GetPreference(failedKey) or 0
local function settled()
    local last, same = GameTick(), 0
    for i = 1, 240 do
        WaitFrames(1)
        local now = GameTick()
        if now == last then same = same + 1 else same, last = 0, now end
        if same >= 10 then return now end
    end
    return GameTick()
end
local function jumpDone(frames)
    WaitFrames(2)
    return WaitFor(function() local s = moho64ui_ReplayTimeline() return s and not s.seeking end, frames)
end
local function lineNow()  -- (the timeline's line once it has looked again: every 10th frame)
    WaitFrames(12)
    return Timeline.State.proof or "", Timeline.State.proofColor
end
local grey, amber = 'ffa0a0a0', 'ffe8c048'
local function toEnd(short)  -- (short: that many beats before the end, so that the game's end does not take the screen)
    local s = moho64ui_ReplayTimeline()
    local to = s and s.ticks - (short or 0)
    check("a jump to the replay's end (" .. tostring(to) .. " of " .. tostring(s and s.ticks) .. ")", s and moho64ui_ReplaySeek(to), true)
    jumpDone(3000)
    if short then  -- (held there: the picture at the run's end shows the bar, not the game's end)
        SessionRequestPause()
        WaitFor(function() return SessionIsPaused() end, 120)
    end
    return settled(), s and s.ticks
end

ForkThread(function()
    check("the game is a replay", SessionIsReplay(), true)
    check("the host has its timeline", WaitFor(function() return moho64ui_ReplayTimeline() ~= nil end, 300), true)
    check("the timeline's bar is made", WaitFor(function() return Timeline.State.created ~= false and Timeline.Controls.proof ~= nil end, 300), true)
    local p = P()
    if case ~= "head" then check("the replay is compared", p.mode, "comparing") end
    if case == "play" and phase == nil then
        check("it plays to beat 200", WaitFor(function() return GameTick() >= 200 end, 1800), true)
        p = P()
        LOG("TEST note at beat 200: " .. Line(p))
        check("at beat 200: the same game", p.same, true)
        check("the kind: same", p.kind, "same")
        check("its verdict, the engine's words", string.find(p.verdict or "", "^replays to the same game %(%d+ ticks compared%)$") ~= nil, true)
        check("about one total every second tick", p.ticksCompared >= 95 and p.ticksCompared <= 105, true)
        check("a form 2 file, written by this very build (its stamp), every 2nd tick",
            tostring(p.fileForm) .. " " .. tostring(p.fileBuild == p.ownBuild and p.ownBuild ~= "") .. " " .. tostring(p.fileEvery), "2 true 2")
        LOG("TEST note the build stamp: " .. tostring(p.ownBuild))
        check("not an older build's", p.older, false)
        local text, colour = lineNow()
        check("the line: identical so far", string.find(text, "^Proof: identical so far %(beat %d+%)$") ~= nil, true)
        check("in the bar's grey", colour, grey)
        -- paused, a step of ten beats
        SessionRequestPause()
        WaitFor(function() return SessionIsPaused() end, 120)
        local t = settled()
        ConExecute("remaster_step 10")
        jumpDone(240)
        check("a step of 10 beats", settled(), t + 10)
        p = P()
        check("after the step: the same game", p.same, true)
        check("its beat the step's", p.beat, t + 10)
        -- a jump back: the replay starts over (this interface goes; the next one goes on below)
        SetPreference(phaseKey, "back")
        SetPreference(failedKey, failed)
        LOG("TEST note before the jump back: " .. Line(p))
        check("a jump back to beat 100", moho64ui_ReplaySeek(100), true)
        return
    end
    if case == "play" and phase == "back" then
        check("the jump back arrives", jumpDone(3000), true)
        local t = settled()
        p = P()
        LOG("TEST note after the jump back: " .. Line(p))
        check("at beat 100", t, 100)
        check("after the restart: the same game, no false differs", p.same, true)
        check("the totals counted afresh from the file's start (51 to beat 100)", p.ticksCompared, 51)
        local text = lineNow()
        check("the line after the jump back", text, "Proof: identical so far (beat 100)")
        local at, ticks = toEnd()
        p = P()
        LOG("TEST note at the end: " .. Line(p))
        check("at its last beat", at, ticks)
        check("at the end: the same game", p.same, true)
        check("the file ended in order there", tostring(p.fileEnded) .. " " .. tostring(p.fileTicks >= ticks - 2), "true true")
        text = lineNow()
        check("the line at the end names its beat", string.find(text, "^Proof: identical so far %(beat [%d,]+%)$") ~= nil, true)
        LOG("TEST note the line: " .. text)
        WaitFrames(30)
        Finish()
        return
    end
    if case == "damaged" then
        local beat = tonumber(Arg("/proofbeat"))
        if phase == nil then
            local at, ticks = toEnd()
            p = P()
            LOG("TEST note at the end: " .. Line(p))
            check("damaged: it differs", p.same, false)
            check("the kind: parts", p.kind, "parts")
            check("from the tick whose total was flipped (" .. tostring(beat) .. ")", p.differsAt, beat)
            check("the engine's words name it", string.find(p.verdict or "", "^parts from the played game between tick " .. (beat - 2) .. " and " .. beat) ~= nil, true)
            local text, colour = lineNow()
            check("the line: differs from that beat", string.find(text, "^Proof: differs from beat ") ~= nil, true)
            check("in amber", colour, amber)
            LOG("TEST note the line: " .. text .. " / tip: " .. tostring(Timeline.State.proofTip))
            SetPreference(phaseKey, "back")
            SetPreference(failedKey, failed)
            check("a jump back to beat 50", moho64ui_ReplaySeek(50), true)
            return
        end
        check("the jump back arrives", jumpDone(3000), true)
        settled()
        p = P()
        LOG("TEST note after the jump back: " .. Line(p))
        check("after the jump back the parting stays the verdict", tostring(p.same) .. " " .. tostring(p.kept) .. " " .. tostring(p.differsAt), "false true " .. beat)
        local text, colour = lineNow()
        check("and the line still says so, amber", string.find(text, "^Proof: differs from beat ") ~= nil and colour == amber, true)
        WaitFrames(30)
        Finish()
        return
    end
    if case == "cut" then
        local beat = tonumber(Arg("/proofbeat"))
        local at, ticks = toEnd(10)
        p = P()
        LOG("TEST note at the end: " .. Line(p))
        check("cut: the file's last whole total (" .. tostring(beat) .. ")", p.fileTicks, beat)
        check("no end mark", p.cut, true)
        check("not a differs: the same as far as it goes", p.same, true)
        check("the totals compared are the file's (" .. (beat / 2 + 1) .. ")", p.ticksCompared, beat / 2 + 1)
        local text, colour = lineNow()
        check("the line: compared up to the file's end", string.find(text, "^Proof: identical, compared up to %d+:%d%d$") ~= nil, true)
        check("in the bar's grey", colour, grey)
        LOG("TEST note the line: " .. text)
        WaitFrames(30)
        Finish()
        return
    end
    if case == "head" then
        p = P()
        LOG("TEST note: " .. Line(p) .. "; why: " .. tostring(p.why))
        check("cut inside its header: nothing compared", p.mode, "none")
        check("and says why", string.find(p.why or "", "^the file beside the replay is not a game fingerprint, or is cut off in its header") ~= nil, true)
        local text, colour = lineNow()
        check("the line: none", text, "Proof: none (no record beside this replay)")
        Finish()
        return
    end
    if case == "other" then
        WaitFor(function() return GameTick() >= 100 end, 1200)
        p = P()
        LOG("TEST note: " .. Line(p))
        check("another game's record: no proof either way (same is nil)", p.same, nil)
        check("its header names another game", p.other, "game")
        local text, colour = lineNow()
        check("the line says so, amber", text .. " " .. tostring(colour), "Proof: the record is of another game, not a proof " .. amber)
        Finish()
        return
    end
    if case == "older" then
        -- a form 1 file (no build stamp: an older build's record, a fixture the runner lays beside its replay)
        WaitFor(function() return GameTick() >= 300 end, 2400)
        p = P()
        LOG("TEST note: " .. Line(p))
        check("form 1: compared", tostring(p.fileForm) .. " " .. tostring(p.older) .. " " .. tostring(p.other), "1 true nil")
        check("form 1: the same game as far as it has run", p.same, true)
        local text, colour = lineNow()
        check("the line as any (identical so far, grey)", string.find(text, "^Proof: identical so far") ~= nil and colour == grey, true)
        check("the tooltip notes the older build", string.find(Timeline.State.proofTip or "", "older build", 1, true) ~= nil, true)
        Finish()
        return
    end
    if case == "build" then
        WaitFor(function() return GameTick() >= 100 end, 1200)
        p = P()
        LOG("TEST note: " .. Line(p) .. "; its stamp: " .. tostring(p.fileBuild) .. "; ours: " .. tostring(p.ownBuild))
        check("another build's stamp: no proof either way (same is nil)", p.same, nil)
        check("said from the stamp", p.other, "build")
        check("its stamp read", p.fileBuild, "another build (the replay proof's test)")
        local text, colour = lineNow()
        check("the line says so, amber", text .. " " .. tostring(colour), "Proof: record from another build, not a proof " .. amber)
        check("the tooltip names both builds", string.find(Timeline.State.proofTip or "", "another build (the replay proof's test)", 1, true) ~= nil and
            string.find(Timeline.State.proofTip or "", tostring(p.ownBuild), 1, true) ~= nil, true)
        Finish()
        return
    end
    if case == "report" then
        local Open = import("/moho64ui/lua/reportopen.lua")
        check("the report's replay arrives where the player asked (Open a Report's own jump)", WaitFor(function() return Open.State.arrived ~= false end, 3000), true)
        local at, ticks = toEnd(2)
        p = P()
        LOG("TEST note at the end: " .. Line(p))
        check("the opened report's replay: the same game", p.same, true)
        check("its record as far as it was written when the report was made (50 s: to tick 490 or more), no end mark",
            tostring(p.fileTicks >= 490) .. " " .. tostring(p.cut), "true true")
        check("every total compared up to where it stands (" .. tostring(math.min(p.beat, p.fileTicks)) .. ")", p.ticksCompared,
            math.floor(math.min(p.beat, p.fileTicks) / 2) + 1)
        local text = lineNow()
        check("the line says so", string.find(text, "^Proof: identical") ~= nil, true)
        LOG("TEST note the line: " .. text)
        WaitFrames(30)
        Finish()
        return
    end
    check("a known case (" .. tostring(case) .. ", phase " .. tostring(phase) .. ")", false, true)
    Finish()
end)
