-- FA Remastered: FSR 3 offered once on a 4K screen (ours; Chris, 2026-12-25: "auto turn fsr on"). A new profile there starts
-- with it (/lua/options/options.lua, RemasterLargeScreen). A profile made before that, or on a smaller screen, keeps what it
-- has: this box on the main menu offers it, once per profile, and changes nothing without a click. Not where the player has
-- a Render Scale or FSR 3 already, nor with the original's look. Called by the main menu's hook (ui/data/hook/lua/ui/menus/main.lua).
local Advice = import("/moho64ui/lua/firstadvice.lua")

local kKey = 'remaster_fsr_told'  -- (in the profile's options; 2, 4: optionslogic.lua, FollowLook)

-- For the tests: state 'off' (nothing to say yet), 'before' (asked before, or on already), 'asking', 'used', 'kept'.
State = { state = 'off' }

local function MarkTold()
    local Prefs = import("/lua/user/prefs.lua")
    local options = Prefs.GetFromCurrentProfile('options') or {}
    options[kKey] = 1
    Prefs.SetToCurrentProfile('options', options)
    SavePreferences()
end

local function Use()
    local logic = import("/lua/options/optionslogic.lua")
    local current = logic.GetCurrent()
    for key, value in import("/lua/options/options.lua").RemasterLargeScreenValues do current[key] = value end
    logic.SetCurrent(current)  -- (the Options dialog's OK: each changed option's `set`, then the profile saved)
end

function Try()
    if State.state == 'asking' or State.state == 'used' or State.state == 'kept' then return State.state end
    if Advice.Controls.box and not IsDestroyed(Advice.Controls.box) then return State.state end
    if not import("/lua/options/options.lua").RemasterLargeScreen() then return State.state end
    if Advice.ProfileUnsure() or not import("/lua/user/prefs.lua").ProfilesExist() then return State.state end
    local current = import("/lua/options/optionslogic.lua").GetCurrent()
    if current[kKey] ~= nil then
        State.state = 'before'
        return State.state
    end
    if current.remaster_look == 'original' or current.remaster_preset == 0 then return State.state end
    if (current.remaster_upscale or 1) ~= 1 or (current.remaster_temporal_upscale or 0) ~= 0 then
        MarkTold()
        State.state = 'before'
        return State.state
    end
    State.state = 'asking'
    LOG("FA Remastered: a 4K screen drawn at its own size: FSR 3 offered")
    Advice.Box({
        title = "A faster picture on your screen",
        lines = {
            LOC("FA Remastered can draw the world a little smaller and sharpen it up to your screen with AMD FSR 3."),
            LOC("It looks almost the same and gives many more frames a second."),
            LOC("You can change this at any time in Options."),
        },
        white = 2, yes = "Turn it on", no = "Keep my settings",
        answer = function(used)
            if used then Use() end
            MarkTold()
            State.state = used and 'used' or 'kept'
            LOG("FA Remastered: FSR 3 on a 4K screen: " .. (used and "turned on" or "left off"))
        end,
    })
    return State.state
end
