-- FA Remastered: a young program's word on the main menu, once and never again (ours; Chris, 2026-12-29: nobody shall take it
-- for a finished game; what goes wrong is to be reported. In red in 1.0; for 1.1 "keep it but tone it down a bit": a calm note.
-- Whoever had it with 1.0 does not get it again: the same key). The first of our boxes: the graphics card's
-- message and the recommended settings come after it. Called by the main menu's hook (ui/data/hook/lua/ui/menus/main.lua).
-- To go with a later version, with the same words in the installer and the launcher (ui/installer/gui.cpp, YoungNote).
local Advice = import("/moho64ui/lua/firstadvice.lua")

kKey = 'remaster_first_release_told'  -- (all profiles)

-- For the tests: state 'off' (not said yet), 'asking', 'before' (said in an earlier run), 'told'.
State = { state = 'off', lines = {} }

function Lines()
    local known, key = pcall(function() return import("/moho64ui/lua/report.lua").KeyText() end)
    return {
        LOC("It is very playable, and much of what players reported since the first release is fixed. An older PC may still show visual glitches or run slowly."),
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
        title = "Still young: you may find some bugs", large = true, lines = State.lines, white = 2, yes = "<LOC _Ok>",
        answer = function()
            State.state = 'told'
            SetPreference(kKey, true)
            SavePreferences()
        end,
    })
    return State.state
end
