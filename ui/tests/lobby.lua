-- The lobby object in its local form, checked from the script side.
--   moho64ui --init <init.lua> --stage setup --lua ui/tests/lobby.lua --frames 2 --log out.log
-- Every check logs "TEST ok ..." or "TEST FAIL ..."; the last line is "TEST done: <n> failed".
local LobbyComm = import("/lua/ui/lobby/lobbyComm.lua")

local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end

local lobby = LobbyComm.CreateLobbyComm("None", 0, "Tester", nil, nil)
check("a lobby is made", lobby ~= nil and not IsDestroyed(lobby), true)
check("it has the script class's functions", type(lobby.Hosting), "function")
check("before hosting the local id is -1, as a string", lobby:GetLocalPlayerID(), "-1")
check("not host yet", lobby:IsHost(), false)
check("the local player's name", lobby:GetLocalPlayerName(), "Tester")
check("no port without a network protocol", lobby:GetLocalPort(), nil)

local hosting = 0
lobby.Hosting = function(self) hosting = hosting + 1 end
lobby:HostGame()
check("HostGame calls Hosting once", hosting, 1)
check("the host gets the id 0", lobby:GetLocalPlayerID(), "0")
check("host now", lobby:IsHost(), true)
check("hosting twice is an error", pcall(lobby.HostGame, lobby), false)
check("nobody else is in it", table.getn(lobby:GetPeers()), 0)
check("names stay as they are", lobby:MakeValidGameName("My Game") .. "|" .. lobby:MakeValidPlayerName("0", "Tester"), "My Game|Tester")
lobby:BroadcastData({ Type = "Test" })

-- launching: the host starts a session from the game configuration; a configuration whose
-- scenario file does not exist cannot start, and the script hears why
local heard = {}
lobby.LaunchFailed = function(self, reasonKey) table.insert(heard, "failed:" .. tostring(reasonKey)) end
lobby.GameLaunched = function(self) table.insert(heard, "launched") end
lobby:LaunchGame({ GameOptions = { ScenarioFile = "/maps/x/x_scenario.lua" }, PlayerOptions = {}, Observers = {}, GameMods = {} })
check("a launch that cannot start calls LaunchFailed with the reason", table.concat(heard, " "), "failed:NoConfig")

local uidLobby = LobbyComm.CreateLobbyComm("None", 0, "Other", "42", nil)
check("a given id is kept", uidLobby:GetLocalPlayerID(), "42")
uidLobby:Destroy()
check("Destroy", IsDestroyed(uidLobby), true)
check("the wrong number of arguments is an error", pcall(InternalCreateLobby, LobbyComm.LobbyComm, "None", 0), false)
lobby:Destroy()

-- The program's own game options (ui/data/hook): in the game's list beside the game's own, each
-- with a default that is one of its values.
local options = {}
for _, option in import('/lua/ui/lobby/lobbyOptions.lua').globalOpts do
    options[option.key] = option
end
check("the game's own options are there", options.FogOfWar ~= nil and options.Victory ~= nil, true)
for _, key in {'RemasterDayStart', 'RemasterDayLength', 'RemasterWeather', 'RemasterMapEdge', 'RemasterWatchAfterDefeat', 'RemasterPathWork'} do
    local option = options[key]
    local default = option and option.values[option.default]
    check("the option " .. key .. " is in the list with a default", default ~= nil, true)
end
do  -- fog of war with black ground: a third value behind the game's own two, which keep their places
    local fog, keys = options.FogOfWar, {}
    for i, value in fog.values do keys[i] = value.key end
    check("Fog of War has the game's own values, then ours", table.concat(keys, " "), 'explored none unexplored')
    check("and the game's own default", keys[fog.default], 'explored')
end
do  -- the unit cap past the game's own values, and walls and storages outside it (GitHub issue 15; 2026-12-30)
    local cap, free, keys = options.UnitCap, options.RemasterFreeCap, {}
    for i, value in cap.values do keys[i] = type(value) == 'table' and value.key or value end
    local all = table.concat(keys, " ")
    check("the unit cap's own values stay, ours follow", string.find(all, "1000 .*2000 3000 4000 5000 6000 7000 8000 9000 10000$") ~= nil or
        string.find(all, "1000 2000 3000 4000 5000 6000 7000 8000 9000 10000$") ~= nil, true)
    check("each value once", string.find(all, "10000 .*10000") == nil, true)
    check("the game's own default stays", keys[cap.default], DiskGetFileInfo('/lua/version.lua') and '1000' or '500')
    check("a high value says that it needs a strong PC", string.find(cap.values[table.getn(cap.values)].help, "10000 units per player may be in play. High values need a strong PC", 1, true) ~= nil, true)
    check("walls and storage count unless chosen", free.values[free.default].key .. " " .. free.values[2].key, 'count walls_storage')
    local at = {}
    for i, option in import('/lua/ui/lobby/lobbyOptions.lua').globalOpts do at[option.key] = i end
    check("and stand right after the unit cap", at.RemasterFreeCap - at.UnitCap, 1)
end
check("Watch after Defeat is on unless chosen (Chris's pick), Off the original's way", options.RemasterWatchAfterDefeat.values[options.RemasterWatchAfterDefeat.default].key .. " " ..
    options.RemasterWatchAfterDefeat.values[2].key, 'on off')
check("big groups set off together unless the original's way is chosen", options.RemasterPathWork.values[options.RemasterPathWork.default].key .. " " ..
    options.RemasterPathWork.values[2].key, 'fast original')
check("a game starts in the morning unless chosen (Chris, 2026-10-18)", options.RemasterDayStart.values[options.RemasterDayStart.default].key, 'morning')
check("and the map's own light is the first choice", options.RemasterDayStart.values[1].key, 'map')
check("a day takes twenty minutes unless chosen", options.RemasterDayLength.values[options.RemasterDayLength.default], '20')
check("the map's edge has no machinery unless chosen (Chris's choice)", options.RemasterMapEdge.values[options.RemasterMapEdge.default].key, 'beyond')
check("and the original's frame is the other choice", options.RemasterMapEdge.values[2].key, 'frame')
check("and the mirrored map, the earlier look, the third (the sculpted land is the first's since 2026-11-10)", options.RemasterMapEdge.values[3].key, 'mirror')
check("the first says so", string.find(options.RemasterMapEdge.values[1].help, "sculpted land", 1, true) ~= nil, true)

-- The program's own looks: options of each player in the Options menu's Remastered tab (after Video; Chris,
-- 2026-11-08), applied at the start (optionslogic.Apply) and when changed. One map of both tabs (the game's
-- own graphics settings stay in Video; headers have the key '').
local video = {}
for _, tab in {'video', 'remaster'} do
    for _, item in import('/lua/options/options.lua').options[tab].items do
        video[item.key] = item
    end
end
-- The Remastered tab itself (docs/ui-options-layout.md): after Video, the game's Video again its own, every key a
-- preset level sets on the preset's own page, each option in one tab only, eight sections, and our tips shown
do
    local O = import('/lua/options/options.lua')
    check("the tabs: gameplay, ui, video, remaster, sound", table.concat(O.optionsOrder, " "), "gameplay ui video remaster sound")
    check("the Remastered tab's title", O.options.remaster.title, "Remastered")
    local inVideo = {}
    for _, item in O.options.video.items do
        if type(item.key) == 'string' and string.find(item.key, '^remaster_') then table.insert(inVideo, item.key) end
    end
    check("the Video tab has none of ours but the signpost to the Remastered tab", table.concat(inVideo, " "), "remaster_show_tab")
    local last, beforeLast = O.options.video.items[table.getn(O.options.video.items)], O.options.video.items[table.getn(O.options.video.items) - 1]
    check("Video ends with the header FA Remastered and its Show button", beforeLast.type .. " " .. beforeLast.title .. " | " ..
        last.type .. " " .. last.custom.text, "header FA Remastered | button Show")
    local remaster, headers, empty, more = {}, {}, 0, false
    local items = O.options.remaster.items
    check("its first row: Go to Section", items[1].key .. " " .. items[1].type, "remaster_goto_section toggle")
    for i, item in items do
        if item.type == 'header' then
            table.insert(headers, item.title)
            if item.title == "More" then more = true end
            if not items[i + 1] or items[i + 1].type == 'header' then empty = empty + 1 end
        else
            remaster[item.key] = item
        end
    end
    check("eight sections under the game's header rows", table.concat(headers, "|"),
        "Preset|Display & Performance|Sky & Light|Ground & Weather|Water|Effects & Battle|Units & Readability|Picture & Camera")
    check("the Preset is the first option of the tab, under its header", items[2].type .. " " .. items[2].title .. " " .. tostring(items[3].key), "header Preset remaster_preset")
    do
        local rates = {}
        for _, s in remaster.remaster_frame_rate.custom.states do table.insert(rates, tostring(s.key)) end
        check("Frame Rate's choices", table.concat(rates, " "), "vsync uncapped 60 90 120 144 165 240")
    end
    check("none empty, and no look left over for a section More", empty .. " " .. tostring(more), "0 false")
    check("Go to Section names the eight, and all of them", table.getn(items[1].custom.states) .. " " .. items[1].custom.states[5].text .. ", " .. items[1].custom.states[9].text, "9 Water, All Sections Open")
    check("82 rows: Go to Section, 8 headers, 73 options", table.getn(items), 82)
    check("Haze & Mist is on the tab, set by no preset level (a taste setting)", tostring(remaster.remaster_haze_mist ~= nil) .. " " ..
        tostring(O.RemasterPresetValues(4).remaster_haze_mist) .. " " .. tostring(O.RemasterPresetValues(0).remaster_haze_mist), "true nil nil")
    local missing = {}
    for key in O.RemasterPresetValues(4) do
        if not remaster[key] then table.insert(missing, key) end
    end
    if not remaster.remaster_preset then table.insert(missing, 'remaster_preset') end
    check("every key a preset level sets is on the preset's tab", table.concat(missing, " "), "")
    -- the nine of Display & Performance (Graphics Card since 2026-12-24, Snow Bake since 2026-12-25) are exactly the ones no level touches
    local before, touched, inSection = {}, {}, false
    for i = 1, table.getn(items) do
        if items[i].type == 'header' then
            inSection = items[i].title == "Display & Performance"
        elseif inSection then
            table.insert(before, items[i].key)
            if O.RemasterPresetValues(4)[items[i].key] ~= nil or O.RemasterPresetValues(0)[items[i].key] ~= nil then
                table.insert(touched, items[i].key)
            end
        end
    end
    check("Display & Performance: nine, none set by a preset level", table.getn(before) .. " [" .. table.concat(touched, " ") .. "]", "9 []")
    local seen, twice = {}, {}
    for _, tabKey in O.optionsOrder do
        for _, item in O.options[tabKey].items do
            if item.type ~= 'header' then
                if seen[item.key] then table.insert(twice, item.key) end
                seen[item.key] = tabKey
            end
        end
    end
    check("every option in one tab only", table.concat(twice, " "), "")
    check("ours in Interface and Gameplay stayed there", tostring(seen.remaster_color_vision) .. " " .. tostring(seen.remaster_path_preview)
        .. " " .. tostring(seen.remaster_score_extras) .. " " .. tostring(seen.remaster_import_faf_keys) .. " " .. tostring(seen.remaster_sim_order)
        .. " " .. tostring(seen.remaster_path_work), "ui ui ui ui gameplay gameplay")
    local function headerAbove(tabKey, key)
        local h = nil
        for _, item in O.options[tabKey].items do
            if item.type == 'header' then h = item.title end
            if item.key == key then return h end
        end
    end
    check("each under a header FA Remastered", tostring(headerAbove('ui', 'remaster_color_vision')) .. "|" ..
        tostring(headerAbove('ui', 'remaster_import_faf_keys')) .. "|" .. tostring(headerAbove('gameplay', 'remaster_sim_order')),
        "FA Remastered|FA Remastered|FA Remastered")
    local Tips = import('/lua/ui/help/tooltips.lua').Tooltips
    local tipless, wrong = {}, {}
    for _, tabKey in O.optionsOrder do
        for _, item in O.options[tabKey].items do
            if type(item.key) == 'string' and string.find(item.key, '^remaster_') then
                local t = Tips['options_' .. item.key]
                if not item.tip then table.insert(tipless, item.key)
                elseif not t or t.description ~= item.tip or t.title ~= item.title then table.insert(wrong, item.key) end
            end
        end
    end
    check("every option of ours has a tip", table.concat(tipless, " "), "")
    check("and the dialog's tooltip shows it (Tooltips['options_' .. key])", table.concat(wrong, " "), "")
end
for _, key in {'remaster_effects', 'remaster_effects_quality', 'remaster_tracers', 'remaster_rich_ground', 'remaster_snow_tracks', 'remaster_snow_bake'} do
    check("the Remastered tab has " .. key, video[key] ~= nil and video[key].set ~= nil, true)
end
check("the remastered effects are on unless chosen", video.remaster_effects and video.remaster_effects.default, 1)
check("the options took effect at the start", moho64ui_Looks().remasteredEffects, true)
video.remaster_tracers.set('remaster_tracers', 0, false)
check("a look switched off in the menu is off", moho64ui_Looks().tracers, false)
video.remaster_tracers.set('remaster_tracers', 1, false)
video.remaster_effects_quality.set('remaster_effects_quality', 0.5, false)
check("and the effects quality follows", moho64ui_Looks().effectsQuality, 0.5)
video.remaster_effects_quality.set('remaster_effects_quality', 1, false)
-- (on a 4K screen Balanced and FSR 3 from the first start: Chris, 2026-12-25; this test runs on both sizes)
local wide, high = moho64ui_WindowPixels(0)
local large = wide * high >= 7000000
check("the Remastered tab has Render Scale (FSR 1 or FSR 3 scale it up), off unless chosen or the screen is large", video.remaster_upscale and string.format("%.2f", video.remaster_upscale.default), large and "0.59" or "1.00")
-- FSR 3 (the renderer's request 30): off unless chosen; on, the scene is drawn with one sample a pixel
-- (FAF 3840, 2026-11-04: new games are made by 3840's rules, and the menus name that version too: Chris)
check("the front end's GetVersion: the version new games are made with", GetVersion(), "1.5.3840")
check("the Remastered tab has Temporal Upscaling (FSR 3), off unless chosen or the screen is large", video.remaster_temporal_upscale and video.remaster_temporal_upscale.default, large and 1 or 0)
video.remaster_temporal_upscale.set('remaster_temporal_upscale', 1, false)
check("on: FSR 3, and the anti-aliasing gives way (one sample a pixel)", tostring(moho64ui_Looks().temporalUpscale) .. " " .. moho64ui_Looks().samplesDrawn, "true 1")
video.remaster_temporal_upscale.set('remaster_temporal_upscale', 0, false)
-- (Frame Generation on keeps one sample too: render request 52, 2026-11-03; the test's preferences may have it on)
check("off again: the anti-aliasing's samples (one while Frame Generation is on)", moho64ui_Looks().samplesDrawn,
      moho64ui_Looks().frameGeneration and 1 or moho64ui_Looks().sceneSamples)
-- Every remastered look ON unless chosen (Chris, 2026-10-18); Frame Generation off (a speed trade-off)
for _, key in {'remaster_atmosphere', 'remaster_soft_shadows', 'remaster_weather_effects', 'remaster_ground_detail',
               'remaster_water_ripples', 'remaster_lens', 'remaster_battle_effects', 'remaster_energy_shields',
               'remaster_hidden_outlines'} do
    check("the Remastered tab has " .. key .. ", on unless chosen", video[key] and video[key].default, 1)
end
check("Frame Generation off unless chosen", video.remaster_frame_generation.default, 0)
check("Sea Sparkle off unless chosen (Chris, 2026-11-06: the sea is better without it)", video.remaster_sea_sparkle and video.remaster_sea_sparkle.default, 0)
do  -- Fine Metal Detail (render request 85; Chris 2026-12-09 after its cost: "Turn it on by default"): in the presets as Close-up Detail
    local O = import('/lua/options/options.lua')
    local levels = {}
    for level = 0, 4 do table.insert(levels, tostring(O.RemasterPresetValues(level).remaster_fine_metal)) end
    check("Fine Metal Detail on unless chosen, on in the program, in the presets as Close-up Detail (Off: off)",
        tostring(video.remaster_fine_metal and video.remaster_fine_metal.default) .. " " .. tostring(moho64ui_Looks().fineMetal) .. " " ..
        table.concat(levels, " "), "1 true 0 1 1 1 1")
    video.remaster_fine_metal.set('remaster_fine_metal', 0, false)
    check("Fine Metal Detail switched off in the menu reaches the program", moho64ui_Looks().fineMetal, false)
    ConExecute("remaster_fine_metal 1")
    check("and the console's remaster_fine_metal 1 turns it on", moho64ui_Looks().fineMetal, true)
    video.remaster_fine_metal.set('remaster_fine_metal', 1, false)
end
do  -- the renderer's looks of 2026-12-22 (its request 104): Deeper Clouds, Light of Fires and Shots, Light in the Shallows; and Open Sea (107)
    local O = import('/lua/options/options.lua')
    local function Now() local l = moho64ui_Looks() return tostring(l.deepClouds) .. " " .. tostring(l.effectsLight) .. " " .. tostring(l.shallowLight) .. " " .. tostring(l.openSea) end
    check("the four new looks: Full, On, On, On unless chosen", tostring(video.remaster_deep_clouds.default) .. " " ..
        tostring(video.remaster_effects_light.default) .. " " .. tostring(video.remaster_shallow_light.default) .. " " ..
        tostring(video.remaster_open_sea.default) .. " | " .. Now(), "2 1 1 1 | 2 true true true")
    local levels = {}
    for level = 0, 4 do
        local v = O.RemasterPresetValues(level)
        table.insert(levels, v.remaster_deep_clouds .. v.remaster_effects_light .. v.remaster_shallow_light .. v.remaster_open_sea)
    end
    check("in the presets: Off none, Low the light clouds, the shallows and the open sea, Medium the fires' light too, High and Ultra all",
        table.concat(levels, " "), "0000 1011 1111 2111 2111")
    for _, key in {'remaster_deep_clouds', 'remaster_effects_light', 'remaster_shallow_light', 'remaster_open_sea'} do video[key].set(key, 0, false) end
    check("each switched off in the menu reaches the program", Now(), "0 false false false")
    video.remaster_deep_clouds.set('remaster_deep_clouds', 1, false)
    check("Deeper Clouds: Light", Now(), "1 false false false")
    ConExecute("remaster_deep_clouds full")
    ConExecute("remaster_effects_light 1")
    ConExecute("remaster_shallow_light 1")
    ConExecute("remaster_open_sea 1")
    check("and the console turns them on again", Now(), "2 true true true")
    -- Aeon Construction (Chris, 2026-12-22: blue, gold beside it): a taste, in no preset level
    local states, inAny = {}, false
    for _, s in video.remaster_aeon_build.custom.states do table.insert(states, s.text .. "=" .. s.key) end
    for level = 0, 4 do inAny = inAny or O.RemasterPresetValues(level).remaster_aeon_build ~= nil end
    check("Aeon Construction: Blue unless chosen, in no preset level", table.concat(states, " ") .. " | " .. video.remaster_aeon_build.default .. " " ..
        moho64ui_Looks().aeonBuild .. " " .. tostring(inAny), "Blue=1 Gold=2 Earlier=0 | 1 1 false")
    video.remaster_aeon_build.set('remaster_aeon_build', 2, false)
    local gold = moho64ui_Looks().aeonBuild
    video.remaster_aeon_build.set('remaster_aeon_build', 0, false)
    check("Gold and Earlier reach the program", gold .. " " .. moho64ui_Looks().aeonBuild, "2 0")
    ConExecute("remaster_aeon_build blue")
    check("and the console's blue", moho64ui_Looks().aeonBuild, 1)
    -- Seraphim Construction (Chris, 2026-12-24), in the same way
    states, inAny = {}, false
    for _, s in video.remaster_sera_build.custom.states do table.insert(states, s.text .. "=" .. s.key) end
    for level = 0, 4 do inAny = inAny or O.RemasterPresetValues(level).remaster_sera_build ~= nil end
    check("Seraphim Construction: Drawn in Light unless chosen, in no preset level", table.concat(states, " ") .. " | " .. video.remaster_sera_build.default ..
        " " .. tostring(moho64ui_Looks().seraBuild) .. " " .. tostring(inAny), "Drawn in Light=1 Earlier=0 | 1 true false")
    video.remaster_sera_build.set('remaster_sera_build', 0, false)
    check("Earlier reaches the program", tostring(moho64ui_Looks().seraBuild), "false")
    ConExecute("remaster_sera_build light")
    check("and the console's light", tostring(moho64ui_Looks().seraBuild), "true")
    -- a profile that chose a level before these looks were there: the level's values, not the defaults
    local Prefs = import('/lua/user/prefs.lua')
    local saved, old = Prefs.GetFromCurrentProfile('options') or {}, {}
    for key, value in saved do old[key] = value end
    local function Begins(level)
        local o = {}
        for key, value in old do o[key] = value end
        o.remaster_deep_clouds, o.remaster_effects_light, o.remaster_shallow_light, o.remaster_open_sea, o.remaster_preset = nil, nil, nil, nil, level
        Prefs.SetToCurrentProfile('options', o)
        local now = import('/lua/options/optionslogic.lua').GetCurrent()
        return tostring(now.remaster_deep_clouds) .. tostring(now.remaster_effects_light) .. tostring(now.remaster_shallow_light) .. tostring(now.remaster_open_sea)
    end
    check("a profile with a level from before them begins with that level's values", Begins(0) .. " " .. Begins(1) .. " " .. Begins(2) .. " " ..
        Begins(3) .. " " .. Begins(4) .. " " .. Begins(5) .. " " .. Begins(nil), "0000 1011 1111 2111 2111 2111 2111")
    Prefs.SetToCurrentProfile('options', old)
end
do  -- Real Ocean (2026-12-25; the renderer's SetRealOcean): out of Weather Effects, and no player's picture changes by it
    local O = import('/lua/options/options.lua')
    local same = {}
    for level = 0, 4 do
        local v = O.RemasterPresetValues(level)
        table.insert(same, tostring(v.remaster_real_ocean == v.remaster_weather_effects))
    end
    check("Real Ocean in the presets as Weather Effects", table.concat(same, " "), "true true true true true")
    local Prefs = import('/lua/user/prefs.lua')
    local old = Prefs.GetFromCurrentProfile('options') or {}
    local function Begins(weather)
        local o = {}
        for key, value in old do o[key] = value end
        o.remaster_real_ocean, o.remaster_weather_effects = nil, weather
        Prefs.SetToCurrentProfile('options', o)
        return tostring(import('/lua/options/optionslogic.lua').GetCurrent().remaster_real_ocean)
    end
    check("a profile without it: as its Weather Effects are, on where it has neither", Begins(0) .. " " .. Begins(1) .. " " .. Begins(nil), "0 1 1")
    Prefs.SetToCurrentProfile('options', old)
    ConExecute("remaster_weather_effects 0")
    ConExecute("remaster_real_ocean 1")
    check("the ocean without the weather effects", tostring(moho64ui_Looks().realOcean) .. " " .. tostring(moho64ui_Looks().weatherEffects), "true false")
    ConExecute("remaster_weather_effects 1")
    video.remaster_real_ocean.set('remaster_real_ocean', 0, false)
    check("and the other way round", tostring(moho64ui_Looks().realOcean) .. " " .. tostring(moho64ui_Looks().weatherEffects), "false true")
    video.remaster_real_ocean.set('remaster_real_ocean', 1, false)
end
do  -- (Chris, 2026-11-06: it adds input delay; no preset level, Ultra included, turns it on, and its tip says so)
    local O, on = import('/lua/options/options.lua'), false
    for level = 0, 4 do on = on or (O.RemasterPresetValues(level).remaster_frame_generation or 0) ~= 0 end
    check("no preset level turns Frame Generation on", on, false)
    check("its tip says it adds input delay", string.find(video.remaster_frame_generation.tip, "ADDS INPUT DELAY", 1, true) ~= nil, true)
end
-- The renderer's looks from Chris's big test (2026-11-01): each on unless chosen, the earlier look kept as Off, in no
-- preset level; at the start the program has their defaults (the test's preferences choose none of them)
for _, key in {'remaster_clear_water', 'remaster_ship_motion', 'remaster_clear_streams', 'remaster_ship_waves', 'remaster_ocean_glitter', 'remaster_shore_soak', 'remaster_gateway', 'remaster_warpin_colours', 'remaster_water_mirror', 'remaster_ghost_look', 'remaster_guide',
               'remaster_cloak_look', 'remaster_stealth_veil', 'remaster_unit_detail', 'remaster_cloud_layout', 'remaster_storm_clouds', 'remaster_night_sky'} do
    check("the Remastered tab has " .. key .. ", on unless chosen", video[key] and video[key].set ~= nil and video[key].default, 1)
end
check("Shield Bending: Subtle unless chosen, of Off, Subtle and Full", video.remaster_shield_bend and
    video.remaster_shield_bend.default .. " " .. table.getn(video.remaster_shield_bend.custom.states), "1 3")
check("Unit Glow at Night: a slider, 75 of 100 unless chosen", video.remaster_unit_glow and
    video.remaster_unit_glow.type .. " " .. video.remaster_unit_glow.default .. " " .. video.remaster_unit_glow.custom.max, "slider 75 100")
check("Haze & Mist: a slider, 100 of 0..200 in steps of 10 unless chosen", video.remaster_haze_mist and
    video.remaster_haze_mist.type .. " " .. video.remaster_haze_mist.default .. " " .. video.remaster_haze_mist.custom.min .. " " ..
    video.remaster_haze_mist.custom.max .. " " .. video.remaster_haze_mist.custom.inc, "slider 100 0 200 10")
check("Sharpen: a slider, 50 of 100 unless chosen", video.remaster_sharpen and
    video.remaster_sharpen.type .. " " .. video.remaster_sharpen.default .. " " .. video.remaster_sharpen.custom.max, "slider 50 100")
do
    local l = moho64ui_Looks()
    check("the program starts with them on", tostring(l.oceanGlitter) .. " " .. tostring(l.shoreSoak) .. " " .. tostring(l.remasteredGate) ..
        " " .. tostring(l.ghostLook) .. " " .. tostring(l.guideOverGrass) .. " " .. tostring(l.cloakLook) .. " " .. tostring(l.stealthLook) .. " " .. tostring(not l.seaSparkle) ..
        " " .. tostring(l.unitDetail) .. " " .. tostring(l.cloudMix) .. " " .. tostring(l.stormCells) .. " " .. tostring(l.starryNight),
        "true true true true true true true true true true true true")
    check("Shield Bending Subtle, the units' glow 0.75, sharpening 0.5", l.shieldBend .. " " .. l.unitGlow .. " " .. l.sharpen, "1 0.75 0.5")
    -- Cloud Layout (the renderer's requests 56 and 75): Mixed unless chosen; Varied and Even reach the program
    check("Cloud Layout starts Mixed", tostring(l.cloudLayout) .. " " .. tostring(l.cloudMix), "1 true")
    local states = {}
    for _, s in video.remaster_cloud_layout.custom.states do table.insert(states, s.text .. "=" .. tostring(s.key)) end
    check("its three choices, Mixed the default", table.concat(states, " ") .. " | " .. tostring(video.remaster_cloud_layout.default), "Even=0 Mixed=1 Varied=2 | 1")
    video.remaster_cloud_layout.set('remaster_cloud_layout', 2, false)
    check("Varied is 2 in the program", tostring(moho64ui_Looks().cloudLayout) .. " " .. tostring(moho64ui_Looks().cloudMix), "2 true")
    video.remaster_cloud_layout.set('remaster_cloud_layout', 0, false)
    check("Even is 0", tostring(moho64ui_Looks().cloudLayout) .. " " .. tostring(moho64ui_Looks().cloudMix), "0 false")
    video.remaster_cloud_layout.set('remaster_cloud_layout', 1, false)
    check("and Mixed 1 again", moho64ui_Looks().cloudLayout, 1)
    check("the haze and mist as made", l.hazeMist, 1)
end
video.remaster_ocean_glitter.set('remaster_ocean_glitter', 0, false)
video.remaster_ghost_look.set('remaster_ghost_look', 0, false)
video.remaster_stealth_veil.set('remaster_stealth_veil', 0, false)
check("Ocean Glitter, Ghost Look and Stealth Veil switched off in the menu are off", tostring(moho64ui_Looks().oceanGlitter) .. " " ..
    tostring(moho64ui_Looks().ghostLook) .. " " .. tostring(moho64ui_Looks().stealthLook), "false false false")
do  -- Stealth Veil (Chris, 2026-12-26): Off, Flowing (the default, and what "on" was), Calm
    local function Veil() local l = moho64ui_Looks() return tostring(l.stealthLook) .. " " .. tostring(l.calmVeil) end
    local states, levels = {}, {}
    for _, s in video.remaster_stealth_veil.custom.states do table.insert(states, s.text .. "=" .. s.key) end
    for level = 0, 4 do table.insert(levels, tostring(import("/lua/options/options.lua").RemasterPresetValues(level).remaster_stealth_veil)) end
    check("Stealth Veil: its three choices, Flowing the default, on from Low up", table.concat(states, " ") .. " | " .. video.remaster_stealth_veil.default ..
        " | " .. table.concat(levels, " "), "<LOC _Off>=0 Flowing=1 Calm=2 | 1 | 0 1 1 1 1")
    video.remaster_stealth_veil.set('remaster_stealth_veil', 2, false)
    check("Calm reaches the program", Veil(), "true true")
    video.remaster_stealth_veil.set('remaster_stealth_veil', 0, false)
    check("Off after Calm", Veil(), "false false")
    video.remaster_stealth_veil.set('remaster_stealth_veil', 1, false)
    check("Flowing, as a kept \"on\" is", Veil(), "true false")
    local got = ""
    for _, word in { "calm", "flowing", "off", "on", "2", "1", "0", "nonsense" } do
        ConExecute("remaster_stealth_veil " .. word)
        got = got .. Veil() .. ", "
    end
    check("the console's words", got, "true true, true false, false false, true false, true true, true false, false false, false false, ")
end
video.remaster_ocean_glitter.set('remaster_ocean_glitter', 1, false)
video.remaster_ghost_look.set('remaster_ghost_look', 1, false)
video.remaster_stealth_veil.set('remaster_stealth_veil', 1, false)
video.remaster_shield_bend.set('remaster_shield_bend', 2, false)
check("Full Shield Bending chosen in the menu reaches the program", moho64ui_Looks().shieldBend, 2)
video.remaster_shield_bend.set('remaster_shield_bend', 0, false)
check("and Off", moho64ui_Looks().shieldBend, 0)
video.remaster_shield_bend.set('remaster_shield_bend', 1, false)
video.remaster_unit_glow.set('remaster_unit_glow', 100, false)
video.remaster_sharpen.set('remaster_sharpen', 0, false)
check("the sliders at 100 and 0: the earlier glow, no sharpening", moho64ui_Looks().unitGlow .. " " .. moho64ui_Looks().sharpen, "1 0")
video.remaster_unit_glow.set('remaster_unit_glow', 75, false)
video.remaster_sharpen.set('remaster_sharpen', 50, false)
video.remaster_haze_mist.set('remaster_haze_mist', 0, false)
check("Haze & Mist at 0 in the menu: clear air", moho64ui_Looks().hazeMist, 0)
video.remaster_haze_mist.set('remaster_haze_mist', 200, false)
check("at 200: twice as thick", moho64ui_Looks().hazeMist, 2)
ConExecute("remaster_haze_mist 7")
check("the console's remaster_haze_mist stays inside 0..2", moho64ui_Looks().hazeMist, 2)
ConExecute("remaster_haze_mist 0.6")
ConExecute("remaster_haze_mist")
check("and the bare name keeps the amount", string.format("%.2f", moho64ui_Looks().hazeMist), "0.60")
video.remaster_haze_mist.set('remaster_haze_mist', 100, false)
check("back at 100: as made", moho64ui_Looks().hazeMist, 1)
ConExecute("remaster_shield_bend full")
check("the console's remaster_shield_bend takes the words", moho64ui_Looks().shieldBend, 2)
ConExecute("remaster_shield_bend subtle")
do
    local O = import('/lua/options/options.lua')
    -- in every preset level by the renderer's costs (options.lua remasterPresets, 2026-11-04): High and Ultra their
    -- defaults, Medium without Sharpen, Low without Shore Soak too, Off the earlier looks (Ghost and Cloak the original's)
    local keys = {'remaster_ocean_glitter', 'remaster_shore_soak', 'remaster_shield_bend', 'remaster_unit_glow', 'remaster_sharpen',
                  'remaster_gateway', 'remaster_ghost_look', 'remaster_guide', 'remaster_cloak_look', 'remaster_stealth_veil',
                  'remaster_sea_sparkle', 'remaster_unit_detail', 'remaster_cloud_layout', 'remaster_storm_clouds', 'remaster_night_sky'}
    local function line(level)
        local values, out = O.RemasterPresetValues(level), {}
        for _, key in keys do table.insert(out, tostring(values[key])) end
        return table.concat(out, " ")
    end
    check("Ultra has them at their defaults", line(4), "1 1 1 75 50 1 1 1 1 1 0 1 1 1 1")
    check("High the same", line(3), line(4))
    check("Medium without Sharpen", line(2), "1 1 1 75 0 1 1 1 1 1 0 1 1 1 1")
    check("Low without Shore Soak too", line(1), "1 0 1 75 0 1 1 1 1 1 0 1 1 1 1")
    check("Off: the earlier looks, Ghost and Cloak the original's", line(0), "0 0 2 100 0 0 1 0 1 0 0 0 0 0 0")
    -- Warp-in in Faction Colours (the renderer's request 67, 2026-11-10): on from Low up, the earlier warp-in in Off
    check("Warp-in in Faction Colours: off in Off, on from Low", O.RemasterPresetValues(0).remaster_warpin_colours .. " " ..
        O.RemasterPresetValues(1).remaster_warpin_colours .. " " .. O.RemasterPresetValues(4).remaster_warpin_colours, "0 1 1")
    check("the program has it on at the start", moho64ui_Looks().warpInColours, true)
    video.remaster_warpin_colours.set('remaster_warpin_colours', 0, false)
    check("Off chosen in the menu reaches the program", moho64ui_Looks().warpInColours, false)
    video.remaster_warpin_colours.set('remaster_warpin_colours', 1, false)
    check("and On again", moho64ui_Looks().warpInColours, true)
    -- Effects Mirrored in Water (the renderer's request 69, 2026-11-10): on from Medium up by its cost, off below
    check("Effects Mirrored in Water: off in Off and Low, on from Medium", O.RemasterPresetValues(0).remaster_water_mirror .. " " ..
        O.RemasterPresetValues(1).remaster_water_mirror .. " " .. O.RemasterPresetValues(2).remaster_water_mirror .. " " ..
        O.RemasterPresetValues(4).remaster_water_mirror, "0 0 1 1")
    check("the program has it on at the start", moho64ui_Looks().waterFxMirror, true)
    video.remaster_water_mirror.set('remaster_water_mirror', 0, false)
    check("Off chosen in the menu reaches the program", moho64ui_Looks().waterFxMirror, false)
    ConExecute("remaster_water_mirror 1")
    check("and its console command sets it on again", moho64ui_Looks().waterFxMirror, true)
end
check("the Photographic Look: Off unless chosen, and its five choices", video.remaster_photo_look and
    video.remaster_photo_look.default .. " " .. table.getn(video.remaster_photo_look.custom.states), "0 5")
video.remaster_photo_look.set('remaster_photo_look', 4, false)
check("Cold War chosen in the menu reaches the program", moho64ui_Looks().photoLook, 4)
video.remaster_photo_look.set('remaster_photo_look', 0, false)
check("and Off again", moho64ui_Looks().photoLook, 0)
-- Clear Water (the renderer's [clearwater]; Chris, 2026-12-16: on by default, the old water kept as Off), in no preset level
check("Clear Water is on at the start", moho64ui_Looks().clearWater, true)
video.remaster_clear_water.set('remaster_clear_water', 0, false)
check("Clear Water off reaches the program", moho64ui_Looks().clearWater, false)
ConExecute("remaster_clear_water 1")
check("the console's remaster_clear_water 1 turns it on again", moho64ui_Looks().clearWater, true)
do
    local O, inAny = import('/lua/options/options.lua'), false
    for level = 0, 4 do inAny = inAny or O.RemasterPresetValues(level).remaster_clear_water ~= nil end
    check("Clear Water is in no preset", inAny, false)
end
-- Ship Motion, Clear Streams, Ship Waves (the renderer's request 98; Chris, 2026-12-16: on by default, each with a switch back)
for _, one in {{'remaster_ship_motion', 'shipMotion'}, {'remaster_clear_streams', 'clearStreams'}, {'remaster_ship_waves', 'shipWaves'}} do
    local key, look = one[1], one[2]
    check(key .. " on at the start", moho64ui_Looks()[look], true)
    video[key].set(key, 0, false)
    check(key .. " off reaches the program, the other water looks stay", tostring(moho64ui_Looks()[look]) .. " " .. tostring(moho64ui_Looks().clearWater), "false true")
    ConExecute(key .. " 1")
    check(key .. " 1 in the console turns it on again", moho64ui_Looks()[look], true)
    local inAny = false
    for level = 0, 4 do inAny = inAny or import('/lua/options/options.lua').RemasterPresetValues(level)[key] ~= nil end
    check(key .. " is in no preset", inAny, false)
end
-- The Season (render c267feb; Chris: seasons as a player's option): today's Summer unless chosen, in no preset level
check("the Season: Summer unless chosen, and its two choices", video.remaster_season and
    video.remaster_season.default .. " " .. table.getn(video.remaster_season.custom.states), "0 2")
check("the program starts in Summer", moho64ui_Looks().season, 0)
video.remaster_season.set('remaster_season', 1, false)
check("Autumn chosen in the menu reaches the program", moho64ui_Looks().season, 1)
video.remaster_season.set('remaster_season', 0, false)
check("and Summer again", moho64ui_Looks().season, 0)
ConExecute("remaster_season autumn")
check("the console's remaster_season takes the season's name", moho64ui_Looks().season, 1)
ConExecute("remaster_season summer")
do
    local O = import('/lua/options/options.lua')
    local inAny = false
    for level = 0, 4 do inAny = inAny or O.RemasterPresetValues(level).remaster_season ~= nil end
    check("the Season is in no preset level", inAny, false)
end
check("Ray Tracing on unless chosen, where the card can", video.remaster_ray_tracing.default, moho64ui_RayTracingSupported() == false and 0 or 1)
-- The Remastered Preset (Chris, 2026-10-17): the new looks set together; Custom (5) by default leaves them
check("the Remastered tab has the Remastered Preset, Ultra unless chosen", video.remaster_preset and video.remaster_preset.default, 4)
do
    local O = import('/lua/options/options.lua')
    local off, high, ultra = O.RemasterPresetValues(0), O.RemasterPresetValues(3), O.RemasterPresetValues(4)
    check("Off: the original look, the remastered effects off", off.remaster_look .. " " .. off.remaster_effects, "original 0")
    check("High: Atmosphere and Weather Effects on, Ray Tracing not yet", high.remaster_atmosphere .. " " .. high.remaster_weather_effects .. " " .. high.remaster_ray_tracing, "1 1 0")
    check("no preset names Unit Models or Map Edge", off.remaster_unit_models or off.remaster_map_edge or high.remaster_unit_models or high.remaster_map_edge or ultra.remaster_unit_models or ultra.remaster_map_edge, nil)
    check("Ultra: Ray Tracing where the card can", ultra.remaster_ray_tracing, moho64ui_RayTracingSupported() == false and 0 or 1)
    check("Water Ripples come on with Weather Effects: Medium off, High and Ultra on",
        O.RemasterPresetValues(2).remaster_water_ripples .. " " .. high.remaster_water_ripples .. " " .. ultra.remaster_water_ripples, "0 1 1")
    check("the Cinematic Lens Blur is in no level", off.remaster_lens == nil and high.remaster_lens == nil and ultra.remaster_lens == nil, true)
    check("Custom touches nothing", O.RemasterPresetValues(5), nil)
    local low, medium = O.RemasterPresetValues(1), O.RemasterPresetValues(2)
    check("Hidden Unit Outlines from Low, Battle Effects and Energy Shields from Medium, none at Off",
        off.remaster_hidden_outlines .. low.remaster_hidden_outlines .. low.remaster_battle_effects .. medium.remaster_battle_effects ..
        medium.remaster_energy_shields .. ultra.remaster_battle_effects, "010111")
end
check("on at first: the lighting, Water Ripples, the lens, Battle Effects, Energy Shields, Hidden Unit Outlines",
    tostring(moho64ui_Looks().softShadows and moho64ui_Looks().weatherEffects and moho64ui_Looks().atmosphere and
             moho64ui_Looks().waterRipples and moho64ui_Looks().lens and moho64ui_Looks().battleEffects and
             moho64ui_Looks().energyShields and moho64ui_Looks().hiddenOutlines), "true")
video.remaster_soft_shadows.set('remaster_soft_shadows', 0, false)
video.remaster_weather_effects.set('remaster_weather_effects', 0, false)
video.remaster_battle_effects.set('remaster_battle_effects', 0, false)
check("switched off in the menu: Soft Shadows, Weather Effects, Battle Effects, nothing else", tostring(moho64ui_Looks().softShadows) .. " " ..
    tostring(moho64ui_Looks().weatherEffects) .. " " .. tostring(moho64ui_Looks().battleEffects) .. " " .. tostring(moho64ui_Looks().atmosphere) ..
    " " .. tostring(moho64ui_Looks().energyShields), "false false false true true")
video.remaster_soft_shadows.set('remaster_soft_shadows', 1, false)
video.remaster_weather_effects.set('remaster_weather_effects', 1, false)
video.remaster_battle_effects.set('remaster_battle_effects', 1, false)
video.remaster_water_ripples.set('remaster_water_ripples', 0, false)
video.remaster_lens.set('remaster_lens', 0, false)
check("Water Ripples and the lens off in the menu", tostring(moho64ui_Looks().waterRipples) .. " " .. tostring(moho64ui_Looks().lens), "false false")
video.remaster_water_ripples.set('remaster_water_ripples', 1, false)
video.remaster_lens.set('remaster_lens', 1, false)
-- (no picture here says whether the card can ray trace: both states; where it cannot, one, greyed out)
check("Ray Tracing offers Off and On until the renderer says the card cannot",
    tostring(moho64ui_RayTracingSupported()) .. " " .. table.getn(video.remaster_ray_tracing.custom.states), "nil 2")
-- The game's own graphics settings drive the renderer and mean what they say; a player who has
-- never chosen starts at the full look.
check("Fidelity is High unless chosen", video.fidelity and video.fidelity.default, 2)
check("Shadow Fidelity is High unless chosen", video.shadow_quality and video.shadow_quality.default, 3)
check("Level Of Detail is High unless chosen", video.level_of_detail and video.level_of_detail.default, 2)
check("Anti-Aliasing is 4 unless chosen, of Off, 2 and 4", video.antialiasing and (video.antialiasing.default .. " " .. table.getn(video.antialiasing.custom.states)), "4 3")
local aa = GetAntiAliasingOptions()
check("the card's anti-aliasing choices", table.getn(aa) .. ": " .. tostring(aa[1]) .. " " .. tostring(aa[2]), "2: 2 4")
video.shadow_quality.set('shadow_quality', 0, false)
check("Shadow Fidelity Off turns the shadows off", moho64ui_Looks().shadows, 0)
video.level_of_detail.set('level_of_detail', 0, false)
check("Level Of Detail Low halves the model detail", moho64ui_Looks().meshDetail, 0.5)
video.fidelity.set('fidelity', 0, false)
check("Fidelity Low is noted", moho64ui_Looks().fidelity, 0)
check("Texture Detail is High unless chosen", video.texture_level and video.texture_level.default, 0)
video.texture_level.set('texture_level', 2, false)
check("Texture Detail Low leaves out the two largest sizes", moho64ui_Looks().textureDetail, 2)
video.texture_level.set('texture_level', 0, false)
ConExecute("SC_AntiAliasingSamples 2")
check("Anti-Aliasing 2 draws the scene with 2 samples", moho64ui_Looks().sceneSamples, 2)
ConExecute("SC_AntiAliasingSamples 16")
check("and more than 4 with 4", moho64ui_Looks().sceneSamples, 4)
video.shadow_quality.set('shadow_quality', 3, false)
video.level_of_detail.set('level_of_detail', 2, false)
video.fidelity.set('fidelity', 2, false)
-- The renderer's whole look: remastered unless chosen, the original's one click away
check("the Remastered tab has Look, Remastered unless chosen", video.remaster_look and video.remaster_look.default, 'remastered')
video.remaster_look.set('remaster_look', 'original', false)
check("Look Original gives the renderer's original look", moho64ui_Looks().originalLook, true)
video.remaster_look.set('remaster_look', 'remastered', false)
check("and back", moho64ui_Looks().originalLook, false)
-- Unit Models and Map Edge (2026-12-30): ours and the lobby's unless chosen, each with its console word, and no preset sets them
check("Unit Models: Remastered unless chosen, Map Edge: as the lobby has it", video.remaster_unit_models.default .. " " .. video.remaster_map_edge.default, "remastered lobby")
video.remaster_unit_models.set('remaster_unit_models', 'original', false)
check("Unit Models Original", tostring(moho64ui_Looks().originalUnits) .. " " .. tostring(moho64ui_Looks().originalLook), "true false")
video.remaster_unit_models.set('remaster_unit_models', 'remastered', false)
check("and back", moho64ui_Looks().originalUnits, false)
for _, state in video.remaster_map_edge.custom.states do
    video.remaster_map_edge.set('remaster_map_edge', state.key, false)
    check("Map Edge " .. state.text, moho64ui_Looks().mapEdge, state.key == 'lobby' and "" or state.key)
end
ConExecute("remaster_map_edge no_such_edge")
check("a word it does not know: the lobby's", moho64ui_Looks().mapEdge, "")
-- The graphics API: Direct3D 12 unless chosen (Chris's choice), or Vulkan; without Direct3D 12 (not Windows) always
-- Vulkan. (Which of the two this system must be: ui/tests/graphics_api.lua, told by its case.)
local d3d12 = moho64ui_HasDirect3D12()
check("the Remastered tab has Graphics API, Direct3D 12 unless chosen", video.remaster_graphics_api and video.remaster_graphics_api.default, d3d12 and 'd3d12' or 'vulkan')
check("the pictures are drawn with Direct3D 12 at the start", moho64ui_Looks().vulkan, not d3d12)
video.remaster_graphics_api.set('remaster_graphics_api', 'vulkan', false)
check("Vulkan chosen: the next picture is drawn with Vulkan", moho64ui_Looks().vulkan, true)
video.remaster_graphics_api.set('remaster_graphics_api', 'd3d12', false)
check("and back", moho64ui_Looks().vulkan, not d3d12)
-- The frame rate: vertical sync unless chosen (Chris's choice), uncapped, or a cap
check("the Remastered tab has Frame Rate, vertical sync unless chosen", video.remaster_frame_rate and video.remaster_frame_rate.default, 'vsync')
do  -- (as the profile has it: the suite's template may have chosen another)
    local chosen = (import('/lua/user/prefs.lua').GetFromCurrentProfile('options') or {}).remaster_frame_rate or 'vsync'
    check("the window keeps to the screen's rate at the start, unless the profile chose otherwise", moho64ui_Looks().verticalSync, chosen == 'vsync')
end
video.remaster_frame_rate.set('remaster_frame_rate', 60, false)
check("a cap of 60 makes frames of 1000/60 ms", math.abs(moho64ui_Looks().frameMs - 1000 / 60) < 0.01 and not moho64ui_Looks().verticalSync, true)
video.remaster_frame_rate.set('remaster_frame_rate', 'uncapped', false)
check("uncapped has no shortest frame", moho64ui_Looks().frameMs, 0)
video.remaster_frame_rate.set('remaster_frame_rate', 'vsync', false)
check("and back to vertical sync", moho64ui_Looks().verticalSync, true)
-- Low Latency (the renderer's latency limiter, render 0ed9975): on unless chosen, in no preset level
check("the Remastered tab has Low Latency, on unless chosen", video.remaster_low_latency and video.remaster_low_latency.default, 1)
check("the window's pictures are told so at the start", moho64ui_Looks().lowLatency, true)
video.remaster_low_latency.set('remaster_low_latency', 0, false)
check("Low Latency off in the menu reaches the program", moho64ui_Looks().lowLatency, false)
video.remaster_low_latency.set('remaster_low_latency', 1, false)
check("and on again", moho64ui_Looks().lowLatency, true)
do
    local O = import('/lua/options/options.lua')
    local inAny = false
    for level = 0, 4 do inAny = inAny or O.RemasterPresetValues(level).remaster_low_latency ~= nil end
    check("Low Latency is in no preset level", inAny, false)
end
-- Options the remastered picture does its own way are not in the menu; the glow is on unless chosen
for _, key in {'shadow_resolution', 'shadow_render_distance', 'render_skydome', 'vsync', 'frametime'} do
    check("the Video tab leaves out " .. key, video[key], nil)
end
check("Bloom Render is on unless chosen", video.bloom_render and video.bloom_render.default, 1)
video.bloom_render.set('bloom_render', 0, false)
check("Bloom Render Off takes the glow away", moho64ui_Looks().bloom, false)
video.bloom_render.set('bloom_render', 1, false)
check("and On gives it back", moho64ui_Looks().bloom, true)
video.bloom_intensity.set('bloom_intensity', 10, false)
check("Bloom Intensity 10 is a glow of 1.0", math.abs(moho64ui_Looks().bloomIntensity - 1.0) < 0.001, true)
video.bloom_intensity.set('bloom_intensity', 15, false)
check("the presets run without a missing option", pcall(video.fidelity_presets.update, nil, 3), true)

-- Front-end data: kept outside the Lua state (so the game's state can hand it to the front end's),
-- a copy of plain values
SetFrontEndData('moho64ui_test', {opID = 'X1CA_002', campaignID = 'uef', difficulty = 2, nested = {true}})
local fed = GetFrontEndData('moho64ui_test')
check("front-end data comes back as a copy", fed and (fed.opID .. " " .. fed.campaignID .. " " .. fed.difficulty .. " " .. tostring(fed.nested[1])), "X1CA_002 uef 2 true")
SetFrontEndData('moho64ui_test', nil)
check("and nil takes it away", GetFrontEndData('moho64ui_test'), nil)

-- The display mode: "Windowed" and each screen's own mode, the main screen's first, listed at the
-- start (no window here, so the command line has not chosen); the choice is a request the window's
-- loop takes (the screens themselves: ui/tests/screens.lua)
local adapter = video.primary_adapter and video.primary_adapter.custom and video.primary_adapter.custom.states or {}
check("the display modes are Windowed and one per screen", table.getn(adapter) == 1 + moho64ui_Looks().screens and adapter[1].key == 'windowed'
    and string.find(adapter[2].key or '', '^%d+,%d+,%d+$') ~= nil, true)
check("and a profile that never chose takes the main screen's own", video.primary_adapter.default, adapter[2] and adapter[2].key)
local second = video.secondary_adapter and video.secondary_adapter.custom and video.secondary_adapter.custom.states or {}
check("no second screen to choose (no window here: no renderer's second window to show it)", table.getn(second) == 1 and second[1].key == 'disabled', true)
ConExecute("SC_PrimaryAdapter windowed")
check("Windowed asks the window to leave a full screen", moho64ui_Looks().displayRequest, 1)
check("at the size it had as a window (1024x768 when none is kept)", moho64ui_Looks().windowedWidth .. "x" .. moho64ui_Looks().windowedHeight, "1024x768")
ConExecute("SC_PrimaryAdapter " .. (adapter[2] and adapter[2].key or "1,1,1"))
check("a mode asks for a full screen", moho64ui_Looks().displayRequest, 2)
ConExecute("SC_PrimaryAdapter overridden")
check("and Command Line Override asks nothing new", moho64ui_Looks().displayRequest, 2)

-- The window's place (ours, Chris 2026-11-13; the original's keys Windows.Main.*): read at the start for a live window
-- the command line left free (here by the test's call); its size from width / height, a corner only when both x and
-- y are there, "maximized" by itself (the original writes it without a corner)
moho64ui_WindowPlaceRead()
check("no place kept: no corner known, not maximized, the size as it was",
    moho64ui_Looks().placeKnown .. " " .. moho64ui_Looks().placeMaximized .. " " .. moho64ui_Looks().windowedWidth .. "x" .. moho64ui_Looks().windowedHeight, "0 0 1024x768")
SetPreference('Windows.Main.width', 1600)
SetPreference('Windows.Main.height', 900)
SetPreference('Windows.Main.maximized', true)
moho64ui_WindowPlaceRead()
check("a size and maximized kept: taken, still no corner",
    moho64ui_Looks().placeKnown .. " " .. moho64ui_Looks().placeMaximized .. " " .. moho64ui_Looks().windowedWidth .. "x" .. moho64ui_Looks().windowedHeight, "0 1 1600x900")
SetPreference('Windows.Main.x', -1200)
SetPreference('Windows.Main.y', 40)
SetPreference('Windows.Main.maximized', false)
moho64ui_WindowPlaceRead()
check("a corner kept (left of the main screen too): known",
    moho64ui_Looks().placeKnown .. " " .. moho64ui_Looks().placeX .. "," .. moho64ui_Looks().placeY .. " " .. moho64ui_Looks().placeMaximized, "1 -1200,40 0")
-- Alt+Enter (ours): the other mode, as if chosen as the Primary Adapter; the profile's option follows
local function primaryKept() return (import('/lua/user/prefs.lua').GetFromCurrentProfile('options') or {}).primary_adapter end
moho64ui_AltEnter(false)
check("Alt+Enter in a full screen asks for a window, and the option follows", moho64ui_Looks().displayRequest .. " " .. tostring(primaryKept()), "1 windowed")
moho64ui_AltEnter(true, 0)
check("Alt+Enter in a window asks for a full screen on its screen, and the option follows",
    moho64ui_Looks().displayRequest .. " " .. tostring(primaryKept()), "2 " .. tostring(adapter[2] and adapter[2].key))

-- The camera's options and the strategic icons (other tabs of the menu): each does what it says
local all = {}
for _, section in import('/lua/options/options.lua').options do
    for _, item in section.items or {} do
        all[item.key] = item
    end
end
local function option(key, value)
    all[key].set(key, value, false)
    return moho64ui_Looks()
end
check("Zoom Wheel Sensitivity 80 zooms 0.8 a notch", math.abs(option('wheel_sensitivity', 80).zoomAmount - 0.8) < 0.001, true)
check("Pan Speed 200", option('keyboard_pan_speed', 200).panSpeed, 200)
check("Accelerated Pan Speed Multiplier 6", option('keyboard_pan_accelerate_multiplier', 6).panFast, 6)
check("Keyboard Rotation Speed 25", option('keyboard_rotate_speed', 25).turnSpeed, 25)
check("Accelerated Keyboard Rotate Speed Multiplier 3", option('keyboard_rotate_accelerate_multiplier', 3).turnFast, 3)
check("Screen Edge Pans Main View Off", option('screen_edge_pans_main_view', 0).edgePans, false)
check("Arrow Keys Pan Main View Off", option('arrow_keys_pan_main_view', 0).arrowsPan, false)
check("Lock Fullscreen Cursor To Window On", option('lock_fullscreen_cursor_to_window', 1).lockCursor, true)
check("Scale strategic icons 200%", option('strat_icon_scale', 2.0).iconScale, 2)
check("Always Show Strategic Icons On", option('strat_icons_always_on', 1).iconsAlways, true)
option('wheel_sensitivity', 40)
option('keyboard_pan_speed', 90)
option('keyboard_pan_accelerate_multiplier', 4)
option('keyboard_rotate_speed', 10)
option('keyboard_rotate_accelerate_multiplier', 2)
option('screen_edge_pans_main_view', 1)
option('arrow_keys_pan_main_view', 1)
option('lock_fullscreen_cursor_to_window', 0)
option('strat_icon_scale', 1.0)
local back = option('strat_icons_always_on', 0)
check("and all back to the game's defaults", math.abs(back.zoomAmount - 0.4) < 0.001 and back.panSpeed == 90 and back.panFast == 4
    and back.turnSpeed == 10 and back.turnFast == 2 and back.edgePans and back.arrowsPan and not back.lockCursor and back.iconScale == 1
    and not back.iconsAlways, true)

LOG("TEST done: " .. failed .. " failed")
