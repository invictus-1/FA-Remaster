-- The lobby's Fog of War "Black until Seen" (key "unexplored"; ours): ground the player's army has never seen is black, in the
-- picture and on the minimap; its own surroundings are not; a watcher without an army sees all of it. With /seen (a session with
-- the game's usual value) nothing is black. /save <name>
-- writes a saved game at the end; begun in the menus with /load <name> or /replay <a copy of a recording> the same is asked of
-- the loaded game or the replay (suite/black_ground.sh); with /jump <a recording> /then that match is jumped through: on to where
-- the commander has left his first place, and back to before (this file runs again in the new interface); with /load <name> /next
-- <a recording of a match with the usual value> (and --lua-again) that one follows in the same program: what the black match
-- asked of the picture has ended with it. The world is drawn:  game black_ground session_ai_cheats_black.lua black_ground 6000
local failed = 0
local function check(what, ok, got)
    if ok then
        LOG("TEST ok   " .. what .. ": " .. tostring(got))
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": " .. tostring(got))
    end
end
local function Arg(name) return (GetCommandLineArg(name, 1) or {})[1] end
local function File(name) return GetSpecialFilePath(import('/lua/user/prefs.lua').GetCurrentProfile().Name, name, "SaveGame") end
if not rawget(_G, "SessionIsActive") or not SessionIsActive() then  -- (the menus)
    ForkThread(function()
        WaitSeconds(0.5)
        local ok
        if Arg("/next") and GetPreference("black_ground_next") then ok = LaunchReplaySession(Arg("/next"))
        elseif Arg("/load") then ok = LoadSavedGame(File(Arg("/load"))) else ok = LaunchReplaySession(Arg("/replay") or Arg("/jump")) end
        check("it starts from the menus", ok and true or false, ok)
        if not ok then
            LOG("TEST done: " .. failed .. " failed")
            ExitApplication()
        end
    end)
    return
end
ForkThread(function()
    WaitSeconds(6)
    if Arg("/replay") then ConExecute("SetFocusArmy 0") end  -- (a replay is watched without an army at first)
    WaitSeconds(1)
    local second = Arg("/next") and GetPreference("black_ground_next")
    if second then ConExecute("SetFocusArmy 0") WaitSeconds(1) end
    local black = not HasCommandLineArg("/seen") and not second
    check("the match's own option", SessionGetScenarioInfo().Options.FogOfWar == (black and "unexplored" or "explored"), SessionGetScenarioInfo().Options.FogOfWar)
    local world = (moho64ui_DeviceState() or {}).world or {}
    check("the picture has it", world.unexplored == black, world.unexplored)
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local cam = GetCamera("WorldCamera")
    local size = SessionGetScenarioInfo().size
    local start = GetArmyAvatars() and GetArmyAvatars()[1]
    local p = start and start:GetPosition() or cam:GetFocusPosition()
    local far = {p[1] > size[1] / 2 and size[1] * 0.2 or size[1] * 0.8, p[2], p[3] > size[2] / 2 and size[2] * 0.2 or size[2] * 0.8}
    -- how bright the ground round a place is, 0 to 255 (the middle of the screen, a grid of points)
    local function bright(at)
        cam:SnapTo(at, nil, 60)
        WaitSeconds(1.5)
        local sum, n = 0, 0
        for x = -4, 4 do
            for y = -3, 3 do
                local s = moho64ui_PixelAt(view.Left() + view.Width() / 2 + x * 40, view.Top() + view.Height() / 2 + y * 40)
                for i = 3, 7, 2 do sum = sum + tonumber(string.sub(s, i, i + 1), 16) end
                n = n + 3
            end
        end
        return sum / n
    end
    -- a wreck made out of sight is held back until it is seen, in the picture and under the mouse, whatever the player's option says
    bright(p)  -- (a run without a window draws the world at the first question for a point: the switches are laid on it then)
    world = (moho64ui_DeviceState() or {}).world or {}
    check("the player's own option is off", moho64ui_Looks().wrecksOnceSeen == false, moho64ui_Looks().wrecksOnceSeen)
    check("the picture holds unseen wrecks back with black ground alone", world.wrecksOnceSeen == black, world.wrecksOnceSeen)
    local held = black and GetFocusArmy() > 0  -- (a watcher without an army has every wreck)
    check("and so does the mouse", moho64ui_WrecksOnceSeen() == held, moho64ui_WrecksOnceSeen())
    if Arg("/next") then
        if not second then
            SetPreference("black_ground_next", 1)
            SavePreferences()
            if failed == 0 then ExitGame() return end
        end
        LOG("TEST done: " .. failed .. " failed")
        ExitApplication()
        return
    end
    -- how bright a place is on the minimap (a grid of nine points round it)
    local mini = import("/lua/ui/game/minimap.lua").controls.miniMap
    local function onMinimap(at)
        local spot, sum, n = mini:Project(at), 0, 0
        for x = -1, 1 do
            for y = -1, 1 do
                local s = moho64ui_PixelAt(mini.Left() + spot[1] + x * 5, mini.Top() + spot[2] + y * 5)
                for i = 3, 7, 2 do sum = sum + tonumber(string.sub(s, i, i + 1), 16) end
                n = n + 3
            end
        end
        return sum / n
    end
    if Arg("/jump") then
        local Timeline = import("/moho64ui/lua/timeline.lua")
        local function land()
            for i = 1, 1200 do
                local s = moho64ui_ReplayTimeline()
                if s and not s.seeking then break end
                WaitSeconds(0.1)
            end
            WaitSeconds(1.5)
        end
        local was, now = GetPreference("black_ground_was"), GetPreference("black_ground_now")
        land()
        if not GetPreference("black_ground_phase") then
            ConExecute("SetFocusArmy 0")
            SetPreference("black_ground_phase", 2)
            SavePreferences()
            WaitSeconds(1)
            check("the place the commander goes to is black at first", bright(now) < 8, bright(now))
            check("the jump forward is taken", moho64ui_ReplaySeek(now[4]), now[4])
            land()
            local b, n = bright(was), bright(now)
            check("after it his first place is known, dim", b > 9 and b < 45, b)
            check("and the place he is at is light", n > 20, n)
            ConExecute("SetFocusArmy 0")  -- (the recording may be over here: then the whole map is shown)
            WaitSeconds(1)
            if failed == 0 then Timeline.Seek(60) return end
        else
            check("the jump back lands", GameTick() < now[4] - 20, GameTick())
            check("the army watched is kept", GetFocusArmy() == 1, GetFocusArmy())
            local b, n = bright(was), bright(now)
            check("after it his first place is light", b > 20, b)
            check("and the place he goes to later is black again", n < 8, n)
        end
        LOG("TEST done: " .. failed .. " failed")
        ExitApplication()
        return
    end
    local near, away = bright(p), bright(far)
    local dot = onMinimap(far)
    if black then check("and black on the minimap", dot < 14, dot) else check("and dim on the minimap", dot > 20, dot) end
    check("round the commander there is light", near > 25, near)
    if black then check("ground never seen is black", away < 8, away) else check("ground never seen is dim, not black", away > 12, away) end
    -- what stands on black ground is not told: deposits and what can be reclaimed there
    local function deposits() local n = 0 for _ in GetDepositsAroundPoint(size[1] / 2, size[2] / 2, 3000, 0) do n = n + 1 end return n end
    local function reclaims(at)
        local n = 0
        for x = -10, 10 do for z = -10, 10 do if moho64ui_CanReclaimAt(at[1] + x * 6, at[3] + z * 6, 3) then n = n + 1 end end end
        return n
    end
    -- a wreck put down by a cheat (FAF's own callback): its id, or nil where the game has no such callback
    local function wreck(at)
        SimCallback({Func = 'CheatBoxSpawnProp', Args = {bpId = '/props/defaultwreckage/defaultwreckage_prop.bp', pos = {at[1], 0, at[3]}, count = 1, yaw = 0}})
        WaitSeconds(1)
        local w = moho64ui_ReclaimableAt(at[1], at[3], 3)
        return w and string.find(string.lower(w.blueprint), 'wreckage', 1, true) and w.idText
    end
    if start and not black then
        local id = wreck(far)
        if id then check("with the usual value a wreck out of sight is the view's, as in the original", moho64ui_PropSeen(id, far[1], far[3]), id) end
    end
    local known = deposits()
    if start then
        SelectUnits({start})
        WaitSeconds(0.3)
        local here, there = reclaims(p), reclaims(far)
        check("something to reclaim is near the commander", here > 0, here)
        if black then check("nothing to reclaim is told on black ground", there == 0, there) else check("and far away too", there > 0, there) end
    end
    ConExecute("SetFocusArmy -1")
    WaitSeconds(1)
    local watched = bright(far)
    check("a watcher without an army sees it", watched > 25, watched)
    local spot  -- (the deposit nearest to the far place, which the army has not seen)
    for _, d in GetDepositsAroundPoint(far[1], far[3], 3000, 1) do if not spot or d.Dist < spot.Dist then spot = d end end
    local function icon()  -- the brightest point round the deposit's place, seen from high up: its icon, where it has one
        local at = {(spot.X1 + spot.X2) / 2, far[2], (spot.Z1 + spot.Z2) / 2}
        cam:SnapTo(at, nil, 300)
        WaitSeconds(1.5)
        local s, most = view:Project(at), 0
        for x = -16, 16, 2 do
            for y = -16, 16, 2 do
                local px = moho64ui_PixelAt(view.Left() + s[1] + x, view.Top() + s[2] + y)
                for i = 3, 7, 2 do most = math.max(most, tonumber(string.sub(px, i, i + 1), 16)) end
            end
        end
        return most
    end
    local shown = icon()
    check("a deposit has its icon for the watcher", shown > 120, shown)
    local all = deposits()
    if black then check("the army knows few of the deposits, a watcher all", known > 0 and known < all / 2, known .. " of " .. all)
    else check("the army knows every deposit", known == all, known .. " of " .. all) end
    ConExecute("SetFocusArmy 0")
    WaitSeconds(1)
    local again = bright(far)
    local left = icon()
    if black then check("no icon stands on black ground", left < 16, left) else check("and for the army", left > 120, left) end
    check("back with the army it is as before", math.abs(again - away) < 6, again)
    -- ground once seen stays known: after the commander has gone, for a watcher who comes back, and in the saved game
    if Arg("/load") then
        local was = GetPreference("black_ground_was")
        local b = bright(was)
        check("in the loaded game the ground left behind is still known", b > 9, b)
    end
    if Arg("/save") then
        SelectUnits({start})
        WaitSeconds(0.3)
        cam:SnapTo(p, nil, 250)
        WaitSeconds(1)
        local to = view:Project({p[1] + (far[1] > p[1] and 70 or -70), p[2], p[3]})  -- (a right click, as a player gives a move)
        moho64ui_MouseMove(to[1], to[2])
        WaitSeconds(0.2)
        moho64ui_MouseButton("Right", true, to[1], to[2])
        moho64ui_MouseButton("Right", false, to[1], to[2])
        WaitSeconds(0.4)
        check("the commander is sent away", (start:GetCommandQueue() or {})[1] ~= nil, table.getn(start:GetCommandQueue() or {}))
        ConExecute("WLD_GameSpeed 10")
        for i = 1, 600 do
            WaitSeconds(0.1)
            if VDist2(start:GetPosition()[1], start:GetPosition()[3], p[1], p[3]) > 45 then break end
        end
        ConExecute("WLD_GameSpeed 0")
        WaitSeconds(1)
        local b = bright(p)
        check("the commander is away and his first place is dim, not black", b > 9 and b < near * 0.75, b)
        local at = {p[1] + 5, p[2], p[3] + 5}
        local id = wreck(at)
        if id then
            check("a wreck made there now is not told: not the view's", not moho64ui_PropSeen(id, at[1], at[3]), id)
            check("nor under the mouse", not moho64ui_CanReclaimAt(at[1], at[3], 1), moho64ui_CanReclaimAt(at[1], at[3], 1))
            local q = start:GetPosition()
            local near = wreck({q[1] + 5, q[2], q[3] + 5})
            check("one beside the commander is", near and moho64ui_PropSeen(near, q[1] + 5, q[3] + 5), near)
        else
            LOG("TEST note no wreck can be put down in this game")
        end
        ConExecute("SetFocusArmy 1")
        WaitSeconds(1)
        b = bright(p)
        check("another army does not know it", b < 8, b)
        ConExecute("SetFocusArmy 0")
        WaitSeconds(1)
        b = bright(p)
        check("back with the army it is known", b > 9, b)
        SetPreference("black_ground_was", {p[1], p[2], p[3]})
        local q = start:GetPosition()
        SetPreference("black_ground_now", {q[1], q[2], q[3], GameTick()})
        SavePreferences()
        import("/lua/ui/game/gamemain.lua").QuickSave(Arg("/save"))
        local written
        for i = 1, 200 do
            local h = io.open(File(Arg("/save")), "rb")
            if h then h:close() written = true break end
            WaitSeconds(0.1)
        end
        check("the save is written", written == true, written)
        WaitSeconds(1)
    end
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
