-- FA Remastered: the program's own looks as options of each player, in the Remastered tab of the
-- game's Options menu, after Video (this file is a hook: the program reads it after the game's
-- /lua/options/options.lua, which stays as it is). Each sends a console command the program
-- takes (ui/user/keymap.cpp, LookSettings); the game's picture follows at once. They are only
-- seen: nothing in the simulation depends on them. Chris, 2026-10-15: "The new looks will go
-- into options menu for each player"; 2026-11-08, the menu grown big: their own tab, in sections
-- (docs/ui-options-layout.md; the tab buttons narrowed for five: ui/data/hook/lua/ui/dialogs/options.lua).

-- Whether this system has Direct3D 12 (Windows; asked while this file loads, so an older program without the function
-- keeps its whole menu, as it was)
local direct3d12 = not rawget(_G, 'moho64ui_HasDirect3D12') or moho64ui_HasDirect3D12()

local function Look(command)
    return function(key, value, startup)
        ConExecute(command .. " " .. tostring(value))
    end
end

-- A slider that shows its effect while it is dragged (Chris's pick of 2026-11-09: "the picture follows while you
-- drag; Cancel puts the old value back"): the game's dialog calls an option's `update` at every step of a drag and
-- when the value is set (/lua/ui/dialogs/options.lua, OnScrub and OnValueSet), before OK. The look's console
-- command goes out there, and the key is marked. When the dialog closes (our hook of it passes RemasterEndPreview
-- as its exit's first step) every marked slider is given the profile's kept value: after OK that is the new one,
-- after Cancel the one before. (The game's own `cancel` is called only for the tab shown, so it would miss a slider
-- dragged on a tab the player then left.) The sliders' values are in hundredths, as their `set` sends them.
RemasterPreviewed = {}
-- (a kept value that is no number, from a preferences file changed by hand, is the default: an error here would stop the
-- game's Apply at the start, and every option after this one)
local function Hundredths(command, default)
    return function(key, value, startup)
        if type(value) ~= 'number' then value = default end
        ConExecute(command .. " " .. tostring(value / 100))
    end
end
local function Preview(command, default)
    return function(control, value)
        if type(value) ~= 'number' then return end
        RemasterPreviewed[command] = default
        ConExecute(command .. " " .. tostring(value / 100))
    end
end
function RemasterEndPreview()
    local kept = import('/lua/user/prefs.lua').GetFromCurrentProfile('options') or {}
    for command, default in RemasterPreviewed do
        local value = kept[command]
        if type(value) ~= 'number' then value = default end
        ConExecute(command .. " " .. tostring(value / 100))
    end
    RemasterPreviewed = {}
end

-- The Remastered Preset (Chris, 2026-10-17: "yes that works for me so lets add it"): the new looks below set
-- together, as the game's own Fidelity Presets set its settings (optionslogic.SetValue while the dialog is
-- open; each can still be changed after; Custom leaves them as they are). Off is the original game's look
-- whole. What each level turns on is a first proposal, to be set by the renderer's measured costs (his request
-- for the tooltips). Frame Rate, Graphics API, the two upscalers and Frame Generation are choices of
-- smoothness and screen, not looks: no level touches them. Water Ripples come on with Weather Effects (the
-- renderer's advice, 2026-10-18); the Cinematic Lens Blur is a replay camera's, in no level.
-- Hidden Unit Outlines from Low on (readability), Battle Effects and Energy Shields from Medium on (each well under
-- half a millisecond, the renderer's measure). Chris, 2026-10-18: a player starts with every look on at its
-- highest, Ultra ("if they can't handle it they lower it"). The ten looks of Chris's big test (Ocean Glitter on
-- down; each about a millisecond or less at 4K, the renderer's measure of 2026-11-04, Sharpen ~0.9 and Unit Glow
-- ~1.0 the most): High and Ultra as their defaults; Medium without Sharpen; Low without Shore Soak too (~0.6);
-- Unit Glow 75 on every level (below 100 it adds hullEvenColours + hullShare, ~1 ms but within the noise: kept for
-- the look, the renderer's advice); the ones that help the player read the battle (Ghost Look, Guide over Grass,
-- Cloak Look, Stealth Veil, costing only when on screen: Cloak ~0.4 ms, Veil ~0.2 at most, the other two nothing
-- measurable, his remeasure of the same evening) from Low on, as Hidden Unit Outlines; Off has each as the
-- original game shows it, or our earlier look where the original has none.
local remasterPresets = {
    [0] = { remaster_look = 'original', remaster_effects = 0, remaster_effects_quality = 1, remaster_tracers = 0,
            remaster_rich_ground = 0, remaster_snow_tracks = 0, remaster_soft_shadows = 0,
            remaster_ground_detail = 0, remaster_atmosphere = 0, remaster_weather_effects = 0, remaster_real_ocean = 0,
            remaster_water_ripples = 0, remaster_ray_tracing = 0, remaster_hidden_outlines = 0,
            remaster_battle_effects = 0, remaster_energy_shields = 0,
            remaster_ocean_glitter = 0, remaster_sea_sparkle = 0, remaster_unit_detail = 0, remaster_fine_metal = 0, remaster_deep_clouds = 0, remaster_effects_light = 0, remaster_shallow_light = 0, remaster_open_sea = 0, remaster_cloud_layout = 0, remaster_storm_clouds = 0, remaster_night_sky = 0, remaster_water_mirror = 0, remaster_shore_soak = 0, remaster_shield_bend = 2, remaster_unit_glow = 100,
            remaster_sharpen = 0, remaster_gateway = 0, remaster_warpin_colours = 0, remaster_ghost_look = 1, remaster_guide = 0,
            remaster_cloak_look = 1, remaster_stealth_veil = 0 },
    [1] = { remaster_look = 'remastered', remaster_effects = 1, remaster_effects_quality = 0.5,
            remaster_tracers = 1, remaster_rich_ground = 1, remaster_snow_tracks = 1, remaster_soft_shadows = 0,
            remaster_ground_detail = 0, remaster_atmosphere = 0, remaster_weather_effects = 0, remaster_real_ocean = 0,
            remaster_water_ripples = 0, remaster_ray_tracing = 0, remaster_hidden_outlines = 1,
            remaster_battle_effects = 0, remaster_energy_shields = 0,
            remaster_ocean_glitter = 1, remaster_sea_sparkle = 0, remaster_unit_detail = 1, remaster_fine_metal = 1, remaster_deep_clouds = 1, remaster_effects_light = 0, remaster_shallow_light = 1, remaster_open_sea = 1, remaster_cloud_layout = 1, remaster_storm_clouds = 1, remaster_night_sky = 1, remaster_water_mirror = 0, remaster_shore_soak = 0, remaster_shield_bend = 1, remaster_unit_glow = 75,
            remaster_sharpen = 0, remaster_gateway = 1, remaster_warpin_colours = 1, remaster_ghost_look = 1, remaster_guide = 1,
            remaster_cloak_look = 1, remaster_stealth_veil = 1 },
    [2] = { remaster_look = 'remastered', remaster_effects = 1, remaster_effects_quality = 0.75,
            remaster_tracers = 1, remaster_rich_ground = 1, remaster_snow_tracks = 1, remaster_soft_shadows = 1,
            remaster_ground_detail = 1, remaster_atmosphere = 0, remaster_weather_effects = 0, remaster_real_ocean = 0,
            remaster_water_ripples = 0, remaster_ray_tracing = 0, remaster_hidden_outlines = 1,
            remaster_battle_effects = 1, remaster_energy_shields = 1,
            remaster_ocean_glitter = 1, remaster_sea_sparkle = 0, remaster_unit_detail = 1, remaster_fine_metal = 1, remaster_deep_clouds = 1, remaster_effects_light = 1, remaster_shallow_light = 1, remaster_open_sea = 1, remaster_cloud_layout = 1, remaster_storm_clouds = 1, remaster_night_sky = 1, remaster_water_mirror = 1, remaster_shore_soak = 1, remaster_shield_bend = 1, remaster_unit_glow = 75,
            remaster_sharpen = 0, remaster_gateway = 1, remaster_warpin_colours = 1, remaster_ghost_look = 1, remaster_guide = 1,
            remaster_cloak_look = 1, remaster_stealth_veil = 1 },
    [3] = { remaster_look = 'remastered', remaster_effects = 1, remaster_effects_quality = 1,
            remaster_tracers = 1, remaster_rich_ground = 1, remaster_snow_tracks = 1, remaster_soft_shadows = 1,
            remaster_ground_detail = 1, remaster_atmosphere = 1, remaster_weather_effects = 1, remaster_real_ocean = 1,
            remaster_water_ripples = 1, remaster_ray_tracing = 0, remaster_hidden_outlines = 1,
            remaster_battle_effects = 1, remaster_energy_shields = 1,
            remaster_ocean_glitter = 1, remaster_sea_sparkle = 0, remaster_unit_detail = 1, remaster_fine_metal = 1, remaster_deep_clouds = 2, remaster_effects_light = 1, remaster_shallow_light = 1, remaster_open_sea = 1, remaster_cloud_layout = 1, remaster_storm_clouds = 1, remaster_night_sky = 1, remaster_water_mirror = 1, remaster_shore_soak = 1, remaster_shield_bend = 1, remaster_unit_glow = 75,
            remaster_sharpen = 50, remaster_gateway = 1, remaster_warpin_colours = 1, remaster_ghost_look = 1, remaster_guide = 1,
            remaster_cloak_look = 1, remaster_stealth_veil = 1 },
    [4] = { remaster_look = 'remastered', remaster_effects = 1, remaster_effects_quality = 1,
            remaster_tracers = 1, remaster_rich_ground = 1, remaster_snow_tracks = 1, remaster_soft_shadows = 1,
            remaster_ground_detail = 1, remaster_atmosphere = 1, remaster_weather_effects = 1, remaster_real_ocean = 1,
            remaster_water_ripples = 1, remaster_ray_tracing = 1, remaster_hidden_outlines = 1,
            remaster_battle_effects = 1, remaster_energy_shields = 1,
            remaster_ocean_glitter = 1, remaster_sea_sparkle = 0, remaster_unit_detail = 1, remaster_fine_metal = 1, remaster_deep_clouds = 2, remaster_effects_light = 1, remaster_shallow_light = 1, remaster_open_sea = 1, remaster_cloud_layout = 1, remaster_storm_clouds = 1, remaster_night_sky = 1, remaster_water_mirror = 1, remaster_shore_soak = 1, remaster_shield_bend = 1, remaster_unit_glow = 75,
            remaster_sharpen = 50, remaster_gateway = 1, remaster_warpin_colours = 1, remaster_ghost_look = 1, remaster_guide = 1,
            remaster_cloak_look = 1, remaster_stealth_veil = 1 },
}
function RemasterPresetValues(level)  -- (also for the tests)
    local values = remasterPresets[level]
    if not values then return nil end
    local out = {}
    for key, value in values do out[key] = value end
    -- (ray tracing only where the card can: elsewhere its one state is Off)
    if moho64ui_RayTracingSupported() == false then out.remaster_ray_tracing = 0 end
    return out
end
local presetSetting = false  -- (the preset is setting its looks: their own updates leave it as it is)
local function SetRemasterPreset(control, level)
    local values = RemasterPresetValues(level)
    if not values then return end  -- (Custom)
    local logic = import("/lua/options/optionslogic.lua")
    presetSetting = true
    for key, value in values do
        local item = logic.FindOptionItem(key)
        if item and item.type == 'slider' then
            -- (a slider's SetValue with skipUpdate does nothing, and without it only moves the thumb: FAF's slider
            -- change and maui/slider.lua SetValue; the dialog's working set takes a slider's value in its
            -- OnValueSet, as when the mouse lets go of it. Before 2026-11-08 the levels never reached Sharpen
            -- and Unit Glow at Night.)
            if item.control and not IsDestroyed(item.control) then
                item.control:SetValue(value)
                item.control:OnValueSet(item.control:GetValue())
            end
        else
            logic.SetValue(key, value, true)
        end
    end
    presetSetting = false
end

-- The first-start graphics check's next step down (ui/data/hook/lua/ui/game/gamemain.lua; Chris, 2026-10-18: "turn
-- ray tracing off first, then step the preset down"): given the options as they stand, the changes that lower the
-- remastered looks by one step and, for a step of the preset, the level it went to; nil when nothing is left to lower.
-- Ray Tracing goes first (where the card can ray trace: elsewhere it does nothing, and is left as it is); then the
-- Remastered Preset one level down, Ultra, High, Medium, Low, never to Off (the original's look), a level that would
-- change nothing being passed over (High after Ray Tracing went: it is Ultra without it). A level only ever lowers:
-- what the player has set lower than the level has stays as he set it (each value the lesser of his and the level's;
-- his Original Look stays), so from Custom the levels are tried from Ultra down. The Remastered Preset then names the
-- level the looks match, or Custom (as the Remastered tab would show them).
function RemasterLowerStep(current)
    local rayTracing = moho64ui_RayTracingSupported() ~= false
    local function Counts(key) return rayTracing or key ~= 'remaster_ray_tracing' end
    local changes, level = nil, nil
    if rayTracing and current.remaster_ray_tracing == 1 then
        changes = { remaster_ray_tracing = 0 }
    else
        local from = current.remaster_preset
        if type(from) ~= 'number' or from > 4 then from = 5 end  -- (Custom)
        for l = from - 1, 1, -1 do
            local step, any = {}, false
            for key, value in RemasterPresetValues(l) do
                local now, want = current[key], value
                if key == 'remaster_look' then
                    if now == 'original' then want = now end
                elseif type(now) == 'number' and type(value) == 'number' then
                    want = math.min(now, value)
                end
                if want ~= now and Counts(key) then
                    step[key] = want
                    any = true
                end
            end
            if any then
                changes, level = step, l
                break
            end
        end
    end
    if not changes then return nil end
    local after = {}
    for key, value in current do after[key] = value end
    for key, value in changes do after[key] = value end
    local named = 5
    for l = 4, 0, -1 do
        local same = true
        for key, value in RemasterPresetValues(l) do
            if after[key] ~= value and Counts(key) then
                same = false
                break
            end
        end
        if same then
            named = l
            break
        end
    end
    if named ~= current.remaster_preset then changes.remaster_preset = named end
    return changes, level
end

-- The choices of Temporal Upscaling (FSR 3) and Frame Generation (`row` 'upscale' or 'frames'), worked out when the
-- dialog reads them (it does as it opens). In a game the picture's anti-aliasing (its samples a pixel) is set when its
-- map opens, and the two are drawn only at one sample: a switch that needs the other samples takes effect from the
-- next game (the host's moho64ui_TemporalWaits says which), and that choice says so in its own text. Chris's test of
-- 2026-12-03: FSR switched off in a game "does nothing"; the tip's "stays on until the next map" read as broken.
-- Outside a game, or where a switch shows at once, the plain Off and On.
function RemasterTemporalStates(row)
    return setmetatable({}, {
        __index = function(t, k)
            if k ~= 'states' then return nil end
            local waits = nil
            if rawget(_G, 'SessionIsActive') and SessionIsActive() and rawget(_G, 'moho64ui_TemporalWaits') then
                waits = moho64ui_TemporalWaits(row)
            end
            return {
                { text = waits == 'off' and LOC("Off from the next game") or "<LOC _Off>", key = 0 },
                { text = waits == 'on' and LOC("On from the next game") or "<LOC _On>", key = 1 },
            }
        end,
    })
end

RemasterCardRow = false  -- (whether that row is there: set below, where the tab is put together)

-- The choices of Graphics Card, worked out when they are read (the program lists the cards on a thread; the main menu begins
-- it): Automatic, every card that can be used, and a kept one that is not in this PC any more, which
-- stays the player's choice until he makes another.
function RemasterCardStates()
    return setmetatable({}, {
        __index = function(t, k)
            if k ~= 'states' then return nil end
            local cards = rawget(_G, 'moho64ui_GraphicsCards') and moho64ui_GraphicsCards(true) or {}
            local out, seen, names = { { text = "Automatic", key = 'auto' } }, {}, {}
            for _, card in cards do
                if card.usable and card.kind ~= 3 and not seen[card.key] then
                    seen[card.key] = true
                    names[card.name] = (names[card.name] or 0) + 1
                    table.insert(out, { text = names[card.name] > 1 and card.name .. " (" .. names[card.name] .. ")" or card.name, key = card.key })
                end
            end
            local kept = (import('/lua/user/prefs.lua').GetFromCurrentProfile('options') or {}).remaster_graphics_card
            if type(kept) == 'string' and kept ~= 'auto' and not seen[kept] then
                -- the renderer goes by the numbers before the name alone, first with "#2" and so on, then without (CardFit): the
                -- same card under another driver's or the other Graphics API's name is that card, and its entry takes the kept key
                local function numbers(key, short)
                    local _, _, n = string.find(key, short and "^([^%s#]*)" or "^(%S*)")
                    return n
                end
                for _, short in {false, true} do
                    for i, one in out do
                        if i > 1 and numbers(one.key, short) ~= "" and numbers(one.key, short) == numbers(kept, short) then
                            one.key = kept
                            return out
                        end
                    end
                end
                local _, _, name = string.find(kept, "^%S+%s+(.+)$")
                table.insert(out, { text = string.format(LOC("Not found: %s"), name or kept), key = kept })
            end
            return out
        end,
    })
end

local looks = {
    {
        title = "Frame Rate",
        key = 'remaster_frame_rate',
        tip = "How often a new picture is drawn. Vertical Sync: in step with the screen's refresh, no tearing (a 60 Hz screen shows 60 frames a second at most). Uncapped: as fast as the PC can. A number: at most that many frames a second.",
        type = 'toggle',
        default = 'vsync',
        set = Look("remaster_frame_rate"),
        custom = {
            states = {
                { text = "Vertical Sync", key = 'vsync' },
                { text = "Uncapped", key = 'uncapped' },
                -- (2026-11-11, the review's 4.2 item 11: 90 for a quiet PC, 165 and 240 for the screens above 144 Hz)
                { text = "60", key = 60 },
                { text = "90", key = 90 },
                { text = "120", key = 120 },
                { text = "144", key = 144 },
                { text = "165", key = 165 },
                { text = "240", key = 240 },
            },
        },
    },
    {
        -- the renderer's latency limiter (look 7 of Chris's list of 2026-10-17, render 0ed9975): one frame waiting to
        -- be shown, each begun just in time for its refresh. On by default (the renderer's ask), in no preset
        title = "Low Latency",
        key = 'remaster_low_latency',
        tip = "Fewer frames wait to be shown, so the picture answers the mouse and the keys sooner; on a busy PC a frame may now and then come a refresh late.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_low_latency"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        title = "Remastered Preset",
        key = 'remaster_preset',
        tip = "Sets the remastered looks below together, from Off (the original game's look) to Ultra. Each can still be changed after; Custom leaves them as they are. Season is not one of them: it stays as you chose it at every level, Off too.",
        type = 'toggle',
        default = 4,
        update = SetRemasterPreset,
        set = function(key, value, startup) end,
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _Low>", key = 1 },
                { text = "<LOC _Medium>", key = 2 },
                { text = "<LOC _High>", key = 3 },
                { text = "<LOC _Ultra>", key = 4 },
                { text = "<LOC _Custom>", key = 5 },
            },
        },
    },
    {
        -- (Chris's rule: every new look is a player's option, the original's way included. The
        -- renderer's whole look at once: lighting, sky, water, ground shading, unit shaders, glow,
        -- the build look; effects, tracers, the day, weather, map edge and rich ground stay apart.)
        title = "Look",
        key = 'remaster_look',
        tip = "The remastered picture as a whole (lighting, sky, water, ground shading, the units' shading and glow, the build look), or the original game's. Effects, tracers, the day, the weather and rich ground keep their own options.",
        type = 'toggle',
        default = 'remastered',
        set = Look("remaster_look"),
        custom = {
            states = {
                { text = "Remastered", key = 'remastered' },
                { text = "Original", key = 'original' },
            },
        },
    },
    {
        -- (Chris, 2026-12-30: our unit designs or the original's, switched during a match as Look is; no preset sets it)
        title = "Unit Models",
        key = 'remaster_unit_models',
        tip = "The units and buildings as remastered, or as in the original game. During a match the change shows after a moment, on all of them at once. Shot trails, hits, explosions, shields and build effects follow Remastered Effects instead.",
        type = 'toggle',
        default = 'remastered',
        set = Look("remaster_unit_models"),
        custom = {
            states = {
                { text = "Remastered", key = 'remastered' },
                { text = "Original", key = 'original' },
            },
        },
    },
    {
        -- (Chris, 2026-12-30: "the ability to turn on the old mechanical stuff on and off in game"; the lobby's option
        -- RemasterMapEdge and its words, which stands until the player chooses here; no preset sets it)
        title = "Map Edge",
        key = 'remaster_map_edge',
        tip = "What lies round the map, where no unit can go. As in the Lobby keeps what the match was set up with. You can change it during a match too, and in missions and replays. Only the picture changes. If the graphics card is short of memory, No Machinery shows the mirrored map.",
        type = 'toggle',
        default = 'lobby',
        set = Look("remaster_map_edge"),
        custom = {
            states = {
                { text = "As in the Lobby", key = 'lobby' },
                { text = "No Machinery", key = 'beyond' },
                { text = "Mirrored Map", key = 'mirror' },
                { text = "Machinery", key = 'frame' },
            },
        },
    },
    {
        -- (Chris, 2026-10-15: a choice, Direct3D 12 by default; from the next map loaded. Direct3D 12 is Windows'
        -- alone: elsewhere Vulkan is the one state, greyed by the dialog, and the default; a profile's kept d3d12
        -- counts as Vulkan there, keymap.cpp)
        title = "Graphics API",
        key = 'remaster_graphics_api',
        tip = direct3d12 and LOC("Draws with Direct3D 12 or Vulkan. Applies from the next map loaded.")
            or LOC("Draws with Vulkan."),
        type = 'toggle',
        default = direct3d12 and 'd3d12' or 'vulkan',
        set = function(key, value, startup)
            Look("remaster_graphics_api")(key, value, startup)
            -- (that one's list of cards begun now, so that the next look at Graphics Card finds it ready)
            if not startup and rawget(_G, 'moho64ui_GraphicsCards') then moho64ui_GraphicsCards() end
        end,
        custom = {
            states = direct3d12 and {
                { text = "Direct3D 12", key = 'd3d12' },
                { text = "Vulkan", key = 'vulkan' },
            } or {
                { text = "Vulkan", key = 'vulkan' },
            },
        },
    },
    {
        title = "Graphics Card",
        key = 'remaster_graphics_card',
        tip = "The graphics card that draws the game, for a PC with more than one. Automatic takes the fastest, also when the chosen card is not found. Applies from the next start of FA Remastered.",
        type = 'toggle',
        default = 'auto',
        set = Look("remaster_graphics_card"),
        custom = RemasterCardStates(),
    },
    {
        title = "Render Scale",
        key = 'remaster_upscale',
        tip = "How large the world is drawn before it is scaled up to the screen: smaller is a higher frame rate for a softer picture. Scaled up by AMD FSR 1, or by FSR 3 when Temporal Upscaling (FSR 3) is on. Off: drawn at the screen's own size. On a 4K screen the game starts with Balanced: almost the same picture at a much higher frame rate.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_upscale"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 1 },
                { text = "Ultra Quality", key = 0.77 },
                { text = "Quality", key = 0.67 },
                { text = "Balanced", key = 0.59 },
                { text = "Performance", key = 0.5 },
            },
        },
    },
    {
        -- (the renderer's request 30, 2026-10-16: AMD's FSR 3 in place of FSR 1, at Upscaling's share; at
        -- Upscaling "Off" it smooths the edges at the screen's own size. It takes Anti-Aliasing's place, from
        -- the next map loaded as that setting.)
        title = "Temporal Upscaling (FSR 3)",
        key = 'remaster_temporal_upscale',
        tip = "Draws the world smaller and sharpens it up to the screen with AMD FSR 3, in place of anti-aliasing. On a 4K screen the game starts with it on: almost the same picture at a much higher frame rate. Raises the frame rate only where the graphics card is what holds it back; in a big late game the processor usually is. In a game, a switch that needs the picture's anti-aliasing changed takes effect from the next game (it is set when a map opens), and the choice says so: \"Off from the next game\" or \"On from the next game\".",
        type = 'toggle',
        default = 0,
        set = Look("remaster_temporal_upscale"),
        custom = RemasterTemporalStates('upscale'),
    },
    -- The lighting upgrade (the renderer's request 31; Chris, 2026-10-17: all of it in, bundled to keep the
    -- menu short), each off unless chosen. Costs at 1440p in docs/render-lighting.md, "The options".
    {
        -- light in the air (sun shafts, lamp beams, glowing mist), volumetric clouds, the sky from the
        -- atmosphere's tables; with the lobby's Time of Day
        title = "Atmosphere",
        key = 'remaster_atmosphere',
        tip = "Light in the air (sunlight shafts through the trees and under breaks in the cloud, lamp beams, glowing mist), volumetric clouds with their shadows drifting over the land, the sky, zooming out through the cloud layer to the whole map, and land and mountains past the map's edge. Needs a Time of Day chosen in the lobby.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_atmosphere"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's WorldPicture::NewLook::kDeepClouds (its request 104; Chris, 2026-12-22: "100% we using all of that"). The numbers here rise
        -- with what is drawn, as RemasterLowerStep needs them (the renderer's own are 0, 2 and 1: game_session.cpp, NewLooks)
        title = "Deeper Clouds",
        key = 'remaster_deep_clouds',
        tip = "Clouds with real shape, bright edges and depth. Light: the same clouds drawn more coarsely, for modest graphics cards. Off: the clouds as before. Only with Atmosphere on.",
        type = 'toggle',
        default = 2,
        set = Look("remaster_deep_clouds"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "Light", key = 1 },
                { text = "Full", key = 2 },
            },
        },
    },
    {
        -- the renderer's World::clouds.mix (render b6e66de, its request 56; Chris 2026-11-06, new looks are options)
        title = "Cloud Layout",
        key = 'remaster_cloud_layout',
        tip = "How the 3D clouds lie in the sky. Mixed: at random places and of mixed sizes, as real weather. Varied: clouds of more sizes in a fairer sky, wide masses and few small ones with clear sky between. Even: in even rows of one size, as before. Only with Atmosphere on.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_cloud_layout"),
        custom = {
            states = {
                { text = "Even", key = 0 },
                { text = "Mixed", key = 1 },
                -- (the renderer's request 75, Chris 2026-11-11: a third choice, Mixed untouched and still the default)
                { text = "Varied", key = 2 },
            },
        },
    },
    {
        -- the renderer's render::SetLightPrototype and WorldPicture::SetLightPrototype (its request 96, render c775dc65
        -- [lightproto]; Chris 2026-12-16: "add these as astras as a new cinematic prototype so when I do the big test I
        -- get another look"). Taken when the window's picture is made: from the next map. Off unless chosen; in no preset.
        title = "Lighting Prototype (Astra)",
        key = 'remaster_light_prototype',
        tip = "Astra's lighting, a prototype to compare with ours. Cinematic: her lighting on every map. Cinematic + Seton's Light: Cinematic, and on Seton's Clutch her own light: sun, sky fill, haze and sun shafts. Off: as before. Applies from the next map.",
        type = 'toggle',
        default = 0,
        set = Look("remaster_light_prototype"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "Cinematic", key = 1 },
                { text = "Cinematic + Seton's Light", key = 2 },
            },
        },
    },
    {
        -- the renderer's World::stormCells (render 309e718, its request 57; Chris 2026-11-06: "Yes, keep it")
        title = "Storm Clouds",
        key = 'remaster_storm_clouds',
        tip = "How a storm's clouds look. Cells: towering storm cells with darker bases and breaks of sun between them. Plain: the storm's clouds as before. Only with Atmosphere on.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_storm_clouds"),
        custom = {
            states = {
                { text = "Plain", key = 0 },
                { text = "Cells", key = 1 },
            },
        },
    },
    {
        -- the renderer's World::starryNight (render acf9384, its request 58; Chris 2026-11-07: a beautiful starry night)
        title = "Night Sky",
        key = 'remaster_night_sky',
        tip = "The sky at night. Starry: deep and dark, full of stars, the band of the galaxy and a halo round the moon. Plain: the night sky as before.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_night_sky"),
        custom = {
            states = {
                { text = "Plain", key = 0 },
                { text = "Starry", key = 1 },
            },
        },
    },
    {
        -- the sun's shadows sharp at the foot and soft farther off; small contact shadows at units' feet
        title = "Soft Shadows",
        key = 'remaster_soft_shadows',
        tip = "The sun's shadows sharp where they start and soft farther off, and small contact shadows at units' feet.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_soft_shadows"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's World::surroundTreeShadows (render ffc7877c [surshadow], 2026-11-21): the trees on the land
        -- outside the map cast real shadows; off = no shadows there, the picture as before. In no preset (Chris's
        -- rule: a new look keeps the earlier way as a choice). It shows only with shadows on and the modern look.
        title = "Shadows of Trees Outside the Map",
        key = 'remaster_outside_shadows',
        tip = "On: the trees that stand on the land outside the map cast shadows, as the ones on the map do. Off: no shadows out there, as before. Needs shadows on and the Remastered look.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_outside_shadows"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- bounce light and reflections (the reflections from the next map loaded). Only where the graphics
        -- card can ray trace: elsewhere one state, greyed out (the dialog reads the states when it opens; the
        -- renderer says after its first picture whether the card can)
        title = "Ray Tracing",
        key = 'remaster_ray_tracing',
        tip = "Bounce light and reflections, on graphics cards that can ray trace. Reflections apply from the next map loaded.",
        type = 'toggle',
        default = 0,
        set = Look("remaster_ray_tracing"),
        custom = setmetatable({}, {
            __index = function(t, k)
                if k ~= 'states' then return nil end
                if moho64ui_RayTracingSupported() == false then
                    return { { text = "Not on this graphics card", key = 0 } }
                end
                return { { text = "<LOC _Off>", key = 0 }, { text = "<LOC _On>", key = 1 } }
            end,
        }),
    },
    {
        -- rain and snow lit where they fall (they sparkle round lamps), rain's splashes, wet shorelines and the
        -- shallows' caustics
        title = "Weather Effects",
        key = 'remaster_weather_effects',
        tip = "Rain and snow lit by lamps, rain's splashes, wet shorelines and caustics in shallow water, units wet in rain and muddy from soft ground, snow lying on the units themselves, and weather on the horizon beyond the map's edge: fog banks, distant showers, ice floes while snow lies.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_weather_effects"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's WorldPicture::SetRealOcean (request 104): it hung on Weather Effects, whose tip did not name it, and
        -- who lowered those lost the ocean and could not find out why. A profile without a value: as its Weather Effects are
        title = "Real Ocean",
        key = 'remaster_real_ocean',
        tip = "A sea of real waves: they rise and roll with the wind, break into white crests and foam, and lift what floats on them. Off: a flat sea.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_real_ocean"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's water ripples (World::waterRipples; Chris's next looks of 2026-10-17): the modern look's
        -- water, on a map with water
        title = "Water Ripples",
        key = 'remaster_water_ripples',
        tip = "Shells landing in water, ships, hovering units and units wading leave rings and wakes that spread, cross and fade.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_water_ripples"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's request 33: grass near the camera, pressed flat round units and buildings; since render
        -- 23e9550 also the battle's scorches and craters kept on the ground, weathering (up to 2000)
        title = "Ground Detail",
        key = 'remaster_ground_detail',
        tip = "Grass and small plants near the camera, sunlight through leaves and grass, and the scorches and craters of battle kept on the ground.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_ground_detail"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's request 34 (Chris's list of 2026-10-17, item 7): AMD's FSR 3 frame generation; like
        -- Temporal Upscaling it needs one sample a pixel, so on it turns the Anti-Aliasing off (render request 52:
        -- before, with the Anti-Aliasing on it silently did nothing)
        title = "Frame Generation",
        key = 'remaster_frame_generation',
        tip = "Shows a frame made between each two drawn ones: twice the frames shown, but it ADDS INPUT DELAY (about 12 ms more) and costs time on every real frame (about 3 ms). The upscaler (FSR) is the smoother choice. Off unless chosen; no preset turns it on. Turns anti-aliasing off while on. In a game, a switch that needs the picture's anti-aliasing changed takes effect from the next game, and the choice says so: \"Off from the next game\" or \"On from the next game\".",
        type = 'toggle',
        default = 0,
        set = Look("remaster_frame_generation"),
        custom = RemasterTemporalStates('frames'),
    },
    {
        -- the renderer's [texstream] / [streamon] (WorldPicture::SetTextureStreaming, side 512; Chris, 2026-12-18: "Yes,
        -- on by default"): taken by the next map opened, as the Texture Detail
        title = "Texture Streaming",
        key = 'remaster_texture_streaming',
        tip = "Large unit textures load at a smaller size first and reach full size once a unit is seen up close: less graphics card memory, the same picture up close. On a smaller card late in a big game, some unit textures may stay smaller to keep within its memory. Off: every texture at full size from the start. Applies from the next map.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_texture_streaming"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the cinematic camera's lens (World::lens, render/cinecam.h; the renderer's answer of 2026-10-18): depth of
        -- field only while the replay's cinematic camera shows (the key "Cinematic camera in replays")
        title = "Cinematic Lens Blur",
        key = 'remaster_lens',
        tip = "A camera lens's depth of field: what the camera follows sharp, the near and far blurred. Only in the cinematic camera of a replay.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_lens"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        title = "Remastered Effects",
        key = 'remaster_effects',
        tip = "The remastered effects (explosions, smoke, fire, build effects), or the original game's.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_effects"),
        custom = {
            states = {
                { text = "<LOC _On>", key = 1 },
                { text = "Original", key = 0 },
            },
        },
    },
    {
        title = "Effects Quality",
        key = 'remaster_effects_quality',
        tip = "How many particles the effects throw out: all of them, three quarters or half. Less is faster in big battles.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_effects_quality"),
        custom = {
            states = {
                { text = "Full", key = 1 },
                { text = "Three Quarters", key = 0.75 },
                { text = "Half", key = 0.5 },
            },
        },
    },
    {
        title = "Shell Tracers",
        key = 'remaster_tracers',
        tip = "Tank shells drawn as hot tracers, or as the original game's plain line.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_tracers"),
        custom = {
            states = {
                { text = "<LOC _On>", key = 1 },
                { text = "Original", key = 0 },
            },
        },
    },
    {
        -- the renderer's World::ribbons.contrailVapour (render 74a8c0c7; Chris, 2026-11-20: "Yes add the option for
        -- contrails"): on = the look since that render; off = the bright trail the remaster drew before; in no preset
        title = "Vapour Contrails",
        key = 'remaster_contrail_vapour',
        tip = "On: an aircraft's contrail is pale vapour, lit by the sun or the moon like a thin cloud. Off: the earlier bright trail, as bright at night as by day.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_contrail_vapour"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        title = "Rich Ground on Remastered Maps",
        key = 'remaster_rich_ground',
        tip = "The richer ground of FA Remastered's own remastered maps. Off: their ground as plain as the original's.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_rich_ground"),
        custom = {
            states = {
                { text = "<LOC _On>", key = 1 },
                { text = "<LOC _Off>", key = 0 },
            },
        },
    },
    {
        title = "Tracks in Snow",
        key = 'remaster_snow_tracks',
        tip = "Units leave tracks in the snow and, with Ground Detail on, in other soft ground too.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_snow_tracks"),
        custom = {
            states = {
                { text = "<LOC _On>", key = 1 },
                { text = "<LOC _Off>", key = 0 },
            },
        },
    },
    {
        -- ours as an option (2026-12-18): the renderer's WorldPicture::SetSnowBake (its request 99, render 365afe3b; Chris:
        -- "Make sure for the list when I play there is something mentioning turning on and off snow bake"); on by
        -- default, set by no preset level (the same picture either way: a speed switch)
        title = "Snow Bake",
        key = 'remaster_snow_bake',
        tip = "On: the shading of hollows in lying snow is worked out once for the whole map and kept on the graphics card (8 MB on a map like Seton's Clutch, at most 128 MB): the ground draws a little faster on snow maps. Off: worked out again every frame. The picture is the same. Maps without snow are not touched.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_snow_bake"),
        custom = {
            states = {
                { text = "<LOC _On>", key = 1 },
                { text = "<LOC _Off>", key = 0 },
            },
        },
    },
    {
        -- the renderer's photographic finish (World::photoLook, render ef7e1bb; Chris, 2026-10-18: "it should just be an
        -- option in game as in you can choose which one you want"): a style pick, Off unless chosen, in no preset
        title = "Photographic Look",
        key = 'remaster_photo_look',
        tip = "A photographic finish: the exposure adapts to the scene like an eye, a film-like colour grade, and a light vignette and grain. Natural keeps today's colours; Film, Warm and Cold War grade them. Remastered look only.",
        type = 'toggle',
        default = 0,
        set = Look("remaster_photo_look"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "Natural", key = 1 },
                { text = "Film", key = 2 },
                { text = "Warm", key = 3 },
                { text = "Cold War", key = 4 },
            },
        },
    },
    {
        -- the renderer's seasons (WorldPicture::SetSeason, render c267feb; Chris, 2026-10-18: seasons as a player's
        -- option, visuals' autumn art for SETONS_R): a style pick, today's Summer unless chosen, in no preset; the
        -- picture's alone, from the next map opened
        title = "Season",
        key = 'remaster_season',
        tip = "The map's season, where the map has one: autumn ground, plants and leaves in the wind, and autumn weather (showers, morning fog). Applies from the next map.",
        type = 'toggle',
        default = 0,
        set = Look("remaster_season"),
        custom = {
            states = {
                { text = "Summer", key = 0 },
                { text = "Autumn", key = 1 },
            },
        },
    },
    {
        -- the renderer's render::legacyCampaignLook ([legacycampaign], ba0440d4; taken by each map as it is begun: from
        -- the next map). Chris 12-16: the campaign's remaster is the default, its original look only when a player
        -- turns it on. In no preset.
        title = "Legacy Campaign Look",
        key = 'remaster_legacy_campaign',
        tip = "The campaign's maps in their original look: their own ground, props and light, without the remastered surroundings. Units and effects stay remastered. Off: the campaign's remastered maps. Applies from the next map.",
        type = 'toggle',
        default = 0,
        set = Look("remaster_legacy_campaign"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the same for the game's own skirmish maps (SCMP_*, X1MP_*), remastered since 1.2 (render::legacyCoreLook). In no preset.
        title = "Legacy Map Look",
        key = 'remaster_legacy_maps',
        tip = "The game's own skirmish maps in their original look: their own ground, props and light. Units and effects stay remastered. Off: our remastered maps, where they are installed. Applies from the next map.",
        type = 'toggle',
        default = 0,
        set = Look("remaster_legacy_maps"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's battle looks as one setting (agreed 2026-10-18): World's blastWaves, blastDust, blastDebris, litSmoke, smokeShadows, heatShimmer, unitScars
        title = "Battle Effects",
        key = 'remaster_battle_effects',
        tip = "Blast waves that press the grass and bend the trees, dust and debris, rocks that chip and scorch when hit, smoke and fire lit properly with their shadows, heat shimmer, wrecks and craters that glow and cool, dust, spray and contrails behind moving units, engines' exhausts as glowing plumes, explosions that light their surroundings, remade build effects, and battle scars on units that survive.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_battle_effects"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's WorldPicture::NewLook::kAeonBuild (Chris, 2026-12-22: "Yes, put it in"; "Have gold as a option too
        -- I like it as well"). A taste: in no preset level.
        title = "Aeon Construction",
        key = 'remaster_aeon_build',
        tip = "How the Aeon's units and buildings take shape. Blue: bright liquid climbs the outline and hardens into plates from the ground up. Gold: the same in gold. Earlier: gold metal that hardens from the foot up. Needs Remastered Effects and Battle Effects.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_aeon_build"),
        custom = {
            states = {
                { text = "Blue", key = 1 },
                { text = "Gold", key = 2 },
                { text = "Earlier", key = 0 },
            },
        },
    },
    {
        -- the renderer's WorldPicture::NewLook::kSeraBuild (Chris, 2026-12-24: "The build effect that one is really good").
        -- A taste, as the Aeon's: in no preset level.
        title = "Seraphim Construction",
        key = 'remaster_sera_build',
        tip = "How the Seraphim's units and buildings take shape. Drawn in Light: their lines are drawn in light from the ground up, then the armour comes in plate by plate. Earlier: they grow from a small, dark shape lit from within. Needs Remastered Effects and Battle Effects.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_sera_build"),
        custom = {
            states = {
                { text = "Drawn in Light", key = 1 },
                { text = "Earlier", key = 0 },
            },
        },
    },
    {
        -- the renderer's WorldPicture::NewLook::kEffectsLight (its request 104)
        title = "Light of Fires and Shots",
        key = 'remaster_effects_light',
        tip = "Fires, shots and explosions light the ground, trees and units around them. Shows most at night. Needs no ray tracing.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_effects_light"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's World::energyShields
        title = "Energy Shields",
        key = 'remaster_energy_shields',
        tip = "Shield bubbles that look like energy: what is behind bends as through glass, each hit sends ripples across.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_energy_shields"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- ours (Chris 2026-11-13): the renderer's WorldPicture::SetWrecksOnceSeen, the engine's PropSeenBy; off = the
        -- original game's way; set by no preset level (it is no look: it changes what the player is shown)
        title = "Wrecks Appear Once Seen",
        key = 'remaster_wrecks_once_seen',
        tip = "Off (the original game's way): a wreck shows at once, also one made out of your sight, under the fog. On: a unit's wreck shows, takes the reclaim cursor and gets its reclaim label only once your army or an ally has seen its place. Trees, rocks and the map's own wrecks always show.",
        type = 'toggle',
        default = 0,
        set = Look("remaster_wrecks_once_seen"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- ours (2026-11-17; the renderer's WorldPicture::SetWreckPoses, render 7b30aa05, the engine's batch 173): on =
        -- the original game's way; set by no preset level (it costs nothing and is the original's)
        title = "Wreck Poses",
        key = 'remaster_wreck_poses',
        tip = "On (the original game's way): a unit's wreck keeps the pose the unit died in, a tank's turret turned where it pointed, a walker lying as it fell. Off: every wreck in its resting pose.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_wreck_poses"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's look 15, WorldPicture::SetHiddenOutlines: only what the player may see; none in the Original look
        title = "Hidden Unit Outlines",
        key = 'remaster_hidden_outlines',
        tip = "A faint outline in the army's colour where a unit is hidden behind trees or a hill: your own and allied units, and enemies in sight. Not in the Original look.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_hidden_outlines"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's World::lampsTeamColour (its request 50; Chris, 2026-10-28): not a quality step, so in no preset
        title = "Unit Glow Colour",
        key = 'remaster_lamp_colour',
        tip = "The faint glow of the units' own lights: in their army's colour, or in their faction's own (UEF blue whatever colour you play). Headlights and the rest keep their colours.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_lamp_colour"),
        custom = {
            states = {
                { text = "Faction colour", key = 0 },
                { text = "Team colour", key = 1 },
            },
        },
    },
    {
        -- the renderer's World::headLampColour (its request 78; Chris's test of 2026-11-13: "option for either or follow
        -- the color of your team color is best"): Team at first; the lamps are the remaster's, so in no preset
        title = "Head Lamp Colour",
        key = 'remaster_head_lamp_colour',
        tip = "The beams and lamps of the remastered units' head lights at night: a flashlight's white, the faction's own colour (UEF blue), or your army's colour.",
        type = 'toggle',
        default = 2,
        set = Look("remaster_head_lamp_colour"),
        custom = {
            states = {
                { text = "White", key = 0 },
                { text = "Faction colour", key = 1 },
                { text = "Team colour", key = 2 },
            },
        },
    },
    {
        -- the renderer's World::headLampStrength (Chris, 2026-12-29, on the new head lamps: "can have the new as a default and if someone
        -- wants brighter its a toggle like unit glow"). A taste setting, in no preset, as the lamps' colour above.
        title = "Head Lamp Brightness",
        key = 'remaster_head_lamp_brightness',
        tip = "How bright the head lamps of the remastered units are at night, their beams and the light on the ground. 100: as made. 0: no beams. 200: brightest.",
        type = 'slider',
        default = 100,
        set = Hundredths('remaster_head_lamp_brightness', 100),
        update = Preview('remaster_head_lamp_brightness', 100),
        custom = {
            min = 0,
            max = 200,
            inc = 10,
        },
    },
    {
        -- ours (Chris 2026-11-13): the renderer's WorldPicture::SetAlliesPauseMarks; on = the original game's way (it
        -- marks every allied army's paused units); set by no preset level. Off by default since Chris's test of
        -- 2026-12-03: "For allie pause marks that should default off with on as an option I shouldn't be able to see
        -- ally pause marks take up my entire screen".
        title = "Allies' Pause Marks",
        key = 'remaster_allies_pause_marks',
        tip = "Off: the red pause mark shows on your own paused or switched-off units only. On (the original game's way): on your allies' units too.",
        type = 'toggle',
        default = 0,
        set = Look("remaster_allies_pause_marks"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's HotMetal::softScorch (render 5d77cf6; Chris: the remastered look the default, the old one kept)
        title = "Scorch Glow",
        key = 'remaster_scorch',
        tip = "A fresh scorch where a unit died, while its metal is still hot: Soft, a deep-red bed with bright cracks; Bright, the earlier orange-hot sheet. Needs Battle Effects on.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_scorch"),
        custom = {
            states = {
                { text = "Bright", key = 0 },
                { text = "Soft", key = 1 },
            },
        },
    },
    -- The renderer's looks from Chris's big test (2026-11-01; render/world.h): each on by default, the earlier look kept
    -- as Off (Chris: new looks are player options); in the preset levels by their costs (remasterPresets above).
    -- (ui/user/user_state.h LookSettings has which field of the world each sets.)
    {
        -- the renderer's Ocean::glitter
        title = "Ocean Glitter",
        key = 'remaster_ocean_glitter',
        tip = "The sun's glitter on the sea as a soft path of light round the sun's reflection, the water elsewhere calm. Off: the earlier glitter, the whole sea sparkling with single bright pixels.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_ocean_glitter"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's Ocean::nearSparkle (render 03fc92c; Chris's pick)
        title = "Sea Sparkle",
        key = 'remaster_sea_sparkle',
        tip = "Small glints on the steepest wave faces you look down on, where they catch the sky, also where the camera looks. Off unless chosen: the sea looks calmer without them.",
        type = 'toggle',
        default = 0,
        set = Look("remaster_sea_sparkle"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's Water::clearWater (Chris, 2026-12-16: the new water by default, the old one kept as a choice)
        title = "Clear Water",
        key = 'remaster_clear_water',
        tip = "Clearer shallows you can see the bed through. With the Real Ocean on, also the waves' net of light on the bed, calmer and rougher lanes along the wind, and short waves crossing. Off: the water as it was before.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_clear_water"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's WorldPicture::NewLook::kShallowLight (its request 104): built into the water as a map opens
        title = "Light in the Shallows",
        key = 'remaster_shallow_light',
        tip = "The net of light on a shallow sea floor follows the waves above it. Needs the Real Ocean. A change shows from the next map.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_shallow_light"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's WorldPicture::NewLook::kDeepSea (its request 107; Chris, 2026-12-23, of its film: "Yes, turn it on"):
        -- built into the water as a map opens
        title = "Open Sea",
        key = 'remaster_open_sea',
        tip = "Gusts of wind, smooth streaks and light through the wave crests on open water; it shows most from high up. Needs the Real Ocean. A change shows from the next map.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_open_sea"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's World::shipMotion (its request 98; Chris, 2026-12-16: on by default, with a switch back)
        title = "Ship Motion",
        key = 'remaster_ship_motion',
        tip = "Ships swing after the waves, lean in their turns and answer their guns and hits. A look only: nothing aims or moves differently. Needs the Real Ocean. Off: ships lie on the waves as they did before.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_ship_motion"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's World::streams.clear (its request 98; Chris, 2026-12-16: on by default, with a switch back)
        title = "Clear Streams",
        key = 'remaster_clear_streams',
        tip = "Streams you can see the gravel through, with wet, uneven banks and a current you can see. Needs Weather Effects, and a map with streams. Off: the streams as they were before.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_clear_streams"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's Ripples::shipWaves (its request 98; Chris, 2026-12-16: on by default, with a switch back)
        title = "Ship Waves",
        key = 'remaster_ship_waves',
        tip = "The waves and the foam a ship draws behind it. Needs Water Ripples. Off: the ripples alone, as they were before.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_ship_waves"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's World::unitDetail (render 5ee436a; Chris: a factory's side 'feels too low res')
        title = "Close-up Detail",
        key = 'remaster_unit_detail',
        tip = "Fine grain in the remastered units' paint, and small scratches on their bare metal. Seen only at the nearest zoom, not at play zoom. Off: as before.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_unit_detail"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's World::unitFineMetal (render cf465635, request 85; Takumi's F7 C). On unless chosen (Chris,
        -- 2026-12-09, after its cost: about 0.15 ms a frame with a unit filling the screen); in the presets as Close-up Detail.
        title = "Fine Metal Detail",
        key = 'remaster_fine_metal',
        remasterWith = 'remaster_unit_detail',
        tip = "Fine grain and small scratches on units' bare metal, seen only close up; none at play zoom. Off: as before.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_fine_metal"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's Water::shoreSoak
        title = "Shore Soak",
        key = 'remaster_shore_soak',
        tip = "The ground under the shallow water drawn soaked and dark like the wet beach above it, so the water meets the shore. Off: the earlier look, the shallows bright past the wet band. Needs Weather Effects.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_shore_soak"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- ours as an option (2026-11-17): the renderer's WorldPicture::SetStrongWaterMirror (render 507b42ca; Chris to
        -- the renderer: "Yes, default on"); off = the mirror as the remaster drew it before; set by no preset level
        title = "Land Mirrored in Water",
        key = 'remaster_land_mirror',
        tip = "On: without Ray Tracing the water mirrors the land and rocks beside it strongly, as the ray-traced mirror does. Off: the earlier look, where the water mirrors mostly the sky. With Ray Tracing on it changes nothing.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_land_mirror"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's World::waterFxMirror (its request 69, 2026-11-10; with the modern look, on maps with water)
        title = "Effects Mirrored in Water",
        key = 'remaster_water_mirror',
        tip = "The water mirrors blasts, fire, beams, tracers, trails and shield shells. Off: the water mirrors none of them, the earlier look. Needs the Remastered look; a small cost while a fight is over water.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_water_mirror"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's EnergyShields::bend and steadyUnits (with Energy Shields on)
        title = "Shield Bending",
        key = 'remaster_shield_bend',
        tip = "How much an energy shield bends what is behind it, as through glass. Subtle: a little, and units and buildings under it stay sharp. Full: everything behind it bent, the earlier look. Off: nothing bent. Needs Energy Shields on.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_shield_bend"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "Subtle", key = 1 },
                { text = "Full", key = 2 },
            },
        },
    },
    {
        -- the renderer's World::hullGlow (and hullReach, hullAir, hullEvenColours, hullShare from it: LookSettings)
        title = "Unit Glow at Night",
        key = 'remaster_unit_glow',
        tip = "How strongly the units' own lights glow at night. 100: the earlier glow, at full strength and reach, each army's colour as bright as its lamps say and crowded bases adding up.",
        type = 'slider',
        default = 75,
        set = Hundredths('remaster_unit_glow', 75),
        update = Preview('remaster_unit_glow', 75),
        custom = {
            min = 0,
            max = 100,
            inc = 5,
        },
    },
    {
        -- the renderer's World::hazeMist (request 50; Chris, 2026-11-09: "an option we can adjust like unit glow").
        -- A taste setting: no preset level sets it (remasterPresets), and the original look has no haze of ours.
        title = "Haze & Mist",
        key = 'remaster_haze_mist',
        tip = "How much haze and mist the air holds in clear weather: the mist on low ground, the dust in the air, the haze the far land fades into. 100: as made. 0: clear air. 200: twice as thick. Fog, storms and snowfall are the weather's own and stay. The menu's flight follows it too.",
        type = 'slider',
        default = 100,
        set = Hundredths('remaster_haze_mist', 100),
        update = Preview('remaster_haze_mist', 100),
        custom = {
            min = 0,
            max = 200,
            inc = 10,
        },
    },
    {
        -- the renderer's Post::sharpen
        title = "Sharpen",
        key = 'remaster_sharpen',
        tip = "Sharpens the picture's fine detail, the units' textures most, without halos. 0: no sharpening, the earlier picture. Not with an upscaler, which sharpens by itself.",
        type = 'slider',
        default = 50,
        set = Hundredths('remaster_sharpen', 50),
        update = Preview('remaster_sharpen', 50),
        custom = {
            min = 0,
            max = 100,
            inc = 5,
        },
    },
    {
        -- the renderer's render::denseBranchShields ([densebranch], Astra's pattern; taken when the window's picture is
        -- made: from the next map). On by default: Chris 12-16, "that should be on since it's apart of shield effects
        -- and each faction has that. Like uef hex"; off, the earlier pattern. In no preset (every level leaves it on).
        title = "Dense Branch Shields",
        key = 'remaster_dense_shields',
        tip = "Where a Cybran shield is hit, its pattern drawn as dense branches, as the UEF's shields show their hexagons. Off: the earlier pattern. Shows from the next map.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_dense_shields"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's World::remasteredGate (with the modern look and the remastered effects)
        title = "Gateway and Warp-in",
        key = 'remaster_gateway',
        tip = "The quantum gateway's field remade, and a commander's warp-in in its faction's colours. Off: the original's field and the game's blue flashes. Needs the Remastered look and Remastered Effects.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_gateway"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's World::warpInColours (its request 67, 2026-11-10; with the modern look and the remastered effects)
        title = "Warp-in in Faction Colours",
        key = 'remaster_warpin_colours',
        remasterWith = 'remaster_gateway',
        tip = "A commander warps in with its faction's colours: the shimmer on it and the flashes round it. Off: the earlier warp-in, the shield look on the commander and the game's blue flashes. Needs the Remastered look and Remastered Effects.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_warpin_colours"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's World::ghostLook (ui request 41)
        title = "Ghost Look",
        key = 'remaster_ghost_look',
        tip = "A structure queued or being placed shows as a see-through ghost with a brighter outline, as in the original game. Off: the earlier look, a solid model in one colour.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_ghost_look"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's World::guidePull
        title = "Guide over Grass",
        key = 'remaster_guide',
        tip = "A building's green outline and the placement guide drawn over the grass with a dark edge, easy to line up. Off: the earlier look, partly hidden in tall grass.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_guide"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's World::cloakLook
        title = "Cloak Look",
        key = 'remaster_cloak_look',
        tip = "A cloaked unit drawn as in the original game: a see-through shimmer in its faction's shield colour, its lights off. Off: drawn as an ordinary unit.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_cloak_look"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "<LOC _On>", key = 1 },
            },
        },
    },
    {
        -- the renderer's World::stealthLook and calmVeil (ours: the original shows nothing for radar stealth). Chris, 2026-12-26: "Yeah flowing is far
        -- better that is the new default and calm looks good too"; 1 was the veil that flashed: who had it on has Flowing
        title = "Stealth Veil",
        key = 'remaster_stealth_veil',
        tip = "Your own and allied units hidden from radar (their stealth on, or in a stealth field) wear a veil, so you see which are hidden. Flowing: Cybran units in violet threads with light crawling slowly along them, the others in a pale shimmer. Calm: a faint, steady edge on all, easier on the eye with many units. Off: as in the original game, no sign.",
        type = 'toggle',
        default = 1,
        set = Look("remaster_stealth_veil"),
        custom = {
            states = {
                { text = "<LOC _Off>", key = 0 },
                { text = "Flowing", key = 1 },
                { text = "Calm", key = 2 },
            },
        },
    },
}

-- Ray Tracing's default (Chris, 2026-10-18: every look on at its highest): On where the card can ray trace; where it
-- cannot, its one state, Off. Asked when it is read, as its states are (the card is known once a picture opened).
for _, item in looks do
    if item.key == 'remaster_ray_tracing' then
        item.default = nil
        setmetatable(item, { __index = function(t, k)
            if k == 'default' then return moho64ui_RayTracingSupported() == false and 0 or 1 end
        end })
    end
end

-- A 4K screen (Chris, 2026-12-25: "it legit looks the same but runs far better", on every card): there the Render Scale is
-- Balanced (Quality until 2026-12-29; Chris: "balanced should be the norm") and FSR 3 on by default, for a profile that has neither yet (optionslogic.GetCurrent reads `default` once for each
-- key a profile lacks, at the program's start: before any map) and for the Options' Reset. Not with the original's look: both go
-- off as it is chosen and come back with ours (/lua/options/optionslogic.lua).
-- A profile that has them already is asked once: /moho64ui/lua/fsrnotice.lua. By the window's pixels, from 7 million on (a window on a 4K desktop, 3840 x 2054, too).
function RemasterScreenPixels()
    if not rawget(_G, 'moho64ui_WindowPixels') then return 0 end
    local width, height = moho64ui_WindowPixels(0)
    return width * height
end
function RemasterLargeScreen()
    return RemasterScreenPixels() >= 7000000
end
RemasterLargeScreenValues = { remaster_upscale = 0.59, remaster_temporal_upscale = 1 }
RemasterLargeScreenBefore = { remaster_upscale = 0.67, remaster_temporal_upscale = 1 }  -- (what a 4K screen had by itself until 2026-12-29)
-- The same two as the first step where a card is too slow (the main menu's advice and the first match's check), on a screen of
-- about 1080 lines and more: a GTX 1080 took 21 ms a frame at Low there, and about 11 with Balanced (2026-12-29). The changes, or nil
-- where they are nothing to offer: the original's look, or a Render Scale or FSR 3 of the player's own.
RemasterFsrPixels = 1800000  -- (1920 x 1080, in a window on such a desktop too: 1920 x 992 on Ubuntu, less with a taller title bar; 1680 x 1050 stays below)
function RemasterScaleStep(current)
    if RemasterScreenPixels() < RemasterFsrPixels then return nil end
    if current.remaster_look == 'original' or (current.remaster_preset or 4) == 0 then return nil end
    if (current.remaster_upscale or 1) ~= 1 or (current.remaster_temporal_upscale or 0) ~= 0 then return nil end
    local step = {}
    for key, value in RemasterLargeScreenValues do step[key] = value end
    return step
end
-- The first match's next step down: the Render Scale first, then RemasterLowerStep's. For a player who has turned a smaller Render
-- Scale down already it is the last, when nothing else is left: on a 4K screen, where it is on unless switched off, and after
-- the main menu's "Lower the settings" (firstadvice.lua: the advice 3).
function RemasterNextStep(current)
    local scale = RemasterScaleStep(current)
    if scale and not RemasterLargeScreen() and current.remaster_first_start_advice ~= 3 then return scale end
    local changes, level = RemasterLowerStep(current)
    if changes then return changes, level end
    return scale
end
for _, item in looks do
    if RemasterLargeScreenValues[item.key] then
        local large, own = RemasterLargeScreenValues[item.key], item.default
        item.default = nil
        setmetatable(item, { __index = function(t, k)
            if k ~= 'default' then return nil end
            return RemasterLargeScreen() and large or own
        end })
    end
end

-- Looks added to the preset levels after players had chosen one (2026-12-22): for a profile that has a level but not yet
-- the look, the first value is that level's, not the default (Low would otherwise begin with High's clouds and the fires'
-- light). optionslogic.GetCurrent reads `default` once for each key the profile lacks and saves it; from then on, and
-- without a level, it is the row's own.
for _, item in looks do
    if item.key == 'remaster_deep_clouds' or item.key == 'remaster_effects_light' or item.key == 'remaster_shallow_light' or
        item.key == 'remaster_open_sea' then
        local key, own = item.key, item.default
        item.default = nil
        setmetatable(item, { __index = function(t, k)
            if k ~= 'default' then return nil end
            local saved = import('/lua/user/prefs.lua').GetFromCurrentProfile('options')
            local values = saved and saved[key] == nil and RemasterPresetValues(saved.remaster_preset or 5)
            return values and values[key] or own
        end })
    end
end

-- Real Ocean's first value for a profile that has none yet: what its Weather Effects say, which decided it until 2026-12-25.
for _, item in looks do
    if item.key == 'remaster_real_ocean' then
        item.default = nil
        setmetatable(item, { __index = function(t, k)
            if k ~= 'default' then return nil end
            local saved = import('/lua/user/prefs.lua').GetFromCurrentProfile('options')
            if saved and saved.remaster_real_ocean == nil and saved.remaster_weather_effects == 0 then return 0 end
            return 1
        end })
    end
end

-- The Remastered tab (Chris, 2026-11-08: the Video tab "getting kinda big ... keep the same theme/look"; the layout:
-- docs/ui-options-layout.md, its recommendation (a)): the looks above in sections under the game's own header rows (FAF's
-- Gameplay and Interface tabs have them). The Preset comes first (2026-11-11, the review's 4.2 item 11: the one
-- control that sets all the rest stood ten rows down), then from the screen down to the picture's finish. Display &
-- Performance's seven are the ones no preset level touches; every key a level sets is on this same tab, as the dialog needs
-- (optionslogic.SetValue changes only an option whose control is on the page shown). The prefs keep the options as one
-- flat table, not per tab (optionslogic.GetCurrent), so a player's values stay as they were. A look named in no
-- section goes under a last header "More" (none today: ui/tests/lobby.lua keeps it so).
--
-- Since 2026-12-25 (Chris: "so that its easier to find things") a section shows the few rows most players look for; the
-- second list, the fine single looks, opens with the button on its header (ui/data/hook/lua/ui/dialogs/options.lua). Those
-- rows are made with the rest and only left out of the page's grid, so a preset level, Tab Defaults and the command palette
-- reach them as ever. A row with `remasterWith` is never shown: the row it names sets it too (nobody would set the two
-- apart; each keeps its own key, so an older profile's values stay as they are until that row is changed).
local remasterSections = {  -- [texts]
    { "Preset", { 'remaster_preset', 'remaster_look', 'remaster_unit_models', 'remaster_map_edge' } },
    { "Display & Performance", { 'remaster_frame_rate', 'remaster_upscale', 'remaster_temporal_upscale' },
        { 'remaster_frame_generation', 'remaster_low_latency', 'remaster_graphics_api', 'remaster_graphics_card', 'remaster_texture_streaming', 'remaster_snow_bake' } },
    { "Sky & Light", { 'remaster_atmosphere', 'remaster_soft_shadows', 'remaster_ray_tracing' },
        { 'remaster_deep_clouds', 'remaster_cloud_layout', 'remaster_storm_clouds', 'remaster_night_sky', 'remaster_haze_mist',
          'remaster_outside_shadows', 'remaster_light_prototype' } },
    { "Ground & Weather", { 'remaster_weather_effects', 'remaster_ground_detail', 'remaster_season' },
        { 'remaster_rich_ground', 'remaster_snow_tracks', 'remaster_legacy_campaign', 'remaster_legacy_maps' } },
    { "Water", { 'remaster_real_ocean', 'remaster_clear_water', 'remaster_land_mirror' },
        { 'remaster_water_mirror', 'remaster_water_ripples', 'remaster_ship_waves', 'remaster_ship_motion', 'remaster_open_sea', 'remaster_shallow_light',
          'remaster_clear_streams', 'remaster_shore_soak', 'remaster_ocean_glitter', 'remaster_sea_sparkle' } },
    { "Effects & Battle", { 'remaster_effects', 'remaster_effects_quality', 'remaster_battle_effects' },
        { 'remaster_tracers', 'remaster_contrail_vapour', 'remaster_effects_light', 'remaster_scorch', 'remaster_energy_shields', 'remaster_shield_bend', 'remaster_dense_shields',
          'remaster_aeon_build', 'remaster_sera_build', 'remaster_gateway', 'remaster_warpin_colours' } },
    { "Units & Readability", { 'remaster_unit_glow', 'remaster_hidden_outlines', 'remaster_stealth_veil' },
        { 'remaster_lamp_colour', 'remaster_head_lamp_colour', 'remaster_head_lamp_brightness', 'remaster_unit_detail', 'remaster_fine_metal', 'remaster_cloak_look', 'remaster_ghost_look', 'remaster_guide',
          'remaster_wrecks_once_seen', 'remaster_wreck_poses', 'remaster_allies_pause_marks' } },
    { "Picture & Camera", { 'remaster_photo_look', 'remaster_sharpen', 'remaster_lens' } },
}
-- Rows that do nothing while another is off: drawn grey then (the renderer's reading of 2026-12-25), still to be chosen.
RemasterNeeds = {
    remaster_ship_motion = 'remaster_real_ocean', remaster_open_sea = 'remaster_real_ocean', remaster_shallow_light = 'remaster_real_ocean',
    remaster_ocean_glitter = 'remaster_real_ocean', remaster_sea_sparkle = 'remaster_real_ocean', remaster_shore_soak = 'remaster_weather_effects',
    remaster_ship_waves = 'remaster_water_ripples', remaster_clear_streams = 'remaster_weather_effects',
    remaster_shield_bend = 'remaster_energy_shields', remaster_dense_shields = 'remaster_energy_shields',
    remaster_deep_clouds = 'remaster_atmosphere', remaster_cloud_layout = 'remaster_atmosphere', remaster_storm_clouds = 'remaster_atmosphere',
}
-- Words a player may look for that the row's title has not: the command palette finds the row by them.
local remasterWords = {
    remaster_retreat = "heal health damaged automatic withdraw", remaster_retreat_who = "heal acu sacu automatic withdraw",
    remaster_preset = "quality settings fidelity", remaster_look = "original classic", remaster_unit_models = "original classic design meshes", remaster_map_edge = "outside border frame machinery surround original", remaster_frame_rate = "fps limit cap vsync",
    remaster_low_latency = "input lag delay", remaster_graphics_api = "directx dx12 d3d12", remaster_graphics_card = "gpu",
    remaster_upscale = "resolution fsr fps", remaster_temporal_upscale = "fsr upscaler dlss fps", remaster_frame_generation = "fps fsr",
    remaster_texture_streaming = "vram memory", remaster_atmosphere = "clouds fog sky sun rays volumetric", remaster_soft_shadows = "shadow",
    remaster_ray_tracing = "rtx reflections", remaster_night_sky = "stars moon", remaster_haze_mist = "fog", remaster_weather_effects = "rain snow",
    remaster_ground_detail = "grass plants craters", remaster_season = "autumn", remaster_legacy_maps = "original old skirmish ground", remaster_real_ocean = "sea waves water foam", remaster_land_mirror = "reflections", remaster_water_mirror = "reflections",
    remaster_water_ripples = "wakes rings", remaster_ship_waves = "wake foam", remaster_effects = "explosions smoke fire", remaster_effects_quality = "particles",
    remaster_battle_effects = "explosions dust debris exhaust", remaster_energy_shields = "bubble", remaster_shield_bend = "distortion", remaster_contrail_vapour = "aircraft trail",
    remaster_gateway = "teleport", remaster_unit_glow = "lamps lights", remaster_lamp_colour = "lamps lights team", remaster_head_lamp_colour = "headlights flashlight",
    remaster_head_lamp_brightness = "headlights flashlight brighter beam",
    remaster_hidden_outlines = "silhouette behind trees", remaster_stealth_veil = "radar shimmer hidden", remaster_cloak_look = "invisible shimmer",
    remaster_ghost_look = "build preview", remaster_guide = "build preview outline", remaster_unit_detail = "metal scratches texture", remaster_photo_look = "color grade vignette grain film",
    remaster_sharpen = "blurry", remaster_lens = "depth of field dof",
}
local function Header(title)  -- (the game's header row: its box unseen, only its title; "expected everywhere": FAF's)
    return { title = title, type = 'header', default = '', key = '' }
end
do
    local byKey, placed = {}, {}
    for _, item in looks do byKey[item.key] = item end
    local items, states = {}, {}
    local function HeaderRow(title)  -- (the rows as the tab has them, the closed ones counted)
        for i, one in items do
            if one.type == 'header' and one.title == title then return i end
        end
    end
    -- "Go to Section" (Chris's "drop down menus that open up different remaster options"): the game's own drop-down,
    -- its choice opens that section and scrolls the tab to its header; the last one opens them all. Nothing of it is
    -- applied (no set); each time the tab is made it shows the first section.
    local gotoItem = {
        title = "Go to Section",
        key = 'remaster_goto_section',
        tip = "Opens the chosen section with all its options and scrolls to it. The command palette finds an option by its name.",
        type = 'toggle',
        default = 1,
        remasterNotSearched = true,  -- (the command palette leaves it out: ui/data/lua/palette.lua)
        custom = { states = states },
        update = function(control, value)
            local title = states[value] and states[value].section  -- (nil: all of them)
            -- the combo's group, the row's box, the dialog's grid (FAF's CreateOption)
            local grid = control:GetParent() and control:GetParent():GetParent()
            grid = grid and grid:GetParent()
            local GoTo = rawget(import('/lua/ui/dialogs/options.lua'), 'RemasterGoToSection')
            if GoTo and GoTo(grid, title) then return end
            local row = title and HeaderRow(title) or 1
            if grid and grid.ScrollSetTop then grid:ScrollSetTop('Vert', row) end
        end,
    }
    gotoItem.init = function()
        if gotoItem.change and gotoItem.control then gotoItem.change(gotoItem.control, 1, true) end
    end
    table.insert(items, gotoItem)
    local function Section(title, shown, more)
        table.insert(items, Header(title))
        table.insert(states, { text = title, key = table.getn(states) + 1, section = title })
        for _, item in shown do table.insert(items, item) end
        for _, item in more do
            item.remasterMore = true  -- (behind the header's button)
            table.insert(items, item)
        end
        for _, list in { shown, more } do
            for _, item in list do placed[item.key] = true end
        end
    end
    local function Rows(keys)
        local out = {}
        for _, key in keys or {} do
            if byKey[key] and not placed[key] then table.insert(out, byKey[key]) end
        end
        return out
    end
    for _, section in remasterSections do
        Section(section[1], Rows(section[2]), Rows(section[3]))
    end
    local more = {}
    for _, item in looks do
        if not placed[item.key] then table.insert(more, item) end
    end
    if table.getn(more) > 0 then Section("More", more, {}) end
    table.insert(states, { text = "All Sections Open", key = table.getn(states) + 1 })
    for key, words in remasterWords do
        if byKey[key] then byKey[key].remasterWords = words end
    end
    -- a row that stands for another too: what the player chooses there goes to both (a preset level sets each by its key)
    for _, item in looks do
        local main, key = byKey[item.remasterWith or false], item.key
        if main then
            item.remasterNotSearched = true
            local own = main.update
            main.update = function(control, value)
                if own then own(control, value) end
                import('/lua/options/optionslogic.lua').SetValue(key, value, true)
            end
        end
    end
    options.remaster = { title = "Remastered", key = 'remaster', items = items }
    -- Graphics Card is a row only where there is a choice: more than one card that can be used, or a card kept that the
    -- player may want to give up. Asked each time before the rows are read, by the dialog and by the command palette: the
    -- program lists the cards on a thread, and is waited for here. Returns whether the row is there.
    RemasterCardRow = function()
        local item, at = byKey.remaster_graphics_card, nil
        for i, one in items do
            if one == item then at = i end
        end
        local kept = (import('/lua/user/prefs.lua').GetFromCurrentProfile('options') or {}).remaster_graphics_card
        local wanted = table.getn(item.custom.states) > 2 or (type(kept) == 'string' and kept ~= 'auto')
        if wanted == (at ~= nil) then return wanted end
        if at then
            table.remove(items, at)
        else
            for i, one in items do
                if one.key == 'remaster_graphics_api' then at = i + 1 end
            end
            table.insert(items, at, item)
        end
        return wanted
    end
    local at = table.getn(optionsOrder) + 1
    for i, key in optionsOrder do
        if key == 'video' then at = i + 1 end
    end
    table.insert(optionsOrder, at, 'remaster')
end

-- The tab the Options dialog shows chosen, as a click on its button chooses it (Video's "Show" button; the command
-- palette finds the buttons the same way). A frame later: the button that asks is a row of the page this replaces.
function RemasterShowOptionsTab(key)
    local tabData = options[key]
    ForkThread(function()
        WaitFrames(1)
        local tab = false
        GetFrame(0):ApplyFunction(function(control)
            if not tab and control.tabData == tabData and control.OnClick and not control:IsHidden() then tab = control end
        end)
        if tab then tab:OnClick() end
    end)
end

-- Colour Vision (ours, the Interface tab; Chris, 2026-10-23): the armies' colours, where the player sees them, from a
-- palette that stays apart for a kind of colour blindness (the host's GetArmiesTable colours, a unit's teamColor, the
-- strategic icons and the minimap; ui/user/session_bindings.cpp, ColorVisionColor, has the palettes and their source).
-- Off is the original's colours. Only what is seen: the simulation keeps its army colours (a marker ping still sends the
-- army's own colour: our hook of /lua/ui/game/ping.lua), so a replay is the same either way. FAF's GetArmiesTable is
-- a copy renewed every 4 seconds (/lua/ui/override/ArmiesTable.lua): what reads it (chat names, the unit panel) takes
-- the new colours within that; the strategic icons and the minimap at once. The score board laid its colour bars when
-- it was made: they are given the new colours here, at once (the host's own colours, not FAF's copy; not a defeated
-- army's black, and not while the team colour button has them).
function RemasterRecolourScoreBoard()  -- (also for the tests)
    local score = __modules and __modules['/lua/ui/game/score.lua']
    if not (score and score.controls and score.controls.armyLines and moho64ui_ColorVision and moho64ui_ArmyColors) then
        return
    end
    local _, teamColors = moho64ui_ColorVision()
    if teamColors then return end
    for _, line in score.controls.armyLines do
        local _, seen
        if line.armyID and line.armyID > 0 then _, seen = moho64ui_ArmyColors(line.armyID) end
        if line.color and not line.OOG and seen then
            line.color:SetSolidColor(seen)
        end
    end
end
-- (ours under a header of their own: after FAF's last header, "Casting tools", they looked as if they belonged to it)
-- The game's Language row names the languages in capitals ("DE"), while the settings may hold small ones ("us", what a
-- first start writes): no name matched then, and the row showed the first of the list, Chinese. The language that runs is
-- given the spelling the settings have.
for _, item in options.ui.items do
    if item.key == 'selectedlanguage' and item.custom and __language then
        for _, state in item.custom.states or {} do
            if type(state.key) == 'string' and string.lower(state.key) == string.lower(__language) then state.key = __language end
        end
    end
end

table.insert(options.ui.items, Header("FA Remastered"))
table.insert(options.ui.items, {
    title = "Colour Vision",
    key = 'remaster_color_vision',
    tip = "The armies' colours from a palette that stays apart for colour blindness: on units' icons, the minimap, the score board, chat names and the unit panel. Deuteranopia and Protanopia are the red-green kinds, Tritanopia the blue-yellow one; High Contrast stays apart for all of them at once. Off: the game's own colours. Only your screen changes.",
    type = 'toggle',
    default = 0,
    set = function(key, value, startup)
        ConExecute("remaster_color_vision " .. tostring(value))
        RemasterRecolourScoreBoard()
    end,
    custom = {
        states = {
            { text = "<LOC _Off>", key = 0 },
            { text = "Deuteranopia (red-green)", key = 1 },
            { text = "Protanopia (red-green)", key = 2 },
            { text = "Tritanopia (blue-yellow)", key = 3 },
            { text = "High Contrast", key = 4 },
        },
    },
})

-- Reload Bars (Chris, 2026-12-27; asked for by a player): when the bar of a unit that readies its next shot shows (the
-- renderer's, by LookSettings::reloadBarsAlways). It stands with the game's own rows for life bars: after the last of
-- them that this game's list has (without FAF there is only the one for attached units), else among ours.
do
    local row = {
        title = "Reload Bars",
        key = 'remaster_reload_bars',
        tip = "Heavy artillery, battleships and other slow-firing units show a bar that fills until their next shot is ready: only while selected or under the mouse, or always, as in the original game.",
        type = 'toggle',
        default = 0,
        set = function(key, value, startup)
            ConExecute("remaster_reload_bars " .. tostring(value))
        end,
        custom = {
            states = {
                { text = "On Hover", key = 0 },
                { text = "Always", key = 1 },
            },
        },
    }
    local at = table.getn(options.ui.items) + 1
    for index, item in options.ui.items do
        if item.key == 'show_attached_unit_lifebars' or item.key == 'gui_render_enemy_lifebars' then at = index + 1 end
    end
    table.insert(options.ui.items, at, row)
end

-- The original's path preview, which it has and never shows (Chris, 2026-10-23: "try it first ... I want to see it in
-- action first"): while Shift is held, with the order lines, a line with an arrowhead from the largest selected unit
-- (from its last order) to the place under the mouse, in the colour of the order a click there would give. The exe
-- draws it when its console variable ui_DrawPathPreview is on, which nothing sets (ui/user/user_units.cpp
-- WorkOutPathPreview). Interface tab, off unless chosen.
table.insert(options.ui.items, {
    title = "Path Preview",
    key = 'remaster_path_preview',
    tip = "While Shift is held, an arrow from your selected units' last order to the mouse, in the colour of the order a click there would give.",
    type = 'toggle',
    default = 0,
    set = function(key, value, startup)
        ConExecute("ui_DrawPathPreview " .. tostring(value))
    end,
    custom = {
        states = {
            { text = "<LOC _Off>", key = 0 },
            { text = "<LOC _On>", key = 1 },
        },
    },
})

-- Score Screen Extras (ours; Chris, 2026-11-07, the post-game report): on the score screen's graphs, the game's moments
-- (the replay timeline's markers, a commander killed, an experimental, a nuke, the game's end) and a strip of the
-- fighting; "Army Value (Mass)" in the list of graphs; the Kill Stats chart's ACU column counting kills (FAF's shows
-- the commanders built). Read when a graph or chart is made (ui/data/hook/lua/ui/dialogs/hotstats.lua). On at first, as
-- every remastered addition (Chris, 2026-10-18); Off: FAF's score screen as it is.
table.insert(options.ui.items, {
    title = "Score Screen Extras",
    key = 'remaster_score_extras',
    tip = "On the score screen after a game: the game's big moments (a commander killed, an experimental finished or lost, a nuke, an army defeated) marked on the graphs, with a strip of how much fighting there was, and an Army Value graph. Off: the score screen as in FAF.",
    type = 'toggle',
    default = 1,
    set = function(key, value, startup) end,
    custom = {
        states = {
            { text = "<LOC _Off>", key = 0 },
            { text = "<LOC _On>", key = 1 },
        },
    },
})

-- The interface's size without FAF, whose own option scales it by its scripts: the original lays its windows out in fixed
-- pixels, tiny on a 4K screen (ui/maui/ui_scale.h). Not in FAF's options, and an older program has no such switch.
if not DiskGetFileInfo('/lua/version.lua') and rawget(_G, 'moho64ui_InterfaceScale') then
table.insert(options.ui.items, 1, {
    title = "Interface Size",
    key = 'remaster_interface_size',
    tip = "How large the menus, panels and texts are. Automatic: larger on screens of 1440 lines and more. The original game drew them equally small on every screen.",
    type = 'toggle',
    default = 0,  -- (Automatic; 100 % is the original's)
    set = function(key, value, startup) moho64ui_InterfaceScale(value) end,
    custom = {
        states = {
            { text = "Automatic", key = 0 },
            { text = "100 %", key = 100 },
            { text = "125 %", key = 125 },
            { text = "150 %", key = 150 },
            { text = "175 %", key = 175 },
            { text = "200 %", key = 200 },
        },
    },
})
end

-- Key Bindings: Import from FAF (Chris, 2026-11-06: FAF opens the Key Bindings dialog only in game, F1 or the game's
-- menu, and he looked for the import in Options). A button (the dialog's 'button' type: no value kept) that opens the
-- Key Bindings dialog and asks its "Import from FAF" question at once (ui/data/hook/lua/ui/dialogs/keybindings.lua).
if DiskGetFileInfo('/lua/version.lua') then  -- (only with FAF: the plain Key Bindings window has no such button)
table.insert(options.ui.items, {
    title = "Key Bindings",
    key = 'remaster_import_faf_keys',
    tip = "Opens the Key Bindings window and offers to replace all key bindings with those of your current profile in FAF (Forged Alliance Forever). FAF's own file is only read. In a game the same window opens with F1.",
    type = 'button',
    default = 0,
    update = function(control, value)
        import('/lua/ui/dialogs/keybindings.lua').RemasterOpenKeyBindingsAndImport()
    end,
    set = function(key, value, startup) end,
    custom = {
        text = "Import from FAF...",
    },
})
end

-- The settings as a file (Chris, 2026-11-27, the ideas' number 9; /moho64ui/lua/settingsfile.lua): two buttons (the
-- dialog's 'button' type: no value kept). Save writes the options as the dialog shows them now onto the Desktop as
-- plain text; Load lists the settings files on the Desktop and puts the picked one's values into the dialog, to be
-- applied by its own Apply or OK.
table.insert(options.ui.items, {
    title = "Save Settings",
    key = 'remaster_settings_save',
    tip = "Writes your settings, as this window shows them now, as a small text file onto your Desktop (FA_Remastered_settings_<date>.txt). Keep it as a copy, or put it on another PC's Desktop and load it there. The screen's resolution and the key bindings are not in it: they belong to a PC.",
    type = 'button',
    default = 0,
    update = function(control, value)
        import('/moho64ui/lua/settingsfile.lua').Save()
    end,
    set = function(key, value, startup) end,
    custom = {
        text = "To Desktop...",
    },
})
table.insert(options.ui.items, {
    title = "Load Settings",
    key = 'remaster_settings_load',
    tip = "Shows the settings files that lie on your Desktop and puts the one you pick into this window. Nothing is kept until you press Apply or OK; Cancel leaves everything as it was. A setting this build does not know is left out.",
    type = 'button',
    default = 0,
    update = function(control, value)
        import('/moho64ui/lua/settingsfile.lua').Choose()
    end,
    set = function(key, value, startup) end,
    custom = {
        text = "From Desktop...",
    },
})

-- What plays behind the main menu (Chris approved the flight on 2026-11-08: docs/ui-menuflight.md; the ui chat's lead
-- put both here, on the Interface tab, until the Remaster options are laid out anew): the live flight over a staged
-- battle on Seton's Clutch Remastered (the default; without that map: Dusk), the evening flight over the stock map as
-- before, or one still picture. Live: the main menu changes at once. And the battle's sound: none (the original's menu
-- played music only, the default) or heard from afar.
-- The automatic crash report (ours; ui/user/report.cpp AutoCrashReport; Chris, 2026-11-15: "a background thing that
-- can be disabled in settings"). Read by the main menu's hook when the menu is made (the profile's value: nothing is
-- sent to the program by `set`).
table.insert(options.ui.items, {
    title = "Crash Reports",
    key = 'remaster_crash_reports',
    tip = "On: when the game stopped with a fault or did not close properly (a freeze, a forced close), its next start writes a report as one zip onto your Desktop (the logs, the fault's dump with your user name hidden, the replay, your settings) and says so on the main menu. Nothing is sent anywhere: you decide whether to pass it on. Off: no report is written by itself; the console's remaster_report still writes one.",
    type = 'toggle',
    default = 1,
    set = function(key, value, startup) end,
    custom = {
        states = {
            { text = "<LOC _Off>", key = 0 },
            { text = "<LOC _On>", key = 1 },
        },
    },
})
-- The replay proof (ours; ui/app/game_session.h ReplayProof; the debugger's step A, Chris 2026-11-28: "seamless, always
-- on, not felt", with a switch to turn it off). Read by the program when a game or a replay is launched (GetOptions:
-- nothing is sent by `set`), so it takes effect at the next game.
table.insert(options.ui.items, {
    title = "Replay Proof",
    key = 'remaster_replay_proof',
    tip = "Writes a small file beside each replay so that a replay or a report can be proven to play back exactly the game that was played; a replay with one shows on its timeline whether it does. About 2 MB an hour, never felt. Off: no such file is written and none is compared. From the next game.",
    type = 'toggle',
    default = 1,
    set = function(key, value, startup) end,
    custom = {
        states = {
            { text = "<LOC _Off>", key = 0 },
            { text = "<LOC _On>", key = 1 },
        },
    },
})
table.insert(options.ui.items, {
    title = "Menu Background",
    key = 'remaster_menu_background',
    tip = "What plays behind the main menu: a cinematic flight over a staged battle on Seton's Clutch Remastered, the earlier evening flight over the original map, a still picture (the lightest), or the battle as a film (the default: starts at once, light on the graphics card).",
    type = 'toggle',
    default = 'film',
    set = Look("remaster_menu_background"),
    custom = {
        states = {
            { text = "Remastered Flight", key = 'flight' },
            { text = "Original Dusk", key = 'dusk' },
            { text = "Still", key = 'still' },
            { text = "Film", key = 'film' },
        },
    },
})
table.insert(options.ui.items, {
    title = "Menu Battle Sound",
    key = 'remaster_menu_sound',
    tip = "The menu flight's battle heard from afar under the music, or not at all (the original's menu played music only). From the battle's next start.",
    type = 'toggle',
    default = 'off',
    set = Look("remaster_menu_sound"),
    custom = {
        states = {
            { text = "<LOC _Off>", key = 'off' },
            { text = "Distant", key = 'distant' },
        },
    },
})
-- The factions' loading screens (Chris, 2026-12-04: the visuals track's remastered pictures; docs/ui-options-layout.md,
-- "Loading Screens"): read by the loading screen itself when a game loads (ui/data/hook/lua/ui/game/gamemain.lua,
-- RemasterLoadingPicture), so nothing is sent. Remastered by default (Chris's rule: a new look on, the original's way a
-- choice); a faction whose remastered picture is not there shows the original's either way.
table.insert(options.ui.items, {
    title = "Loading Screens",
    key = 'remaster_loading_screens',
    tip = "The picture behind a game's loading screen: the remastered faction art, or the original's faction film and picture.",
    type = 'toggle',
    default = 'remastered',
    set = function(key, value, startup) end,
    custom = {
        states = {
            { text = "Remastered", key = 'remastered' },
            { text = "Original", key = 'original' },
        },
    },
})
-- The Sound tab's one row of ours (docs/ui-options-layout.md, "Sounds"): under the header "FA Remastered" as in the other tabs
table.insert(options.sound.items, Header("FA Remastered"))
table.insert(options.sound.items, {
    title = "Sounds",
    key = 'remaster_sounds',
    tip = "The original's sounds, or the remastered ones where there is one. Your PC makes them from your own game files the first time, while you play; until then the original is heard. From the next sound.",
    type = 'toggle',
    default = 'original',
    set = Look("remaster_sounds"),
    custom = {
        states = {
            { text = "Original", key = 'original' },
            { text = "Remastered", key = 'remastered' },
        },
    },
})
table.insert(options.sound.items, {
    title = "Echo of the Place",
    key = 'remaster_place_echo',
    tip = "Shots and explosions echo off the hills around them: long in a valley, short on open land, thin over the sea; what sounds under water is dull. Menus, voices and music stay as they are. Off: as the original.",
    type = 'toggle',
    default = 'on',
    set = Look("remaster_place_echo"),
    custom = {
        states = {
            { text = "Off", key = 'off' },
            { text = "On", key = 'on' },
        },
    },
})

-- The game's own graphics settings drive the renderer (Fidelity, Shadow Fidelity, Anti-Aliasing,
-- Level Of Detail, Texture Detail; ui/user/keymap.cpp) and mean what they say (Chris, 2026-10-15), so a player
-- who has never chosen starts at the full look: their defaults are raised to the highest. The
-- anti-aliasing choices are the renderer's (Off, 2, 4).
-- Options the remastered picture does its own way are left out of the menu (the renderer's answer
-- to ui request 24, 2026-10-16): Shadow Resolution (Shadow Fidelity sets the shadows' size),
-- Shadow render distance (the shadows cover every zoom) and Render Sky (the sky lights the scene;
-- without it the picture is wrong, not faster).
-- Vertical Sync and Frametime as well (2026-11-09, the review): they and the Remastered tab's Frame Rate set the
-- same frame pacing (ui/user/keymap.cpp, SC_VERTICALSYNC / SC_FRAMETIMECLAMP / REMASTER_FRAME_RATE). The game's two
-- send only on OK, ours also at the start, so a change on the Video tab held until the next start and then fell
-- back to Frame Rate's. Frame Rate has both (Vertical Sync; Uncapped or a limit), so it is the one place.
local leftOut = { shadow_resolution = true, shadow_render_distance = true, render_skydome = true, vsync = true, frametime = true }
for i = table.getn(options.video.items), 1, -1 do
    if leftOut[options.video.items[i].key] then
        table.remove(options.video.items, i)
    end
end
-- Video is the game's own again; where our looks were, a signpost to their tab (the game's 'button' row)
table.insert(options.video.items, Header("FA Remastered"))
table.insert(options.video.items, {
    title = "Picture options: the Remastered tab",
    key = 'remaster_show_tab',
    tip = "FA Remastered's own picture options (the Remastered Preset, sky, water, effects, units and more) are in the Remastered tab, next to this one.",
    type = 'button',
    default = 0,
    remasterNotSearched = true,
    set = function(key, value, startup) end,
    update = function(control, value) RemasterShowOptionsTab('remaster') end,
    custom = { text = "Show" },
})

-- The Fidelity Presets as the game's, but without Render Sky (left out above), and with Bloom
-- Render on at High and Ultra: the glow belongs to the full modern look (the game's presets turn
-- it off at every level).
local function SetPreset(control, value)
    local logic = import("/lua/options/optionslogic.lua")
    local aa = GetAntiAliasingOptions()
    local aaHigh, aaMedium = 0, 0
    if table.getn(aa) > 0 then
        aaHigh = aa[table.getn(aa)]
        aaMedium = aa[math.ceil(table.getn(aa) / 2)]
    end
    local presets = {
        [0] = { {'fidelity', 0}, {'shadow_quality', 0}, {'texture_level', 2}, {'antialiasing', 0}, {'level_of_detail', 0}, {'bloom_render', 0} },
        [1] = { {'fidelity', 1}, {'shadow_quality', 1}, {'texture_level', 1}, {'antialiasing', 0}, {'level_of_detail', 1}, {'bloom_render', 0} },
        [2] = { {'fidelity', 2}, {'shadow_quality', 2}, {'texture_level', 0}, {'antialiasing', aaMedium}, {'level_of_detail', 2}, {'bloom_render', 1} },
        [3] = { {'fidelity', 2}, {'shadow_quality', 3}, {'texture_level', 0}, {'antialiasing', aaHigh}, {'level_of_detail', 2}, {'bloom_render', 1} },
    }
    for _, pair in presets[value] or {} do
        logic.SetValue(pair[1], pair[2], true)
    end
end

for _, item in options.video.items do
    if item.key == 'fidelity_presets' then item.update = SetPreset
    elseif item.key == 'bloom_render' then item.default = 1  -- (the game's: off; the renderer's look has it on)
    elseif item.key == 'fidelity' then item.default = 2
    elseif item.key == 'shadow_quality' then item.default = 3
    elseif item.key == 'level_of_detail' then item.default = 2
    elseif item.key == 'texture_level' then item.default = 0  -- (High)
    elseif item.key == 'antialiasing' then
        item.default = 4
        item.custom.states = {
            { text = "<LOC OPTIONS_0029>Off", key = 0 },
            { text = "2", key = 2 },
            { text = "4", key = 4 },
        }
    end
end

-- The simulation's order for a new game that has no lobby (a campaign operation; the lobby's own option
-- "Simulation Order" decides for a skirmish or a network game): Chris, 2026-10-31, multicore option 2, our own order for
-- new games by default. Read at the launch (ui/app/game_session.cpp LaunchSinglePlayer). Replays play in their own.
-- (under a header of its own, as ours in the Interface tab: after FAF's "Cursor features" it looked as one of them)
table.insert(options.gameplay.items, Header("FA Remastered"))
table.insert(options.gameplay.items, {
    title = "Simulation Order for New Games",
    key = 'remaster_sim_order',
    tip = "How a new campaign operation works out each moment. Remastered: FA Remastered's own order, made to use many processor cores. Original: the original game's order. Both are exact; a skirmish takes the lobby's own choice, a replay the order it was recorded in.",
    type = 'toggle',
    default = 'parallel',
    custom = {
        states = {
            { text = "Remastered", key = 'parallel' },
            { text = "Original", key = 'original' },
        },
    },
})
-- Big groups' paths in a new game that has no lobby (the lobby's own option "Big Groups" decides for a skirmish): set
-- off together by default (Chris, 2026-12-20: "Yes, on by default"). Read at the launch as the one above.
table.insert(options.gameplay.items, {
    title = "Big Groups in New Games",
    key = 'remaster_path_work',
    tip = "How a big group sets off in a new campaign operation. Set Off Together: of a thousand units ordered to move, nearly all are on their way after one to four seconds; with many armies on the move at once the gain is smaller, and a move in formation is as before. Original: each army works out only a few paths at a time, so they start one after another over some twelve. A game from the skirmish lobby takes the lobby's own choice, a replay or a saved game the one it was made with.",
    type = 'toggle',
    default = 'fast',
    custom = {
        states = {
            { text = "Set Off Together", key = 'fast' },
            { text = "Original", key = 'original' },
        },
    },
})

-- Retreat to Repair (Chris, 2027-01-01; asked for by players): hurt units go back by themselves, by the player's own
-- ordinary orders (/moho64ui/lua/retreat.lua, which reads both rows once a second of the match). Off unless chosen.
table.insert(options.gameplay.items, {
    title = "Retreat to Repair",
    key = 'remaster_retreat',
    tip = "Your damaged units go back by themselves. Aircraft go to an air staging platform with room. The others go to your repair spot, which the key Ctrl-Alt-H sets under the mouse (one on land, one on water for ships; press it there again to take it away), or without one to your nearest engineering station or factory. Engineers on patrol or an engineering station repair them there. A unit you give another order obeys you.",
    type = 'toggle',
    default = 0,
    custom = {
        states = {
            { text = "<LOC _Off>", key = 0 },
            { text = "Below 25% Health", key = 25 },
            { text = "Below 40% Health", key = 40 },
            { text = "Below 60% Health", key = 60 },
        },
    },
})
table.insert(options.gameplay.items, {
    title = "Commanders and Engineers Retreat",
    key = 'remaster_retreat_who',
    tip = "With Retreat to Repair on: whether your engineers and your commanders (support commanders too) go back as the other units do. An engineer leaves what it is building.",
    type = 'toggle',
    default = 0,
    custom = {
        states = {
            { text = "Neither", key = 0 },
            { text = "Engineers", key = 1 },
            { text = "Commanders", key = 2 },
            { text = "Both", key = 3 },
        },
    },
})

-- A look of the Remastered Preset changed by hand: the preset shows Custom once that look is no longer its level's (the
-- design's optional step, docs/ui-options-layout.md 4.2; as the game's own Fidelity, Shadow Fidelity and Render Sky set
-- Fidelity Presets to Custom from their `update`: FAF's /lua/options/options.lua, with optionslogic.SetValue(key, 4, true)).
-- The dialog calls an item's `update` when the player chooses in its drop-down (combo.OnClick without skipUpdate) or lets
-- go of / drags its slider (OnValueSet, OnScrub: FAF's /lua/ui/dialogs/options.lua); the preset's own setting goes through
-- SetValue with skipUpdate, or for a slider through OnValueSet (SetRemasterPreset), which `presetSetting` lets pass. A look
-- set back to the level's value leaves the preset as it is then (Custom stays Custom, as the game's).
function RemasterPresetLookChanged(key, value)  -- (also for the tests)
    if presetSetting then return end
    local logic = import("/lua/options/optionslogic.lua")
    local preset = logic.FindOptionItem('remaster_preset')
    local combo = preset and preset.control
    if not combo or IsDestroyed(combo) or not combo.keyMap then return end
    local level = combo.keyMap[combo:GetItem()]
    local values = RemasterPresetValues(level)
    if values and values[key] ~= nil and values[key] ~= value then
        logic.SetValue('remaster_preset', 5, true)
    end
end
do
    local levelKeys = remasterPresets[4]
    for _, tabKey in optionsOrder do
        for _, item in (options[tabKey] and options[tabKey].items) or {} do
            if type(item.key) == 'string' and levelKeys[item.key] ~= nil and not item.remasterPresetWatched then
                local own, key = item.update, item.key
                item.remasterPresetWatched = true
                item.update = function(control, value)
                    if own then own(control, value) end
                    RemasterPresetLookChanged(key, value)
                end
            end
        end
    end
end

-- Our options' tips in the game's tooltip table: FAF's dialog shows only Tooltips["options_" .. key]
-- (/lua/ui/help/tooltips.lua; its CreateOption, Tooltip.CreateMouseoverDisplay) and never an item's `tip`, so until
-- 2026-11-08 hovering one of ours showed its key and "No Description". An entry already there (a later FAF's) is kept.
do
    local ok, tips = pcall(import, '/lua/ui/help/tooltips.lua')
    tips = ok and tips and tips.Tooltips
    if tips then
        for _, tabKey in optionsOrder do
            for _, item in (options[tabKey] and options[tabKey].items) or {} do
                if item.tip and type(item.key) == 'string' and string.find(item.key, '^remaster_')
                    and not tips['options_' .. item.key] then
                    tips['options_' .. item.key] = { title = item.title, description = item.tip }
                end
            end
        end
    else
        WARN("FA Remastered: the options' tips: no tooltip table")
    end
end
