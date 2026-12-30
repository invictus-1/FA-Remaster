-- How long the picture stands still at each switch of an option during a match (Chris, 2026-12-30: "seamless not cause major lag or freeze
-- the entire game"): in a big running battle, in a real window, each option of the Video and the Remastered tab is set to each of its
-- values and back, and the longest time between two frames after the switch is taken; the slow ones a second time (what was read is kept).
--   moho64ui --stage setup --window --size 2560x1440 --session <a big match> --fast-forward <beat> --game-lua ui/tests/options_smooth.lua
--            --prefs <a copy, no frame limit> --frames 20000000 --log out.log [-- /only <pattern>] [/slow <ms>] [/zoom <zoom>] [/watch <seconds>] [/from <beat>]
-- Lines: "SMOOTH base ...", "SMOOTH <pass> <key> <from> -> <to>: longest <ms> ms after <s> s, <n> frames over 50 ms, <ms> ms lost, set itself <ms> ms".
local O = import('/lua/options/options.lua')
local Prefs = import('/lua/user/prefs.lua')
local function Arg(name, other) return (GetCommandLineArg(name, 1) or {})[1] or other end
local only, slow, watch = Arg("/only"), tonumber(Arg("/slow", "60")), tonumber(Arg("/watch", "1.5"))
local leave = {primary_adapter = true, lock_fullscreen_cursor_to_window = true, secondary_adapter = true, selectedlanguage = true, remaster_graphics_api = true, remaster_graphics_card = true,
    remaster_frame_rate = true, vsync = true}
local now = moho64ui_WallSeconds
-- the frames of the next `seconds` (longer while long ones still come, eight seconds at most): the longest, when it came, how many over 50 ms, what they took beyond 50 ms together, how many in all
-- (`world`: until what was asked of the world shows too, a minute at most, and `seconds` after that; when it showed: the last answer)
local function Pending() local w = (moho64ui_DeviceState() or {}).world or {} return w.unitsChanging or w.edgeChanging end
local function Frames(seconds, from, world)
    local start, last = from or now(), from or now()
    local shown = start
    local longest, at, over, lost, n, late = 0, 0, 0, 0, 0, start
    repeat
        WaitFrames(1)
        local t = now()
        local ms = (t - last) * 1000
        n = n + 1
        if ms > longest then longest, at = ms, t - start end
        if ms > 50 then over, lost, late = over + 1, lost + ms - 50, t end
        last = t
        if world and shown - start < 60 and Pending() then shown = t end
    until last - shown >= seconds and (last - late > 0.7 or last - shown > 8)
    return longest, at, over, lost, n, shown - start
end
ForkThread(function()
    WaitSeconds(3)
    local ahead = tonumber(Arg("/from", "0"))  -- (the beat the fast-forward ends at)
    while GameTick() < ahead + 20 do WaitFrames(1) end
    local cam = GetCamera("WorldCamera")
    local x, z = tonumber(Arg("/atx")), tonumber(Arg("/atz"))
    if not x then  -- (where the player's commander stands, unless told)
        local p = GetArmyAvatars()[1]:GetPosition()
        x, z = p[1], p[3]
    end
    if HasCommandLineArg("/nofog") then ConExecuteSave("SallyShears") end
    cam:SnapTo({x, 20, z}, nil, tonumber(Arg("/zoom", "200")))
    Frames(12)
    local base, _, over, lost, n = Frames(30)
    LOG(string.format("SMOOTH base: 30 s without a switch: longest %.0f ms, %d frames, %d over 50 ms, tick %d", base, n, over, GameTick()))
    local items = {}
    for _, tab in {'video', 'remaster'} do
        for _, item in (O.options[tab] or {items = {}}).items do
            if item.key and item.key ~= '' and item.set and item.type ~= 'button' and not leave[item.key] and (not only or string.find(item.key, only)) then table.insert(items, item) end
        end
    end
    local slowOnes = {}
    local function Walk(item, pass)
        local seconds = pass == 1 and watch or watch * 2.5  -- (what comes late is this switch's, not the next one's)
        local own = (Prefs.GetFromCurrentProfile('options') or {})[item.key]
        if own == nil then own = item.default end
        local values, custom = {}, item.custom or {}
        if type(custom.states) == 'table' then for _, s in custom.states do table.insert(values, s.key) end
        elseif custom.max then values = {custom.min, custom.max} end
        local worst, was = 0, own
        local function Set(value)
            local from = now()
            item.set(item.key, value, false)
            if item.key == 'remaster_preset' then
                local mine = Prefs.GetFromCurrentProfile('options') or {}
                for key, v in O.RemasterPresetValues(4) do
                    local look = import('/lua/options/optionslogic.lua').FindOptionItem(key)
                    local level = O.RemasterPresetValues(value)
                    if tostring(value) == tostring(own) or not level then v = mine[key] if v == nil and look then v = look.default end else v = level[key] end
                    if look and look.set and v ~= nil then look.set(key, v, false) end
                end
            end
            local set = (now() - from) * 1000
            local longest, at, over, lost, _, shown = Frames(seconds, from, true)
            LOG(string.format("SMOOTH %d %s %s -> %s: longest %.0f ms after %.2f s, %d frames over 50 ms, %.0f ms lost, set itself %.0f ms, shown after %.2f s",
                pass, item.key, tostring(was), tostring(value), longest, at, over, lost, set, shown))
            if longest > worst then worst = longest end
            was = value
        end
        for _, value in values do if tostring(value) ~= tostring(own) then Set(value) Set(own) end end
        return worst
    end
    for _, item in items do if Walk(item, 1) > slow then table.insert(slowOnes, item) end end
    for _, item in slowOnes do Walk(item, 2) end
    base, _, over, lost, n = Frames(30)
    LOG(string.format("SMOOTH base: 30 s without a switch: longest %.0f ms, %d frames, %d over 50 ms, tick %d", base, n, over, GameTick()))
    LOG("TEST done: 0 failed (" .. table.getn(items) .. " options, " .. table.getn(slowOnes) .. " of them twice)")
    ExitApplication()
end)
