-- FA Remastered: the first release's word on the main menu, in red, once and never again (ours; Chris, 2026-12-29: nobody shall
-- take a first release for a finished game; what goes wrong is to be reported). The first of our boxes: the graphics card's
-- message and the recommended settings come after it. Called by the main menu's hook (ui/data/hook/lua/ui/menus/main.lua).
-- To go with a later version, with the same words in the installer and the launcher (ui/installer/gui.cpp, FirstReleaseNote).
local Advice = import("/moho64ui/lua/firstadvice.lua")

kKey = 'remaster_first_release_told'  -- (all profiles)

-- For the tests: state 'off' (not said yet), 'asking', 'before' (said in an earlier run), 'told'.
State = { state = 'off', lines = {} }

function Lines()
    local known, key = pcall(function() return import("/moho64ui/lua/report.lua").KeyText() end)
    return {
        LOC("It is very playable, but not finished. It may crash, show visual glitches or run slowly, above all on an older PC."),
        string.format(LOC("If you spot something, please report it: Report a Problem in the main menu%s."), known and key and " (" .. key .. ")" or ""),
    }
end

function Try()
    if State.state ~= 'off' then return State.state end
    if GetPreference(kKey) then
        State.state = 'before'
        return State.state
    end
    if Advice.Controls.box and not IsDestroyed(Advice.Controls.box) then return State.state end
    if Advice.ProfileUnsure() then return State.state end  -- (never over the first start's dialog for the player's name)
    -- (nor over a box of ours that the player has opened: the report's question while it is typed in, What's new, the settings file)
    if import("/moho64ui/lua/report.lua").State.open or import("/lua/ui/uimain.lua").RemasterEscapeCount() > 0 then return State.state end
    State.state, State.lines = 'asking', Lines()
    Advice.Box({
        title = "First release: expect bugs", red = 1, lines = State.lines, white = 2, yes = "<LOC _Ok>",
        answer = function()
            State.state = 'told'
            SetPreference(kKey, true)
            SavePreferences()
        end,
    })
    return State.state
end
