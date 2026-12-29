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
        -- (the original's look in a profile older than these two options: the picture stays the original's on a 4K screen too)
        if options.remaster_look == 'original' and (options.remaster_upscale == nil or options.remaster_temporal_upscale == nil) then
            if options.remaster_upscale == nil then options.remaster_upscale = 1 end
            if options.remaster_temporal_upscale == nil then options.remaster_temporal_upscale = 0 end
            Prefs.SetToCurrentProfile('options', options)
        end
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

-- RemasterVerifyUntil: the game's question "Click OK to accept these settings" (15 seconds, then its Cancel puts the options
-- before back, from its own table) may be open until then: no box of ours changes an option meanwhile (firstadvice.lua, ProfileUnsure).
RemasterVerifyUntil = false
local baseSetSummonVerifyDialogCallback = SetSummonVerifyDialogCallback
function SetSummonVerifyDialogCallback(callback)
    if not callback then return baseSetSummonVerifyDialogCallback(callback) end
    return baseSetSummonVerifyDialogCallback(function(undo)
        RemasterVerifyUntil = CurrentTime() + 20
        return callback(function()
            RemasterVerifyUntil = false
            return undo()
        end)
    end)
end

-- FSR 3 on a 4K screen (options.lua, RemasterLargeScreen) goes with our looks: both of its options off as the original's look
-- is chosen (noted in the profile, remaster_fsr_told = 2; 4: they stood at Quality, a 4K screen's own until
-- 2026-12-29), and on again with ours, on a smaller screen or window too, if nobody
-- changed either of them meanwhile. 3: a settings file has just said both (settingsfile.lua): they stay as it says.
local function FollowLook(saved, new)
    local O = import("/lua/options/options.lua")
    local on = rawget(O, 'RemasterLargeScreenValues')
    if not on then return end
    local was, is = saved.remaster_look == 'original', new.remaster_look == 'original'
    local function At(options, values)
        for key, value in values do if options[key] ~= value then return false end end
        return true
    end
    local function Put(values, note)
        for key, value in values do
            new[key] = value
            pcall(SetValue, key, value, true)  -- (the row of an Options dialog that stays open)
        end
        new.remaster_fsr_told = note
    end
    local off, before = { remaster_upscale = 1, remaster_temporal_upscale = 0 }, O.RemasterLargeScreenBefore
    local gone = saved.remaster_fsr_told == 2 or saved.remaster_fsr_told == 4
    if new.remaster_fsr_told == 3 or (gone and not At(new, off)) then
        new.remaster_fsr_told = 1  -- (chosen: nothing comes back by itself any more)
        return
    end
    if O.RemasterLargeScreen() and is and not was and At(saved, on) and At(new, on) then Put(off, 2)
    elseif O.RemasterLargeScreen() and is and not was and At(saved, before) and At(new, before) then Put(off, 4)
    elseif was and not is and (new.remaster_fsr_told == 2 or new.remaster_fsr_told == 4) and At(new, off) then
        Put(new.remaster_fsr_told == 4 and before or on, 1)
    end
end

local baseSetCurrent = SetCurrent
function SetCurrent(newOptions, compareOptions)
    if newOptions then
        local followed, why = pcall(FollowLook, import("/lua/user/prefs.lua").GetFromCurrentProfile('options') or {}, newOptions)
        if not followed then WARN("FA Remastered: FSR 3 with the look: " .. tostring(why)) end
    end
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
