-- FA Remastered: a profile that has never chosen anything is marked before its options are filled in (ours, not the
-- game's; hooked onto /lua/options/optionslogic.lua). GetCurrent puts the default of every option the profile lacks into
-- the profile and saves it, whoever asks, at the program's start already: from then on nobody could tell a player's choice
-- from a default. The mark is what the first start on graphics built into the processor rests on
-- (/moho64ui/lua/firstadvice.lua, StartLow; Chris, 2026-12-22). It is kept in the profile, so a first start that ended
-- early is still a first start at the next one, and it goes with the first choice of a look (SetCurrent with the preset,
-- a look it holds, the textures or the shadows changed: the Options' OK, a settings file taken in, "Use recommended"; the
-- profile dialog's OK hands the options over as they are; a volume or a key set there first says nothing about the picture).
-- Its value: 0, +1 where the profile had a Texture Detail already, +2 a Shadow Fidelity, +4 an Anti-Aliasing, +8 a Fidelity, +16 a
-- Level of Detail (taken over from the original game).
local kUntouched = 'remaster_untouched'
local kGamesOwn = { 'texture_level', 'shadow_quality', 'antialiasing', 'fidelity', 'level_of_detail' }

local baseGetCurrent = GetCurrent
function GetCurrent()
    local marked, why = pcall(function()
        local current = GetPreference('profile.current')
        if type(current) ~= 'number' or current < 1 then return end  -- (none yet, or a damaged one)
        local Prefs = import("/lua/user/prefs.lua")
        local options = Prefs.GetFromCurrentProfile('options') or {}
        for key, _ in options do  -- (What's new's own note is no choice)
            if type(key) == 'string' and string.sub(key, 1, 9) == 'remaster_' and key ~= 'remaster_whatsnew_seen' then return end
        end
        local had, bit = 0, 1
        for _, key in kGamesOwn do
            if options[key] ~= nil then had = had + bit end
            bit = bit * 2
        end
        options[kUntouched] = had
        -- (a 4K screen: this profile gets FSR 3 by its defaults and is not asked about it later: /moho64ui/lua/fsrnotice.lua)
        local large = rawget(import("/lua/options/options.lua"), 'RemasterLargeScreen')
        if large and large() then options.remaster_fsr_told = 1 end
        Prefs.SetToCurrentProfile('options', options)
    end)
    if not marked then WARN("FA Remastered: the options' first look: " .. tostring(why)) end
    return baseGetCurrent()
end

-- RemasterRestartAsked: the question whether to start again for an option (a language, a size of the interface) is open:
-- what the profile's options become is not decided before its answer, and its Cancel puts others in. The one who asks says
-- which function shows it, before every SetCurrent that may need it.
RemasterRestartAsked = false
local baseSetSummonRestartDialogCallback = SetSummonRestartDialogCallback
function SetSummonRestartDialogCallback(callback)
    if not callback then return baseSetSummonRestartDialogCallback(callback) end
    return baseSetSummonRestartDialogCallback(function(proceed, cancel)
        RemasterRestartAsked = true
        return callback(proceed, function()
            RemasterRestartAsked = false
            return cancel()
        end)
    end)
end

local baseSetCurrent = SetCurrent
function SetCurrent(newOptions, compareOptions)
    if newOptions and newOptions[kUntouched] ~= nil then
        local saved = import("/lua/user/prefs.lua").GetFromCurrentProfile('options') or {}
        local looks = import("/lua/options/options.lua").RemasterPresetValues(4) or {}
        looks.remaster_preset = true
        for _, key in kGamesOwn do looks[key] = true end
        for key, _ in looks do
            if saved[key] ~= newOptions[key] then
                newOptions[kUntouched] = nil
                break
            end
        end
    end
    return baseSetCurrent(newOptions, compareOptions)
end
