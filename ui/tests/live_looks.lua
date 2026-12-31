-- Unit Models and Map Edge switched during a match, each to every choice and back (Options > Remastered; Chris, 2026-12-30): the world
-- shown takes each at once; the lobby's edge comes back with "As in the Lobby"; the simulation hears nothing of it.
--   moho64ui --init <init.lua> --prefs <a copy> --stage setup --size 1920x1080 --session <a match> --seed 7
--            --game-lua ui/tests/live_looks.lua --frames 3000 [--map-edge frame]    (with the world's picture: a card)
-- Every check logs "TEST ok ..." or "TEST FAIL ..."; the last line is "TEST done: <n> failed".
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local function world() return (moho64ui_DeviceState() or {}).world or {} end
local shows = { beyond = "false true true", mirror = "false true false", frame = "true false false" }  -- (frame, land beyond, sculpted land)
local function edge() local w = world() return tostring(w.frame) .. " " .. tostring(w.worldBeyond) .. " " .. tostring(w.mapSurround) end

ForkThread(function()
    while GetGameTimeSeconds() < 3 do WaitFrames(5) end
    local options = {}
    for _, tab in {'video', 'remaster'} do for _, item in import('/lua/options/options.lua').options[tab].items do options[item.key] = item end end
    local function set(key, value) options[key].set(key, value, false) WaitFrames(20) end
    -- (what was asked for shows once it is made beside the frames)
    local function shown(sign)
        local begun = moho64ui_WallSeconds()
        while world()[sign] and moho64ui_WallSeconds() - begun < 20 do WaitFrames(1) end
        check("and it is shown", tostring(world()[sign]), "false")
        LOG(string.format("TEST note: shown after %.2f s", moho64ui_WallSeconds() - begun))
    end
    set('remaster_unit_models', 'remastered')
    set('remaster_map_edge', 'lobby')
    local begun = edge()
    local lobby
    for name, text in shows do if text == begun then lobby = name end end
    LOG("TEST note: the match began with the edge " .. tostring(lobby))
    check("the match has one of the lobby's three edges", lobby ~= nil, true)
    for _, look in { 'remastered', 'original' } do
        set('remaster_look', look)
        for _, to in { 'frame', 'beyond', 'mirror', 'frame', 'mirror', 'beyond', 'lobby' } do
            set('remaster_map_edge', to)
            check("Look " .. look .. ", Map Edge " .. to, edge(), shows[to] or begun)
            shown('edgeChanging')
        end
        for _, to in { 'original', 'remastered', 'original', 'remastered' } do
            set('remaster_unit_models', to)
            check("Look " .. look .. ", Unit Models " .. to, tostring(world().originalUnits), tostring(to == 'original'))
            shown('unitsChanging')
        end
    end
    set('remaster_look', 'remastered')
    check("the match runs on", GetGameTimeSeconds() > 3, true)
    LOG("TEST done: " .. failed .. " failed")
end)
