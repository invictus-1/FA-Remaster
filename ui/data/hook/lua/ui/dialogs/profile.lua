-- FA Remastered: the profile dialog where no profile is there yet, and whether it is up (ours, not the game's; hooked onto
-- /lua/ui/dialogs/profile.lua).
-- The dialog's OK compares the chosen profile's options with those of the profile that was current when it opened. On a PC
-- where the game was never started there was none: OK raised an error, the dialog stayed, and Cancel wants a profile too.
-- FAF's client always gives its game a profile, so it never shows there; here the main menu opens this dialog at a first
-- start (2026-12-22). With no profile at the opening, nothing counts as changed, and once the dialog has gone the
-- options of the profile are put in force as at a start.
-- RemasterPanel: the dialog while it is up. The profile it is on is not chosen for good before OK, so nothing of ours
-- changes that profile meanwhile (/moho64ui/lua/firstadvice.lua).
RemasterPanel = false

local baseCreateDialog = CreateDialog
local hostGetPreference = GetPreference
function CreateDialog(exitBehavior)
    local profiles, current = hostGetPreference("profile.profiles"), hostGetPreference("profile.current")
    if profiles and current and profiles[current] then
        RemasterPanel = baseCreateDialog(exitBehavior)
        return RemasterPanel
    end
    -- (as if the profile chosen by then had been current all along: the first look at the profiles, the dialog's own)
    local before = setmetatable({}, { __index = function()
        return { options = import("/lua/options/optionslogic.lua").GetCurrent() }
    end })
    local given = false
    GetPreference = function(key, default)
        if key == "profile.profiles" and not given then
            given = true
            return before
        end
        return hostGetPreference(key, default)
    end
    local made, panel = pcall(baseCreateDialog, function()
        import("/lua/options/optionslogic.lua").Apply(true)
        if exitBehavior then exitBehavior() end
    end)
    GetPreference = hostGetPreference
    if not made then error(panel) end
    RemasterPanel = panel
    return panel
end
