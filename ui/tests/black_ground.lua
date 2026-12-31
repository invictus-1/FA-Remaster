-- The lobby's Fog of War "Black until Seen" (key "unexplored"; ours): ground the player's army has never seen is black, in the
-- picture and on the minimap; its own surroundings are not; a watcher without an army sees all of it. With /seen (a session with
-- the game's usual value) nothing is black. /save <name>
-- writes a saved game at the end; begun in the menus with /load <name> or /replay <a copy of a recording> the same is asked of
-- the loaded game or the replay (suite/black_ground.sh). The world is drawn:  game black_ground session_ai_cheats_black.lua black_ground 6000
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
        if Arg("/load") then ok = LoadSavedGame(File(Arg("/load"))) else ok = LaunchReplaySession(Arg("/replay")) end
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
    local black = not HasCommandLineArg("/seen")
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
    local near, away = bright(p), bright(far)
    local dot = onMinimap(far)
    if black then check("and black on the minimap", dot < 14, dot) else check("and dim on the minimap", dot > 20, dot) end
    check("round the commander there is light", near > 25, near)
    if black then check("ground never seen is black", away < 8, away) else check("ground never seen is dim, not black", away > 12, away) end
    ConExecute("SetFocusArmy -1")
    WaitSeconds(1)
    local watched = bright(far)
    check("a watcher without an army sees it", watched > 25, watched)
    ConExecute("SetFocusArmy 0")
    WaitSeconds(1)
    local again = bright(far)
    check("back with the army it is as before", math.abs(again - away) < 6, again)
    if Arg("/save") then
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
