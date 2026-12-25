-- A new game with the mouse at rest (GitHub issue 19): until the interface has heard of the mouse there is no place under
-- it and no screen's edge reached; told where the pointer stands (what a live window does for a new interface), it takes
-- that place, and another told later, until the mouse itself is heard; the edge scrolls from there. Nothing here moves the mouse before the first checks.
--   moho64ui ... --stage setup --session <session_ai_cheats.lua> --seed 7 --no-world --size 1920x1080
--            --game-lua ui/tests/edge_pointer.lua --frames 3000 --log out.log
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

ForkThread(function()
    -- (the start's own camera way over: the commander there and the camera at rest)
    local cdr
    while not cdr do
        WaitSeconds(0.5)
        UISelectionByCategory("COMMAND", false, false, false, false)
        cdr = (GetSelectedUnits() or {})[1]
    end
    WaitSeconds(6)
    local cam = GetCamera('WorldCamera')
    local pos = cdr:GetPosition()
    local function moved(frames)  -- how far the camera's focus goes, in world units: x and z
        cam:SnapTo(pos, {3.14159, 1.1, 0}, 90)
        WaitFrames(2)
        local a = cam:GetFocusPosition()
        local ax, az = a[1], a[3]
        WaitFrames(frames)
        local b = cam:GetFocusPosition()
        return b[1] - ax, b[3] - az
    end
    local function still(x, z) return math.abs(x) < 0.01 and math.abs(z) < 0.01 end

    check("the option is on (Screen Edge Pans Main View)", import('/lua/user/prefs.lua').GetOption('screen_edge_pans_main_view'), 1)
    moho64ui_EdgeScroll(true)
    local x, z = moved(30)
    check("nothing heard of the mouse: the view stays", still(x, z), true)
    local view = import('/lua/ui/game/worldview.lua').viewLeft
    SelectUnits({cdr})
    WaitFrames(2)
    check("and no order under the mouse", view:GetRightMouseButtonOrder(), nil)

    -- (a program from before it has no such function: its place is set by a move, so that the checks go on)
    local stands = rawget(_G, 'moho64ui_PointerStands') or moho64ui_MouseMove
    stands(960, 540)
    x, z = moved(30)
    check("told the pointer stands in the middle: the view stays", still(x, z), true)
    check("and its place is the mouse's", GetMouseScreenPos()[1] .. " " .. GetMouseScreenPos()[2], "960 540")
    check("now there is an order under it", view:GetRightMouseButtonOrder() ~= nil, true)
    stands(0, 540)
    check("told another place before the mouse is heard: it is taken", GetMouseScreenPos()[1] .. " " .. GetMouseScreenPos()[2], "0 540")
    x, z = moved(30)
    check("the pointer at rest at the left edge scrolls, as in the original", not still(x, z), true)
    moho64ui_MouseMove(960, 540)
    stands(0, 540)
    check("told again after the mouse moved: the mouse's place stays", GetMouseScreenPos()[1] .. " " .. GetMouseScreenPos()[2], "960 540")
    x, z = moved(30)
    check("and the view with it", still(x, z), true)

    moho64ui_MouseMove(0, 540)
    x, z = moved(30)
    check("the mouse at the left edge scrolls", not still(x, z), true)
    moho64ui_MouseMove(0, 0)
    x, z = moved(30)
    check("and in the top left corner both ways (a real place)", math.abs(x) > 0.5 and math.abs(z) > 0.5, true)
    moho64ui_WindowFocus(false)
    x, z = moved(30)
    check("the window behind another (Alt+Tab), the pointer left in the corner: the view stays", still(x, z), true)
    moho64ui_WindowFocus(true)
    x, z = moved(30)
    check("in front again: it scrolls", not still(x, z), true)
    moho64ui_MouseMove(960, 540)
    moho64ui_EdgeScroll(false)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
