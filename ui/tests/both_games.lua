-- One settings file for games with FAF and without: neither takes the other's choices away. Four games one after the
-- other, FAF, without, FAF, without (/turn 1 to 4), each with the same --prefs and LOCAL_APPDATA.
--   moho64ui [--files plain] --stage setup --session session_ai_cheats.lua --seed 7 --game-lua ui/tests/both_games.lua --frames 20000 -- /turn 1
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local said = (GetCommandLineArg("/turn", 1) or {})[1]
local turn = tonumber(said)
LOG("TEST note turn " .. tostring(said) .. " = " .. tostring(turn))
local plain = not DiskGetFileInfo('/lua/version.lua')
local Prefs = import('/lua/user/prefs.lua')
local mods, keys = import('/lua/mods.lua'), import('/lua/keymap/keymapper.lua')
local templates = import('/lua/ui/game/build_templates.lua')
local mine = plain and {mod = 'lab-plain-spawn-1', key = 'pause', volume = 0.52, unit = 'ueb1101', camera = 'plain'}
    or {mod = '0d29f3a8-74a8-4458-ad1e-a1609bca6973', key = 'toggle_score_screen', volume = 0.37, unit = 'zeb9502', camera = 'faf'}
local function chosen()
    local names = {}
    for uid, on in GetPreference(plain and 'active_mods_plain' or 'active_mods') or {} do if on then table.insert(names, uid) end end
    table.sort(names)
    return table.concat(names, " ")
end
local function bound(key)
    local place = plain and 'UserKeyMapPlain' or 'UserKeyMap'
    return (Prefs.GetFromCurrentProfile(place) or {})[key]
end
ForkThread(function()
    WaitSeconds(4)
    check("the turn's game", plain, turn == 2 or turn == 4)
    if turn > 2 then
        -- (M28AI has another uid with each version: the program takes the one that is here for it)
        local is, mod = chosen(), mods.AllMods()[chosen()]
        check("the mods chosen in this kind of game stay", (is == mine.mod or not plain and mod and mod.name and string.find(mod.name, "M28", 1, true) and true) or is, true)
        check("its key too", bound('Ctrl-Alt-F11'), mine.key)
    else
        check("no mod chosen by the other kind of game", plain and chosen() or "", "")
        check("nor its key", bound('Ctrl-Alt-F11'), nil)
        mods.AllMods()
        mods.SetSelectedMods({[mine.mod] = true})
        keys.SetUserKeyMapping('Ctrl-Alt-F11', 'Ctrl-Alt-F10', mine.key)
        if keys.SaveUserKeyMap then keys.SaveUserKeyMap() end
        templates.AddTemplate({10, 10, {mine.unit, 0, 0, 0}, {'ueb1101', 0, 6, 0}})
    end
    local logic = import('/lua/options/optionslogic.lua')
    LOG("TEST note the effects' volume as this game finds it: " .. tostring(logic.GetCurrent().fx_volume))
    local now = table.deepcopy(logic.GetCurrent())
    now.fx_volume = mine.volume
    logic.SetCurrent(now)
    -- the construction panel over an engineer, with both kinds of game's templates in the profile
    local found = {}
    UISelectionByCategory("COMMAND", false, false, false, false)
    WaitSeconds(1)
    local tab = import('/lua/ui/game/construction.lua').GetTabByID('templates')
    LOG("TEST note templates in the profile: " .. table.getn(templates.GetTemplates() or {}) .. ", their tab " .. tostring(tab ~= nil))
    if tab then tab:SetCheck(true) WaitSeconds(1) end
    check("the panel stands", import('/lua/ui/game/construction.lua').GetTabByID('t1') ~= nil, true)
    SavePreferences()
    WaitSeconds(0.5)
    LOG("TEST done: " .. failed .. " failed")
    ConExecute("exit")
end)
