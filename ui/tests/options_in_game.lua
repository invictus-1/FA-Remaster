-- Every option of the picture switched in a running game (the deep bug check, 2026-12-28): the game stands still (paused, one camera),
-- each option of the Video and the Remastered tab is set to each of its values as the dialog sets it, a photo is taken of each, and
-- the option is set back. The runner (suite/options_in_game.py) reads the photos: none black, broken or full of one colour, and the
-- picture after each option set back is the one of before.
--   moho64ui --stage setup --session session_ai_cheats.lua --seed 7 --size 1280x720 --game-lua ui/tests/options_in_game.lua
--            --prefs <a copy> --frames 400000 --log out.log [-- /part <n> /parts <m>] [/still] (/still: the photos without a switch: the noise)
--            [/atx <x> /atz <z> /zoom <zoom> /pitch <pitch>] [/battle] [/ticks <n>]: where, two armies who fight, how long before the pause
-- Lines: "PHOTO <file> <key> <value>", the first and the one after each option with the value "back".
local O = import('/lua/options/options.lua')
local Prefs = import('/lua/user/prefs.lua')
local function Arg(name, other) return (GetCommandLineArg(name, 1) or {})[1] or other end
local part, parts = tonumber(Arg("/part", "1")), tonumber(Arg("/parts", "1"))
local still = HasCommandLineArg("/still")
local only = Arg("/only")
local failed = 0
local function check(what, got, wanted)
    if got == wanted then LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(wanted))
    end
end
-- (the PC's and the window's own; the card is lost and made again in tests of its own)
local leave = {primary_adapter = true, secondary_adapter = true, selectedlanguage = true, remaster_graphics_api = true, remaster_graphics_card = true,
    remaster_frame_rate = true, vsync = true}
local heard = {}
AddConsoleOutputReciever(function(text) table.insert(heard, text) end)
local function Photo(key, value)
    -- (the picture may be held while what a new setting needs is made ready: a photo of before then, 2027-01-01, the Linux port)
    local held, from = rawget(_G, 'moho64ui_SettingsHeld'), GetSystemTimeSeconds()
    while held and held() > 0 and GetSystemTimeSeconds() - from < 120 do WaitFrames(1) end
    heard = {}
    ConExecute("remaster_photo")
    local since = GetSystemTimeSeconds()  -- (by the clock: 3000 frames without a window are 0.3 s, and a slow drive once took 0.4 s for a file)
    while GetSystemTimeSeconds() - since < 30 do
        for _, line in heard do
            local _, _, name = string.find(line, "Photo saved: (.+) %(%d+x%d+%)$")  -- (the plain game has no string.match)
            if name then LOG("PHOTO " .. name .. " " .. key .. " " .. tostring(value)) return true end
        end
        WaitFrames(1)
    end
    check("a photo with " .. key .. " = " .. tostring(value), table.concat(heard, "|"), "saved")
    return false
end
ForkThread(function()
    WaitSeconds(3)
    local cam = GetCamera("WorldCamera")
    local x, z, zoom, pitch = tonumber(Arg("/atx")), tonumber(Arg("/atz")), tonumber(Arg("/zoom", "75")), tonumber(Arg("/pitch"))
    if x then
        cam:SnapTo({x, 20, z}, nil, zoom)
        WaitSeconds(1)
    end
    -- something of everything in the picture: units of the four factions, two shields with their power, ships, buildings; /battle: two
    -- armies of them, who fight
    local w, h = GetFrame(0).Width(), GetFrame(0).Height()
    local list = {
        {"uel0303", 0, .12, .35}, {"url0303", 0, .31, .35}, {"ual0303", 0, .50, .35}, {"xsl0303", 0, .69, .35}, {"ueb4202", 0, .88, .35},
        {"uel0401", 0, .12, .65}, {"url0402", 0, .31, .65}, {"ual0401", 0, .50, .65}, {"xsl0401", 0, .69, .65}, {"ueb1301", 0, .88, .65}}
    if HasCommandLineArg("/battle") then list = {
        {"ueb1301", 0, .90, .55}, {"ueb4202", 0, .70, .40}, {"ueb0101", 0, .84, .36}, {"ueb2301", 0, .56, .60}, {"uel0303", 0, .60, .52}, {"uel0401", 0, .76, .66},
        {"urb1301", 1, .08, .86}, {"urb4202", 1, .20, .84}, {"url0402", 1, .32, .82}, {"ual0303", 1, .42, .78}, {"xsl0303", 1, .46, .84}, {"xsb4202", 1, .60, .92},
        {"uea0203", 0, .60, .30}, {"uaa0203", 1, .36, .66}, {"ues0201", 0, .30, .20}, {"uas0201", 1, .12, .30}, {"urs0201", 1, .20, .12}, {"uel0208", 0, .80, .50}} end
    for _, u in list do ConExecuteSave("CreateUnit " .. u[1] .. " " .. u[2] .. " " .. math.floor(w * u[3]) .. " " .. math.floor(h * u[4])) end
    local ticks = GameTick()
    while GameTick() < ticks + tonumber(Arg("/ticks", "200")) do WaitFrames(1) end
    if pitch then
        local s = cam:SaveSettings()
        s.Pitch = pitch
        cam:RestoreSettings(s)
        WaitSeconds(1)
    end
    SelectUnits(nil)
    SessionRequestPause()
    WaitSeconds(6)  -- (the sea and the fog come to rest some seconds after the pause)
    check("the game stands still", SessionIsPaused() and true or false, true)
    local items = {}
    for _, tab in {'video', 'remaster'} do
        for _, item in (O.options[tab] or {items = {}}).items do
            if item.key and item.key ~= '' and item.set and item.type ~= 'button' and not leave[item.key] and (not only or string.find(item.key, only)) then table.insert(items, item) end
        end
    end
    table.sort(items, function(a, b) return a.key < b.key end)
    LOG("TEST note: " .. table.getn(items) .. " options")
    local before = Photo("start", "back")
    local seen = 0
    for i, item in items do
        if math.mod(i, parts) == math.mod(part, parts) then
            local own = (Prefs.GetFromCurrentProfile('options') or {})[item.key]
            if own == nil then own = item.default end
            local values, custom = {}, item.custom or {}
            if type(custom.states) == 'table' then for _, s in custom.states do table.insert(values, s.key) end
            elseif custom.max then values = {custom.min, (custom.min + custom.max) / 2, custom.max} end
            local function Set(value)
                if still then return end
                if item.set then item.set(item.key, value, false) end
                if item.key == 'remaster_preset' then  -- (a level: each look it holds; "back" is the profile's own of each)
                    local mine = Prefs.GetFromCurrentProfile('options') or {}
                    for key, v in O.RemasterPresetValues(4) do
                        local look = import('/lua/options/optionslogic.lua').FindOptionItem(key)
                        local level = O.RemasterPresetValues(value)
                        if tostring(value) == tostring(own) or not level then v = mine[key] if v == nil and look then v = look.default end else v = level[key] end
                        if look and look.set and v ~= nil then look.set(key, v, false) end
                    end
                end
            end
            for _, value in values do
                if tostring(value) ~= tostring(own) then
                    LOG("OPTION " .. item.key .. " = " .. tostring(value))
                    Set(value)
                    WaitSeconds(0.4)
                    if not Photo(item.key, value) then break end
                    seen = seen + 1
                end
            end
            Set(own)
            WaitSeconds(0.4)
            Photo(item.key, "back")
        end
    end
    check("photos were taken", seen > 0, true)
    SessionResume()
    ticks = GameTick()
    local gone = 0
    while GameTick() < ticks + 50 and gone < 100000 do WaitFrames(1) gone = gone + 1 end
    check("the game goes on", GameTick() >= ticks + 50, true)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
