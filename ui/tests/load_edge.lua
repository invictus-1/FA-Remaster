-- A loaded saved game and the screen's edge: does the pointer resting at a full screen's edge scroll the camera while the
-- game's screen is still hidden under the load's cover (gamemain's OnFirstUpdate unlocks the world view at the first
-- frame; the cover fades from 1.5 s to 3.5 s, then the panels slide in and gameUIHidden goes false)?
-- The case after "--" (/edgecase):
--   save       a live game (--stage setup --session session_ai.lua --seed 7): at tick 100 the camera moved, a quick save
--              named by /edgesave, then the program ends
--   savesplit  the same with the screen split first (the split restore makes new viewLeft / viewRight at the load)
--   left       the front end (--stage frontend --lua ... --game-lua ...): the save /edgesave loaded; as early as the
--              loaded game's script runs (after savedgame.lua's Restore, before the first frame) the edge scroll is
--              switched on (moho64ui_EdgeScroll(true), what a full screen does) and the pointer told at the left edge;
--              the camera's focus logged each 0.1 s with the views' locks and gameUIHidden until the screen shows
--   middle     the same with the pointer told in the middle (the control)
-- Every check logs "TEST ok ..." or "TEST FAIL ..."; the last line is "TEST done: <n> failed". Lines "EDGE ..." are the
-- measurement.
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function Arg(name) return (GetCommandLineArg(name, 1) or {})[1] end
local case = Arg("/edgecase") or "left"
local saveName = Arg("/edgesave") or "EdgePlain"
local function Finish()
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end
local function File(name)
    return GetSpecialFilePath(import('/lua/user/prefs.lua').GetCurrentProfile().Name, name, "SaveGame")
end
local function WaitFor(cond, frames)
    for i = 1, frames do
        if cond() then return true end
        WaitFrames(1)
    end
    return cond() and true or false
end

-- The front end: the save loaded.
if not rawget(_G, "SessionIsActive") or not SessionIsActive() then
    ForkThread(function()
        WaitSeconds(0.5)
        local ok, code, text = LoadSavedGame(File(saveName))
        check("the save loads", ok and true or tostring(code) .. " " .. tostring(text), true)
        if not ok then Finish() end
    end)
    return
end

-- A live game: the save made.
if case == "save" or case == "savesplit" then
    ForkThread(function()
        WaitFor(function() return GameTick() >= 100 end, 100000)
        local camera = GetCamera('WorldCamera')
        local s = camera:SaveSettings()
        s.Zoom = 150
        s.Focus = Vector(s.Focus[1] + 20, s.Focus[2], s.Focus[3] + 10)
        camera:RestoreSettings(s)
        if case == "savesplit" then
            import('/lua/ui/game/borders.lua').SplitMapGroup(true, true)
            WaitFrames(2)
            s.Zoom = 90
            s.Focus = Vector(s.Focus[1] + 60, s.Focus[2], s.Focus[3] + 40)
            GetCamera('WorldCamera2'):RestoreSettings(s)
        end
        WaitFrames(2)
        local f = GetCamera('WorldCamera'):GetFocusPosition()
        LOG(string.format("EDGE saved camera focus %.2f %.2f zoom %.1f split %s", f[1], f[3], GetCamera('WorldCamera'):SaveSettings().Zoom,
            tostring(import('/lua/ui/game/borders.lua').mapSplitState)))
        import('/lua/ui/game/gamemain.lua').QuickSave(saveName)
        check("the save is written", WaitFor(function()
            local h = io.open(File(saveName), "rb")
            if h then h:close() end
            return h ~= nil
        end, 2000), true)
        WaitSeconds(1)
        Finish()
    end)
    return
end

-- A loaded game. This chunk runs after savedgame.lua's Restore and before the game's first frame (main.cpp's
-- finishGameInterface): the earliest a script of ours runs in the loaded session.
local gamemain = import('/lua/ui/game/gamemain.lua')
local views = import('/lua/ui/game/worldview.lua')
local width, height = GetFrame(0).Width(), GetFrame(0).Height()
local px = case == "left" and 0 or math.floor(width / 2)
local py = math.floor(height / 2)
moho64ui_EdgeScroll(true)
local stands = rawget(_G, 'moho64ui_PointerStands') or moho64ui_MouseMove
stands(px, py)

local function Focus(name)
    local c = GetCamera(name or 'WorldCamera')
    if not c then return nil end
    local f = c:GetFocusPosition()
    return f[1], f[3]
end
local function Dist(ax, az, bx, bz) return math.sqrt((ax - bx) * (ax - bx) + (az - bz) * (az - bz)) end
local function Locks()
    local l = views.viewLeft and tostring(views.viewLeft:IsInputLocked()) or "none"
    local r = views.viewRight and tostring(views.viewRight:IsInputLocked()) or "none"
    return l, r
end
-- The cover: the top control at a corner of the window (StopLoadingDialog's Bitmap, Depth 200, while it is there).
local function Cover()
    local c = moho64ui_ControlAt(20, 20)
    if not c then return "nothing" end
    local depth = c.Depth and c.Depth() or -1
    local alpha = -1
    pcall(function() alpha = c:GetAlpha() end)
    return string.format("depth %d alpha %.2f", depth, alpha), depth, alpha
end

local split = views.viewRight and true or false
local x0, z0 = Focus()
local r0x, r0z = Focus('WorldCamera2')
local l0, rr0 = Locks()
LOG(string.format("EDGE case %s, save %s, window %dx%d, pointer told at %d %d, split %s", case, saveName, width, height, px, py, tostring(split)))
LOG(string.format("EDGE at the script's start (after Restore): focus %.2f %.2f, locked left %s right %s, gameUIHidden %s, NIS %s, option %s, cover %s",
    x0, z0, l0, rr0, tostring(gamemain.gameUIHidden), tostring(gamemain.IsNISMode()),
    tostring(import('/lua/user/prefs.lua').GetOption('screen_edge_pans_main_view')), (Cover())))
if split then LOG(string.format("EDGE   right view's camera at the start: %.2f %.2f", r0x, r0z)) end

-- Each frame: the time of the interface's frames since this chunk (headless: 1/60 s a frame), samples each 0.1 s and
-- each of the first 12 frames.
local t, frames, nextLog = 0, 0, 0
local marks = {}  -- unlocked, fade, coverGone, shown: {t, x, z}
local function Mark(name, x, z)
    if marks[name] then return end
    marks[name] = {t = t, x = x, z = z}
    LOG(string.format("EDGE mark %-9s at %.3f s (frame %d, tick %d): focus %.2f %.2f, moved %.2f from the start", name, t, frames, GameTick(),
        x, z, Dist(x, z, x0, z0)))
end
local ticker = import('/lua/maui/group.lua').Group(GetFrame(0))
ticker.Width:Set(0)
ticker.Height:Set(0)
ticker.Left:Set(0)
ticker.Top:Set(0)
ticker:DisableHitTest()
ticker:SetNeedsFrameUpdate(true)
ticker.OnFrame = function(self, delta)
    t = t + delta
    frames = frames + 1
    local x, z = Focus()
    local l, r = Locks()
    local cover, depth, alpha = Cover()
    if l == "false" and (r == "none" or r == "false") then Mark("unlocked", x, z) end
    if depth == 200 and alpha < 1 then Mark("fade", x, z) end
    if marks.fade and depth ~= 200 then Mark("coverGone", x, z) end
    if not gamemain.gameUIHidden then Mark("shown", x, z) end
    if frames <= 12 or t >= nextLog then
        if frames > 12 then nextLog = nextLog + 0.1 end
        local line = string.format("EDGE t %.3f frame %d tick %d: focus %.2f %.2f (moved %.2f), locked left %s right %s, gameUIHidden %s, cover %s",
            t, frames, GameTick(), x, z, Dist(x, z, x0, z0), l, r, tostring(gamemain.gameUIHidden), cover)
        if split then
            local rx, rz = Focus('WorldCamera2')
            line = line .. string.format(", right view %.2f %.2f", rx, rz)
        end
        LOG(line)
    end
end

ForkThread(function()
    local shown = WaitFor(function() return marks.shown ~= nil end, 3000)
    check("the game's screen shows", shown, true)
    if not shown then return Finish() end
    local s = marks.shown
    local hidden = Dist(s.x, s.z, x0, z0)
    LOG(string.format("EDGE RESULT %s: focus %.2f %.2f at the start, %.2f %.2f when the screen shows (%.2f s): moved %.2f while hidden",
        case, x0, z0, s.x, s.z, s.t, hidden))
    if marks.fade then
        LOG(string.format("EDGE RESULT %s: at the cover's fade start (%.2f s, the world first seen): moved %.2f", case, marks.fade.t,
            Dist(marks.fade.x, marks.fade.z, x0, z0)))
    end
    if split then
        local rx, rz = Focus('WorldCamera2')
        LOG(string.format("EDGE RESULT %s: right view %.2f %.2f -> %.2f %.2f", case, r0x, r0z, rx, rz))
    end
    -- What should hold: the camera stays where the save had it until the player sees the game: the cover begins to fade
    -- (savedgame.lua HoldViewsUnderCover); the views take input from then on, not before.
    check("the cover fades", marks.fade ~= nil, true)
    if marks.fade then
        check("the camera stays under the cover until the world shows (" .. case .. ")", Dist(marks.fade.x, marks.fade.z, x0, z0) < 0.01, true)
        check("the views take input once the world shows, not before", marks.unlocked ~= nil and math.abs(marks.unlocked.t - marks.fade.t) <= 0.1, true)
        LOG(string.format("EDGE RESULT %s: unlocked at %s s, the fade began at %.2f s, transit %s", case,
            marks.unlocked and string.format("%.2f", marks.unlocked.t) or "never", marks.fade.t, tostring(gamemain.RemasterLoadScreen.transit)))
    end
    -- (the setup is live: once the screen shows, the pointer at the edge scrolls, in the middle it does not; from the
    -- save's place again, since the scroll under the cover may have taken the camera to the map's edge)
    local c = GetCamera('WorldCamera')
    local back = c:SaveSettings()
    back.Focus = Vector(x0, back.Focus[2], z0)
    c:RestoreSettings(back)
    WaitFrames(5)
    local ax, az = Focus()
    WaitFrames(30)
    local bx, bz = Focus()
    local after = Dist(bx, bz, ax, az)
    LOG(string.format("EDGE RESULT %s: 30 frames after the screen shows: moved %.2f", case, after))
    check("after the screen shows: " .. (case == "left" and "the edge scrolls" or "the middle stays"), after > 0.01, case == "left")
    ticker:SetNeedsFrameUpdate(false)
    moho64ui_EdgeScroll(false)
    Finish()
end)
