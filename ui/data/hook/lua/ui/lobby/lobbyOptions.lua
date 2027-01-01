-- FA Remastered: the day, its length, the weather and the map's edge as game options, added to the game's own list
-- (this file is a hook: the program reads it after the game's /lua/ui/lobby/lobbyOptions.lua, which
-- stays as it is). They are only seen: nothing in the simulation depends on them. The program
-- reads them from the game's options when it starts the game's picture (ui/app/game_session.cpp).
table.insert(globalOpts, 1, {
    default = 3,  -- (Morning: Chris, 2026-10-18, every remastered look on by default; "Map's Own Light" is the original)
    label = "Time of Day",
    help = "The hour the game starts at",
    key = 'RemasterDayStart',
    values = {
        { text = "Map's Own Light", help = "The map's fixed light, as in the original game. No day, no night, no weather", key = 'map' },
        { text = "Dawn", help = "The game starts as the sun rises", key = 'dawn' },
        { text = "Morning", help = "The game starts at nine in the morning", key = 'morning' },
        { text = "Noon", help = "The game starts at noon", key = 'noon' },
        { text = "Afternoon", help = "The game starts at three in the afternoon", key = 'afternoon' },
        { text = "Dusk", help = "The game starts as the sun sets", key = 'dusk' },
        { text = "Night", help = "The game starts at midnight", key = 'night' },
        { text = "Random", help = "The game starts at an hour drawn by chance", key = 'random' },
    },
})

table.insert(globalOpts, 2, {
    default = 4,
    label = "Length of Day",
    help = "How long a whole day and night take in game time",
    key = 'RemasterDayLength',
    value_text = "%s Minutes",
    value_help = "A whole day and night take %s minutes of game time",
    values = {
        { text = "Time Stands Still", help = "The hour never changes: with Time of Day this gives a game that is all day, all night, all dawn or all dusk", key = 'still' },
        '5', '10', '20', '30', '45', '60', '90', '120',
    },
})

table.insert(globalOpts, 3, {
    default = 1,
    label = "Weather",
    help = "The weather of the game. With the map's own light there is none",
    key = 'RemasterWeather',
    values = {
        { text = "Changing", help = "The weather changes by itself every few minutes: fair, cloudy, rain, storms, fog", key = 'changing' },
        { text = "Changing, Cold", help = "The weather changes by itself, and it snows in place of rain", key = 'cold' },
        { text = "Changing, Dry", help = "The weather changes by itself and is mostly clear", key = 'dry' },
        { text = "None", help = "Always fair", key = 'none' },
        { text = "Always Clear", help = "A clear sky for the whole game", key = 'clear' },
        { text = "Always Cloudy", help = "Clouds for the whole game", key = 'cloudy' },
        { text = "Always Overcast", help = "A grey sky for the whole game", key = 'overcast' },
        { text = "Always Rain", help = "Rain for the whole game", key = 'rain' },
        { text = "Always Storm", help = "A storm with lightning for the whole game", key = 'storm' },
        { text = "Always Fog", help = "Fog for the whole game", key = 'fog' },
        { text = "Always Snow", help = "Snow for the whole game", key = 'snow' },
    },
})

table.insert(globalOpts, 4, {
    default = 1,
    label = "Map Edge",
    help = "What lies round the map, where no unit can go",
    key = 'RemasterMapEdge',
    values = {
        -- (Chris, 2026-11-10: "On by default", the renderer's request 71 A: the land sculpted for the map past its edges
        -- (its request 62) is what No Machinery shows on a map that brings one; a map without one is laid out again
        -- mirrored, as before. The key stays 'beyond', so what a profile, a preset or a replay kept as 'beyond' shows
        -- it too; the choice 'surround' of 2026-11-09 is gone: a profile that kept it is given this default by the
        -- lobby (its key is no longer one of the values), and the program reads it as 'beyond'.)
        { text = "No Machinery", help = "The land goes on past the map's edge: the map's own sculpted land on maps that bring it (Seton's Clutch Remastered), other maps laid out again mirrored; greyed out where units cannot go", key = 'beyond' },
        { text = "Machinery", help = "The frame of machinery round the map, as in the original game", key = 'frame' },
        -- (the earlier look of No Machinery, kept as a choice: the map laid out again mirrored on every map)
        { text = "Mirrored Map", help = "The map laid out again mirrored past its edge on every map, the earlier look of No Machinery", key = 'mirror' },
    },
})

-- The simulation's order (Chris, 2026-10-31, multicore option 2): new games in our own order, made to run on many
-- cores and as exact as the original's; the original's order for its own replays (they play in the order they were
-- recorded in, whatever this says). The program adds the order's version at the launch (ui/app/game_session.cpp).
table.insert(globalOpts, {
    default = 1,
    label = "Simulation Order",
    help = "How the game works out each moment. Both give the same game on every player's machine",
    key = 'RemasterSimOrder',
    values = {
        { text = "Remastered", help = "FA Remastered's own order, made to use many processor cores (new games)", key = 'parallel' },
        { text = "Original", help = "The original game's order, one core at a time", key = 'original' },
    },
})

-- Big groups' paths (the engine, 2026-12-20; docs/deviations.md 17): the simulation reads the key from the launch's
-- options, where the replay and a saved game keep it; only 'fast' changes anything. Set off together by default
-- (Chris, 2026-12-20: "Yes, on by default"); a game, a replay or a save without the key stays the original's way.
table.insert(globalOpts, {
    default = 1,
    label = "Big Groups",
    help = "How a big group sets off when it is ordered to move",
    key = 'RemasterPathWork',
    values = {
        { text = "Set Off Together", help = "Paths for a big group are worked out sooner: of a thousand units half move after one second, the last after four (with many armies on the move at once the gain is smaller)", key = 'fast' },
        { text = "Original", help = "As in the original game: each army works out only a few paths at a time, so a thousand units start one after another over some twelve seconds", key = 'original' },
    },
})

-- Watch after Defeat (ours; Chris's pick of 2026-11-09): when the player's army is defeated and the game goes on (an
-- allied AI still fights, or the others fight each other), the view goes free over the whole map by itself, where
-- observing is allowed (FAF's lobby allows it in every single-player game). The original changes nothing by itself:
-- the player sees his dead army's fog until he clicks an army's name in the score list; that is Off. The interface
-- does it (ui/data/hook/lua/ui/game/gameresult.lua); the simulation is the same either way.
table.insert(globalOpts, {
    default = 1,
    label = "Watch after Defeat",
    help = "What your view does when your army is defeated and the game goes on",
    key = 'RemasterWatchAfterDefeat',
    values = {
        { text = "On", help = "Your view goes free over the whole map by itself; a click on an army's name in the score list shows that army's view", key = 'on' },
        { text = "Off", help = "As in the original game: the view stays your defeated army's until you click an army's name in the score list", key = 'off' },
    },
})

-- The unit cap past the game's own values (asked for on GitHub, issue 15; Chris, 2026-12-30): the game's own stay as they
-- are, with their places (without FAF the player's choice is kept by its place), and so does the default. The simulation
-- takes the number from the launch's options, where a replay and a saved game keep it.
-- And beside it: walls and storages outside the cap. The simulation reads the key; only 'walls_storage' changes anything.
for at, option in globalOpts do
    if option.key == 'UnitCap' then
        for cap = 2000, 10000, 1000 do
            local text = tostring(cap)
            table.insert(option.values, { text = text, help = string.format(LOC("%s units per player may be in play. High values need a strong PC"), text), key = text })
        end
        table.insert(globalOpts, at + 1, {
            default = 1,
            label = "Walls and Storage in the Unit Cap",
            help = "Whether walls and mass and energy storage count toward the unit cap",
            key = 'RemasterFreeCap',
            values = {
                { text = "Count", help = "As in the original game: every wall and storage counts toward the unit cap", key = 'count' },
                { text = "Do Not Count", help = "Walls and mass and energy storage are free: you can build them even when the unit cap is reached", key = 'walls_storage' },
            },
        })
        break
    end
end

-- Fog of War with black ground (asked for on GitHub, issue 15; Chris, 2026-12-31): a third value behind the game's own two,
-- which keep their places. The simulation takes every value but 'none' as fog of war on, so the game is the same as with
-- 'explored'; the program reads the key for the picture (ui/app/game_session.cpp).
for _, option in globalOpts do
    if option.key == 'FogOfWar' then
        table.insert(option.values, { text = "Black until Seen", help = "Ground your army has never seen is black, on the minimap too. Units need sight or radar as usual", key = 'unexplored' })
        break
    end
end

-- Without FAF: the original's lobby knows neither a value given by its key alone nor an option without a setting's
-- name (`pref`: the player's choice is kept under it, by its place in the list, and its help text is looked for by it).
-- Nor does it read `help`: it looks in the game's list of help texts, for the option by `pref` and for the value chosen by
-- 'lob_' .. key .. '_' .. value, and showed "No Description" (with a warning in the log) for each of ours.
if not DiskGetFileInfo('/lua/version.lua') then
    local Tooltips = import('/lua/ui/help/tooltips.lua').Tooltips
    for _, option in globalOpts do
        if string.find(option.key, '^Remaster') then
            option.pref = 'Lobby_' .. option.key
            for i, value in option.values do
                if type(value) ~= 'table' then
                    option.values[i] = { text = string.format(LOC(option.value_text), value), help = string.format(LOC(option.value_help), value), key = value }
                end
                value = option.values[i]
                Tooltips['lob_' .. option.key .. '_' .. value.key] = { title = value.text, description = value.help }
            end
            Tooltips[option.pref] = { title = option.label, description = option.help }
        elseif option.key == 'FogOfWar' then  -- (the game's own; its last value is ours, and so are the words for it)
            local value = option.values[table.getn(option.values)]
            if value.key == 'unexplored' then Tooltips.lob_FogOfWar_unexplored = { title = value.text, description = value.help } end
        elseif option.key == 'UnitCap' then  -- (the game's own; its high values are ours)
            for _, value in option.values do
                local tip = 'lob_UnitCap_' .. value.key
                if not Tooltips[tip] then Tooltips[tip] = { title = value.text, description = value.help } end
            end
        end
    end
end
