-- A window that takes another size while a game loads (dragged, maximized, Alt+Enter): the game's screen is laid out for
-- the size of then, not the one the load began with. The front end's thread gives its window a new size at every frame of
-- the load; the game's frame must have the last one.
--   MOHO64UI_AHEAD=1 MOHO64UI_AHEAD_IN_LOAD=0 (a start in several frames, as in a window)
--   moho64ui ... --stage setup --session <session_ai.lua> --seed 7 --no-world --size 1920x1080 --lua ui/tests/load_resize.lua
--            --game-lua ui/tests/load_resize.lua --frames 6000 --log out.log
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
if GetCurrentUIState() ~= 'game' then
    ForkThread(function()
        local n = 0
        while true do
            n = n + 1
            local w = 1280 + math.mod(n, 300) * 2
            SetFrontEndData('load_resize', w)
            moho64ui_Resize(w, 800)
            WaitFrames(1)
        end
    end)
else
    ForkThread(function()
        local w = GetFrontEndData('load_resize')
        check("the window took other sizes during the load", w ~= nil, true)
        check("the game's screen has the window's size now", GetFrame(0).Width() .. "x" .. GetFrame(0).Height(), tostring(w) .. "x800")
        local view = import("/lua/ui/game/worldview.lua").viewLeft
        check("the world fills it", view.Width() .. "x" .. view.Height(), tostring(w) .. "x800")
        LOG("TEST done: " .. failed .. " failed")
        ExitApplication()
    end)
end
