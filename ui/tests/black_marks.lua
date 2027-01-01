-- What a player lays on ground his army has never seen, in a match with Black until Seen (black_ground.lua has the ground itself):
-- a building's preview, its range ring and a ping show over the black. And a map's own wrecks: none on black ground is told,
-- neither in the picture's list nor under the mouse, while a watcher without an army has them (/wrecks: a map with a WRECKAGE
-- group). With /show preview or ping the run ends with that one in view (for --screenshot). The world is drawn:
--   game black_marks session_ai_cheats_black.lua black_marks 6000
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
local function Over()
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end
ForkThread(function()
    WaitSeconds(7)
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local commandmode = import("/lua/ui/game/commandmode.lua")
    local cam = GetCamera("WorldCamera")
    local size = SessionGetScenarioInfo().size
    local me = GetArmyAvatars()[1]
    local p = me:GetPosition()
    check("the match has black ground", SessionGetScenarioInfo().Options.FogOfWar == "unexplored", SessionGetScenarioInfo().Options.FogOfWar)
    SelectUnits({me})
    WaitSeconds(0.3)

    if HasCommandLineArg("/wrecks") then
        local wrecks = {}
        for x = 2, size[1] - 2, 3 do
            for z = 2, size[2] - 2, 3 do
                local w = moho64ui_ReclaimableAt(x, z, 2)
                if w and string.find(string.lower(w.blueprint), "wreck", 1, true) then wrecks[w.idText] = w end
            end
        end
        local function count()
            local all, view, mouse = 0, 0, 0
            for id, w in wrecks do
                all = all + 1
                if moho64ui_PropSeen(id) then view = view + 1 end
                if moho64ui_CanReclaimAt(w.x, w.z, 0.5) then mouse = mouse + 1 end
            end
            return all, view, mouse
        end
        local all, seen, mouse = count()
        check("the map has wrecks of its own", all > 10, all)
        check("the army is told of few of them", seen < all / 2, seen .. " of " .. all)
        check("and the mouse finds few", mouse < all / 2, mouse .. " of " .. all)
        ConExecute("SetFocusArmy -1")
        WaitSeconds(1)
        local _, watched = count()
        check("a watcher without an army has all", watched == all, watched .. " of " .. all)
        Over()
        return
    end

    local far = {p[1] > size[1] / 2 and size[1] * 0.2 or size[1] * 0.8, p[2], p[3] > size[2] / 2 and size[2] * 0.2 or size[2] * 0.8}
    local mx, my = math.floor(view.Left() + view.Width() / 2), math.floor(view.Top() + view.Height() / 2)
    -- how many points of a square round the middle of the view are lit, between two distances from it
    local function lit(from, to, step)
        local n = 0
        for x = -to, to, step do
            for y = -to, to, step do
                if math.max(math.abs(x), math.abs(y)) >= from then
                    local s, most = moho64ui_PixelAt(mx + x, my + y), 0
                    for i = 3, 7, 2 do most = math.max(most, tonumber(string.sub(s, i, i + 1), 16)) end
                    if most > 40 then n = n + 1 end
                end
            end
        end
        return n
    end
    moho64ui_MouseMove(mx + 420, my + 420)
    cam:SnapTo(far, nil, 130)
    WaitSeconds(1.5)
    local none = lit(0, 40, 8)
    check("the place is black", none == 0, none)
    commandmode.StartCommandMode("build", {name = "ueb2301"})  -- (a point defence: its range ring stands round the preview)
    moho64ui_MouseMove(mx, my)
    WaitSeconds(1)
    local ghost = lit(0, 40, 8)
    check("the building's preview shows over it", ghost >= 4, ghost)
    -- (the ring: along a line from the middle to the side, a lit point outside the preview)
    local ring = 0
    for x = 60, 900, 2 do
        local s, most = moho64ui_PixelAt(mx - x, my), 0
        for i = 3, 7, 2 do most = math.max(most, tonumber(string.sub(s, i, i + 1), 16)) end
        if most > 40 then ring = ring + 1 end
    end
    check("and its range ring", ring > 0 and ring < 120, ring)
    if Arg("/show") == "preview" then Over() return end
    commandmode.EndCommandMode(true)
    moho64ui_MouseMove(mx + 420, my + 420)
    WaitSeconds(1)
    none = lit(0, 40, 8)
    check("without it the place is black again", none == 0, none)
    local most = 0
    SimCallback({Func = "SpawnPing", Args = {Owner = GetFocusArmy() - 1, Type = "alert", Location = far, Lifetime = 6, Mesh = "alert_marker",
        Ring = "/game/marker/ring_yellow02-blur.dds", ArrowColor = "yellow", Sound = "UEF_Select_Radar"}})
    for i = 1, 8 do
        WaitSeconds(0.4)
        most = math.max(most, lit(0, 64, 8))
        if Arg("/show") == "ping" and most > 0 then Over() return end
    end
    check("a ping shows over it", most >= 2, most)
    Over()
end)
