-- FA Remastered: a message on the main menu when files of the installed parts (maps, units, ground) are gone, or no part was
-- ever installed (ours; 2026-12-25: the game then shows the original's units, and nothing said why). The program looks at the
-- installer's records in the background (moho64ui_PartsFault: 1 no part is installed, 2 files are gone, which parts', how
-- many; 3 a packed file of the game itself is damaged). Once in a run of the program; "Don't show again" keeps it away until something else is wrong. Called by the main
-- menu's hook (ui/data/hook/lua/ui/menus/main.lua) after the graphics card's message.
local Advice = import("/moho64ui/lua/firstadvice.lua")

local kKey = 'remaster_parts_told'  -- (all profiles: what was said when "Don't show again" was chosen)

-- For the tests: state 'off' (nothing to say yet), 'asking', 'before' (not to be shown again), 'told', 'never'; lines.
State = { state = 'off', lines = {} }

function Text(kind, parts, files)
    local windows = rawget(_G, 'moho64ui_HasDirect3D12') and moho64ui_HasDirect3D12()
    local lines = {}
    if kind == 1 then
        table.insert(lines, LOC("No remastered maps and units are installed: the game shows the original ones."))
        if windows then table.insert(lines, LOC("To add them, close the game, open the FA Remastered Launcher and choose Parts."))
        else table.insert(lines, LOC("To add them, close the game and run get-art.sh in its folder (README.txt says how).")) end
        return "The remastered parts are not installed", lines
    end
    if kind == 3 then
        table.insert(lines, string.format(LOC("The game's own file %s is damaged. The game runs, but some effects and pictures can be missing."), parts))
        if string.sub(string.lower(parts), -4) == ".scd" then
            table.insert(lines, LOC("Let Steam repair it: close the game, in Steam right-click Supreme Commander: Forged Alliance, Properties, Installed Files, Verify integrity of game files."))
        else table.insert(lines, LOC("Let FAF repair it: close the game, start FAF and open any game or replay in it once.")) end
        return "A file of the game is damaged", lines
    end
    table.insert(lines, string.format(LOC("Files are missing from: %s (%d in all). The game runs, but units, maps or effects can look like the original's or be missing."), parts, files))
    if windows then table.insert(lines, LOC("To put them back, close the game, open the FA Remastered Launcher and choose Help, Check the files."))
    else table.insert(lines, LOC("To put them back, close the game and run get-art.sh --check in its folder: it says how.")) end
    return "Some remastered files are missing", lines
end

function Try()
    if State.state ~= 'off' then return State.state end
    if Advice.Controls.box and not IsDestroyed(Advice.Controls.box) then return State.state end
    if Advice.ProfileUnsure() then return State.state end  -- (never over the first start's dialog for the player's name)
    local ask = rawget(_G, 'moho64ui_PartsFault')
    if not ask then return State.state end  -- (an older program)
    local kind, parts, files = ask()
    if not kind then return State.state end
    local what = kind .. "|" .. parts .. "|" .. files
    if kind ~= 3 and GetPreference(kKey) == what then  -- (the parts' is not to be shown again: a damaged file of the game all the same)
        kind, parts, files = ask(false, true)
        if kind ~= 3 then
            State.state = 'before'
            return State.state
        end
        what = kind .. "|" .. parts .. "|" .. files
    end
    local key = kind == 3 and kKey .. '_game' or kKey
    if GetPreference(key) == what then
        State.state = 'before'
        return State.state
    end
    local title, lines = Text(kind, parts, files)
    State.state, State.lines = 'asking', lines
    ask(true)  -- (said: nothing more in this run, after a game either)
    LOG("FA Remastered: the installed parts' message: " .. table.concat(lines, " "))
    Advice.Box({
        title = title, lines = lines, white = 1, yes = "<LOC _Ok>", no = "Don't show again",
        answer = function(ok, never)
            State.state = never and 'never' or 'told'
            if never then
                SetPreference(key, what)
                SavePreferences()
            end
        end,
    })
    return State.state
end
