-- The camera over water (github issue 14): the place under the mouse stays under it while the wheel zooms in, over the
-- sea as over land; the camera's focus lies on the water's surface; a turn with Space does not swing back while the
-- pointer is held (its moves come as steps at one place), whatever way the mouse goes, and zooming during it does not
-- throw the camera away. Run on a map with deep water and WITH the world's picture (the mouse picks in it).
local failed = 0
local function check(what, ok, note)
    if ok then LOG("TEST ok   " .. what .. (note and " (" .. note .. ")" or ""))
    else failed = failed + 1; LOG("TEST FAIL " .. what .. (note and ": " .. note or "")) end
end
local function go()
    local cam, view = GetCamera('WorldCamera'), import("/lua/ui/game/worldview.lua").viewLeft
    local w, h = view.Width(), view.Height()
    local function at(x, z, zoom)
        cam:Reset()
        WaitSeconds(0.1)
        cam:SnapTo({x, 20, z}, {3.14159, 1.2, 0}, zoom)
        WaitSeconds(0.2)
        cam:RevertRotation()
        WaitSeconds(1)
    end
    -- Zooming in at a pixel: how far (in pixels) the place that was under it ends up from it.
    local function drift(name, x, z, zoom, fx, fy, most)
        at(x, z, zoom)
        local px, py = math.floor(w * fx), math.floor(h * fy)
        moho64ui_MouseMove(px, py)
        WaitSeconds(0.1)
        local place = UnProject(view, {px, py})
        local f = cam:GetFocusPosition()
        local before = cam:GetZoom()
        for i = 1, 6 do
            moho64ui_MouseWheel(px, py, 1)
            WaitSeconds(0.1)
        end
        WaitSeconds(1.5)
        local now = view:Project(place)
        local d = math.sqrt((now.x - px) * (now.x - px) + (now.y - py) * (now.y - py))
        check(name .. ": the place under the mouse stays under it", d <= most and cam:GetZoom() < before * 0.6,
            string.format("%.1f pixels off, at most %.0f; zoom %.0f to %.0f, the place's height %.2f, the focus's %.2f", d, most, before, cam:GetZoom(), place[2], f[2]))
        return place, f, d
    end
    local size = SessionGetScenarioInfo().size
    -- (the lean changes with the zoom, as in the original, so the place moves a little over flat land too: the measure)
    local _, _, land = drift("flat land", size[1] * 0.78, size[2] * 0.25, 200, 0.25, 0.3, 80)
    for _, p in {{0.25, 0.22}, {0.75, 0.78}, {0.35, 0.15}} do
        local place, f = drift(string.format("the sea at %.2f, %.2f", p[1], p[2]), size[1] * p[1], size[2] * p[2], 200, 0.25, 0.3, land + 10)
        check("the focus there is as high as the place under the mouse", math.abs(place[2] - f[2]) < 0.1, string.format("%.2f and %.2f", f[2], place[2]))
    end
    -- A turn with Space. The pointer held at one place: the mouse's way goes far past the screen's edges.
    at(size[1] * 0.25, size[2] * 0.22, 80)
    local function turn(name, steps, dx, dy, wheel)
        local px, py = math.floor(w * 0.5), math.floor(h * 0.5)
        moho64ui_MouseMove(px - 4, py)
        moho64ui_Key(32, "", "down")
        moho64ui_MouseMove(px, py)
        local start, jumped, far = cam:SaveSettings(), 0, 0
        local last = start
        for i = 1, steps do
            moho64ui_MouseMove(px, py, 0, dx, dy)
            if wheel and math.mod(i, 10) == 0 then moho64ui_MouseWheel(px, py, math.mod(i, 20) == 0 and 1 or -1) end
            WaitSeconds(0.02)
            local s = cam:SaveSettings()
            local moved = VDist2(s.Focus[1], s.Focus[3], last.Focus[1], last.Focus[3])
            if moved > far then far = moved end
            local by = math.abs(s.Heading - last.Heading)
            if by > math.pi then by = 2 * math.pi - by end
            if math.abs(by - math.abs(dx) * 2 * math.pi / w) > 0.01 then jumped = jumped + 1 end
            last = s
        end
        check(name .. ": the camera turns by the mouse alone", jumped == 0, jumped .. " other steps of " .. steps)
        check(name .. ": and stays at its place", VDist2(last.Focus[1], last.Focus[3], start.Focus[1], start.Focus[3]) < 5 and far < 5,
            string.format("%.1f in all, %.1f in one step, the lean %.2f", VDist2(last.Focus[1], last.Focus[3], start.Focus[1], start.Focus[3]), far, last.Pitch))
        moho64ui_Key(32, "", "up")
        WaitSeconds(1)
        check(name .. ": Space let go swings it back", math.abs(cam:SaveSettings().Heading - 3.14159) < 0.01)
    end
    turn("a long turn", 100, 40, 0)
    turn("a long flat turn", 100, 40, -15)
    turn("a long flat turn with the wheel", 100, 40, -15, true)
    -- a drag's steps while the pointer is held, and a click during a turn (it frees the pointer)
    local f0 = cam:GetFocusPosition()
    local px, py = math.floor(w * 0.5), math.floor(h * 0.5)
    moho64ui_MouseButton("Middle", true, px, py)
    moho64ui_MouseMove(px, py, 0, 100, 0)
    moho64ui_MouseButton("Middle", false, px, py)
    WaitSeconds(0.2)
    check("the middle button's drag goes by the steps too", math.abs(cam:GetFocusPosition()[1] - f0[1]) > 2)
    moho64ui_Key(32, "", "down")
    moho64ui_MouseMove(px, py)
    moho64ui_MouseMove(px, py, 0, 40, 0)
    check("a turn holds the pointer", moho64ui_DragState() == "held", moho64ui_DragState())
    moho64ui_MouseButton("Left", true, px, py)
    check("a press during it frees it", moho64ui_DragState() == "dragging", moho64ui_DragState())
    moho64ui_MouseMove(px + 50, py + 50)
    moho64ui_MouseButton("Left", false, px + 50, py + 50)
    local h1 = cam:SaveSettings().Heading
    moho64ui_MouseMove(px + 51, py + 50)
    check("and the turn goes on from there without a jump", moho64ui_DragState() == "held" and math.abs(cam:SaveSettings().Heading - h1) < 0.01,
        string.format("%s, %.3f", moho64ui_DragState(), cam:SaveSettings().Heading - h1))
    moho64ui_Key(32, "", "up")
end
ForkThread(function()
    WaitSeconds(6)
    go()  -- (no pcall: it waits; an error leaves no "TEST done" line)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
