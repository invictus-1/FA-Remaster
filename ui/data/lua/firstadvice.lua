-- FA Remastered: the first start's recommendation (ours, not the game's; Chris, 2026-11-27, the ideas' number 1:
-- "make sure it starts on ultra for everyone but recommends lower settings if their pc is too weak"). Every
-- remastered look starts at its highest, on every PC. Once per profile, on the main menu, the renderer is asked what
-- it suggests for this graphics card (the host's moho64ui_SuggestedPreset: the Remastered Preset, Texture Detail and
-- Shadow Fidelity, by the card's memory and ray tracing); where that is LOWER than what is set, a box says so and
-- offers it: "Use recommended" puts the three in as the Options dialog's OK would, "Keep my settings" changes nothing.
-- Nothing is ever changed without that click, and nothing is ever raised. Either way the profile's options then hold
-- remaster_first_start_advice = 1 and the box never comes again for that profile (the Options' graphics-memory strip
-- keeps showing the recommendation: /moho64ui/lua/memory_strip.lua).
-- The measured check in a player's first game stays as it is (the hook of /lua/ui/game/gamemain.lua: the card's time
-- per frame, a question, Ray Tracing first): this one is by memory, before a game is loaded; that one by speed.
-- Called by the main menu's hook (ui/data/hook/lua/ui/menus/main.lua) while the menu is up.
-- [speedtest] (ui/REQUESTS.md 97, agreed with the renderer 2026-12-13; Chris's yes) By the card's speed too: before the
-- box, the card's speed test runs once (the host's moho64ui_StartSpeedTest: a fixed piece of work beside the menu's frames
-- for about a second, timed by the card's own clock), when the menu's picture is up, no box is open and no shader is being
-- compiled (moho64ui_ShaderWork: compiling 0, `compiled` unchanged for one look). Its result is kept for all profiles
-- (SetPreference, remaster_card_speed: the card, its driver, the test's version) and given back at the next start
-- (moho64ui_SetSpeedTest), so the test runs again only for another card or driver. The renderer's suggestion then steps
-- the preset down to one the card draws in about 16.7 ms. So that the menu and the first match neither ask twice nor
-- contradict each other: "Keep my settings" here, on a box that rests on the card's measured speed, also marks the
-- match's check as done (it never asks; on a box by memory alone the match still measures); "Use recommended" marks the
-- advice 2 ("Lower the settings", so without FSR 3: 3), and the match then measures without a word and asks only if the card is still too slow, saying "still";
-- nothing to recommend: the match's check as before. A profile whose first match has checked already (a game begun
-- while the menu still waited for its test) gets no box: the match has decided.
-- [builtin] (Chris, 2026-12-22: "integrated graphics [...] if someone is launching it with that it starts low") Where the
-- game RUNS on graphics built into the processor (moho64ui_CardKind 2, or 3: the processor itself; whatever other card
-- the PC has), a profile that has never chosen anything of ours is put on the Remastered Preset Low with Medium textures
-- before its first picture of a world (StartLow: by the main menu at once and by every game's loading screen, for one
-- begun without the menu or before its next look), noted in the profile (remaster_first_start_low). The Intel graphics of a 2019 laptop took 901 ms for
-- a picture at Ultra, and Linux resets such a chip after 640. The box then comes as ever, says why it started so, and may
-- offer more, but only by the card's measured speed. Every other PC starts at the highest as before.
-- [fsr] (Chris, 2026-12-25: "Yes, offer it") On a screen of about 1080 lines and more (up to a 4K one, where FSR 3 is on by
-- itself), where the card's measured speed says that it does not hold 60 frames a second at the settings as they are: FSR 3 with
-- Render Scale Balanced is offered beside the lower preset, as a choice of its own; where even the lowest suggestion is too slow
-- without it, it is part of the recommendation. Never set without a click. (Until 2026-12-29 Quality, and not at
-- 1080 lines; Chris, after a GTX 1080 at 1080p: "without render scale its rough but with it on its very playable".)
local UIUtil = import("/lua/ui/uiutil.lua")

-- How things stand, for the tests: state 'off' (not tried yet), 'waiting' (no graphics device to ask yet), 'none'
-- (nothing lower to recommend: no box), 'before' (the profile was asked before), 'asking', 'used', 'kept'; text (the
-- box's lines joined), want (the three values offered).
State = { state = 'off', text = "", want = false }
Controls = { box = false }

local kKey = 'remaster_first_start_advice'
local kKeys = { 'remaster_preset', 'texture_level', 'shadow_quality' }
local kFsrKeys = { 'remaster_upscale', 'remaster_temporal_upscale' }  -- [fsr]
local kLowKey = 'remaster_first_start_low'  -- (this profile was started at Low: the kind of its graphics then, 2 or 3)
local kUntouchedKey = 'remaster_untouched'  -- (nothing chosen yet: /lua/options/optionslogic.lua's hook)
-- What of the game's own graphics settings goes down with Low there, in the order of the mark's bits (1, 2, 4 ...): as the
-- original's own "Low", but for its textures and shadows. A match on the Linux laptop's UHD 630: 252 ms a picture with the last
-- three at their defaults, 141 with these. The third of each: our default, the only value that is ever lowered (another one is the
-- player's own, whatever the mark says: a profile of 2026-12-22 was marked for the first two alone).
local kLowOwn = { { 'texture_level', 1, 0 }, { 'shadow_quality', 1, 3 }, { 'antialiasing', 0, 4 }, { 'fidelity', 1, 2 }, { 'level_of_detail', 1, 2 } }
local kCheckKey = 'remaster_first_start_check'  -- (the first match's check: the hook of /lua/ui/game/gamemain.lua)
kSpeedKey = 'remaster_card_speed'  -- (all profiles: one result per card and driver)
local kBudgetMs = 1000 / 60
local kSlowMs = 16.7 * 1.15  -- (the renderer's "near enough": WorldPicture::SuggestedPreset's kNear)
-- How many looks (two seconds apart) the test waits for the shader compiler to fall quiet before the advice goes on by
-- memory alone (a first start compiles for a minute and more).
kQuietLooks = 90

-- The speed test of this run, for the tests: asked (started once: it is not started again this run), looks (made
-- while waiting for quiet shaders), compiled (the compiler's count at the last look), given (a kept result was taken).
Speed = { asked = false, looks = 0, compiled = false, given = false }

function Asked()
    return (import("/lua/user/prefs.lua").GetFromCurrentProfile('options') or {})[kKey] ~= nil
end

-- The first match's check has run for this profile (or was marked done by "Keep my settings").
function CheckDone()
    return (import("/lua/user/prefs.lua").GetFromCurrentProfile('options') or {})[kCheckKey] ~= nil
end

-- No profile to change now: none yet (or a damaged one, 0), the profile dialog is up (its Cancel puts the profile
-- before back, and that one's options are not put in force again), or the question whether to start again for an option is,
-- or the one whether a new resolution is to stay.
function ProfileUnsure()
    local current = GetPreference('profile.current')
    if type(current) ~= 'number' or current < 1 then return true end
    local logic = import("/lua/options/optionslogic.lua")
    if rawget(logic, 'RemasterRestartAsked') then return true end
    local verify = rawget(logic, 'RemasterVerifyUntil')
    if verify and CurrentTime() < verify then return true end
    local panel = rawget(import("/lua/ui/dialogs/profile.lua"), 'RemasterPanel')
    return panel and not IsDestroyed(panel) and true or false
end

-- [builtin] The first start on graphics built into the processor: Low, Medium textures. Returns true when it was done now.
-- Only for a profile that has never chosen anything (remaster_untouched, set by the hook of optionslogic.lua before the
-- defaults are filled in and gone with the first choice; and neither the box nor the first match's check has asked), so no
-- player's own setting is ever changed; each of kLowOwn stays too where the profile had it already (taken over from the
-- original game). Tried again and again until the graphics device is known.
-- An error in it is said once and it is not tried again in this run.
local failed = false
local forced = false  -- (Low's looks as ForceLow put them in force, by option; false: nothing of it)
local function Failed(why)
    WARN("FA Remastered: the first start on graphics built into the processor: " .. tostring(why))
end

-- What ForceLow put in force and the profile has otherwise by now, put in force as the profile has it. The options' own
-- SetCurrent sets only what differs from what was SAVED, and what is in force here was never saved: without this a look
-- the player left at Ultra in the first dialog's Options stood at Low until the next start, whatever the Options said.
local function EndForced()
    if not forced then return end
    local was = forced
    forced = false
    local logic = import("/lua/options/optionslogic.lua")
    local options = logic.GetCurrent()
    for _, section in logic.GetOptionsData() do
        for _, item in section.items do
            if item.set and was[item.key] ~= nil and options[item.key] ~= was[item.key] then item.set(item.key, options[item.key], true) end
        end
    end
end

function StartLow()
    if failed then return false end
    local ran, result = pcall(StartLowNow)
    if not ran then
        failed = true
        Failed(result)
    end
    -- (the profile is there and sure: lowered or not, the picture is what it says)
    if forced and import("/lua/user/prefs.lua").ProfilesExist() and not ProfileUnsure() then
        local ended, why = pcall(EndForced)
        if not ended then Failed(why) end
    end
    return ran and result or false
end

-- Before there is a profile at all (the very first start, its dialog up): Low's looks are put in force without being
-- saved, since a world may begin behind the dialog (the menus' background without its film). StartLow follows at once on
-- the dialog's OK (the hook of /lua/ui/dialogs/profile.lua): it lowers the new profile, or puts its options in force.
local function ForceLow()
    if forced then return end
    local values = import("/lua/options/options.lua").RemasterPresetValues(1) or {}
    for _, own in kLowOwn do values[own[1]] = own[2] end
    forced = values
    for _, section in import("/lua/options/optionslogic.lua").GetOptionsData() do
        for _, item in section.items do
            if item.set and values[item.key] ~= nil then item.set(item.key, values[item.key], true) end
        end
    end
    LOG("FA Remastered: graphics built into the processor, no profile yet: Low's looks until there is one")
end

function StartLowNow()
    local kind = rawget(_G, 'moho64ui_CardKind') and moho64ui_CardKind()
    if kind ~= 2 and kind ~= 3 then return false end
    local Prefs = import("/lua/user/prefs.lua")
    if not Prefs.ProfilesExist() then
        local ran, why = pcall(ForceLow)  -- (of its own: an error here must not keep the profile to come from Low)
        if not ran then Failed(why) end
        return false
    end
    if ProfileUnsure() then return false end
    import("/lua/options/optionslogic.lua").GetCurrent()  -- (marks a profile nobody has looked at yet)
    local saved = Prefs.GetFromCurrentProfile('options') or {}
    local had = saved[kUntouchedKey]
    if type(had) ~= 'number' or saved[kKey] ~= nil or saved[kCheckKey] ~= nil then return false end
    -- (the mark alone is not trusted: an older build of ours, or a mod that writes the options itself, leaves it in a
    -- profile whose player has chosen since. The preset must still be the default, Ultra, and every look as Ultra has it.)
    local preset = saved.remaster_preset
    local chosen = preset ~= nil and preset ~= 4
    for key, value in import("/lua/options/options.lua").RemasterPresetValues(4) or {} do
        if saved[key] ~= nil and saved[key] ~= value and key ~= 'remaster_ray_tracing' then chosen = true end
    end
    if chosen then
        saved[kUntouchedKey] = nil
        Prefs.SetToCurrentProfile('options', saved)
        SavePreferences()
        return false
    end
    local want = { remaster_preset = 1 }
    for _, own in kLowOwn do
        local value = saved[own[1]]
        want[own[1]] = value ~= nil and (math.mod(had, 2) == 1 or value ~= own[3]) and value or own[2]
        had = math.floor(had / 2)
    end
    Use(want)
    local options = Prefs.GetFromCurrentProfile('options') or {}
    options[kLowKey] = kind
    Prefs.SetToCurrentProfile('options', options)
    SavePreferences()
    LOG("FA Remastered: the first start: graphics built into the processor: started at the Remastered Preset Low, Texture Detail " .. want.texture_level)
    return true
end

-- The profile was started at Low and its preset has not been changed since.
function StillLow(current)
    local options = import("/lua/user/prefs.lua").GetFromCurrentProfile('options') or {}
    return options[kLowKey] ~= nil and current.remaster_preset == 1
end

-- What to offer a profile started at Low: the suggestion itself, also where it is higher, but higher only when it rests on
-- the card's measured speed (its memory says little: such a chip uses the computer's). nil when nothing would change. With High or
-- Ultra what else went down with Low goes back up to our defaults, where it is still as Low had it.
function OfferAfterLow(s, current)
    if not s or not s.preset or s.preset < 0 then return nil end
    if not s.card_ms or s.card_ms <= 0 then return Offer(s, current) end
    local want = { remaster_preset = math.max(1, s.preset), texture_level = s.texture_level or 0, shadow_quality = s.shadow_quality or 3 }
    if want.remaster_preset == 1 then return Offer(s, current) end  -- (Low already: at most lower textures)
    if want.remaster_preset == current.remaster_preset and want.texture_level == current.texture_level and want.shadow_quality == current.shadow_quality then return nil end
    if want.remaster_preset >= 3 then
        for i = 3, table.getn(kLowOwn) do
            local own = kLowOwn[i]
            if current[own[1]] == own[2] then want[own[1]] = own[3] end
        end
    end
    return want
end

-- The profile's answer: 1 asked (kept, or nothing to recommend), 2 the recommendation used (the first match then says
-- "still" if it asks); `checkDone`: the first match's check is not to run either ("Keep my settings").
local function MarkAsked(value, checkDone)
    local Prefs = import("/lua/user/prefs.lua")
    local options = Prefs.GetFromCurrentProfile('options') or {}
    options[kKey] = value or 1
    if checkDone then options[kCheckKey] = 1 end
    Prefs.SetToCurrentProfile('options', options)
    SavePreferences()
end

-- The card's speed before the advice: a result kept from an earlier start given back, or the test started once the
-- shaders are quiet. True while the advice is to wait for it (asked again in two seconds). Without the host's calls,
-- or once the test was asked for in this run (it ended with a result or without: the suggestion says which), false.
function SpeedWaits()
    if not rawget(_G, 'moho64ui_StartSpeedTest') or Speed.asked then return false end
    if moho64ui_SpeedTestText() ~= "" then return false end
    local kept = GetPreference(kSpeedKey)
    if type(kept) == 'string' and kept ~= "" and moho64ui_SetSpeedTest(kept) then
        Speed.given = true
        LOG("FA Remastered: the first start's recommendation: the card's speed as measured before (" .. kept .. ")")
        return false
    end
    local work = rawget(_G, 'moho64ui_ShaderWork') and moho64ui_ShaderWork()
    if not work then return false end
    Speed.looks = Speed.looks + 1
    local quiet = work.compiling == 0 and Speed.compiled == work.compiled
    Speed.compiled = work.compiled
    if not quiet then
        if Speed.looks < kQuietLooks then return true end
        LOG("FA Remastered: the first start's recommendation: shaders still being compiled after " .. Speed.looks .. " looks: by memory alone")
        Speed.asked = true
        return false
    end
    Speed.asked = true
    if not moho64ui_StartSpeedTest() then return false end
    LOG("FA Remastered: the first start's recommendation: the card's speed test started")
    return true
end

-- What to offer for the renderer's suggestion `s` ({preset, texture_level, shadow_quality}) against the options as
-- they are set (`current`); nil when nothing of it is lower, when there is no suggestion, or when the Remastered
-- Preset is Custom (5: the player has set the looks one by one). Each value offered is the lower of the suggestion's
-- and the one set (Texture Detail counts down: 0 High, 2 Low), so nothing is raised. `noRays`: the card has no ray
-- tracing, so Ultra is High's picture (the two differ only in it): High is not offered against Ultra for itself.
function Offer(s, current, noRays)
    if not s or not s.preset or s.preset < 0 or not current then return nil end
    local preset, texture, shadow = current.remaster_preset or 4, current.texture_level or 0, current.shadow_quality or 3
    if preset == 5 then return nil end
    local want = {
        remaster_preset = math.min(s.preset, preset),
        texture_level = math.max(s.texture_level or 0, texture),
        shadow_quality = math.min(s.shadow_quality or 3, shadow),
    }
    if noRays and preset == 4 and want.remaster_preset == 3 then want.remaster_preset = 4 end
    if want.remaster_preset == preset and want.texture_level == texture and want.shadow_quality == shadow then return nil end
    return want
end

-- [fsr] What FSR 3 with Render Scale Balanced allows on this card: a table as Offer's with those two keys in it, or nil. `s` the
-- suggestion as things are set, `ask(preset, streaming, scale, fsr3)` the host's. Second result: true when it is a choice beside
-- the lower preset `want` (FSR 3 lets the card keep more looks), false when it belongs into the recommendation (the card is too slow
-- even for what is suggested without it).
function FsrOffer(s, current, want, ask, noRays)
    local options = import("/lua/options/options.lua")
    local values = not options.RemasterLargeScreen() and current.remaster_preset ~= 5 and options.RemasterScaleStep(current)
    if not values then return nil end
    if not s.card_ms or s.card_ms <= 0 or not s.card_ms_now or s.card_ms_now <= kSlowMs then return nil end
    local t = ask(current.remaster_preset, nil, values.remaster_upscale, values.remaster_temporal_upscale)
    if not t or not t.preset or t.preset < 0 or not t.card_ms or t.card_ms <= 0 then return nil end
    local with = Offer(t, current, noRays) or
        { remaster_preset = current.remaster_preset or 4, texture_level = current.texture_level or 0, shadow_quality = current.shadow_quality or 3 }
    for key, value in values do with[key] = value end
    if want and with.remaster_preset > want.remaster_preset and s.card_ms <= kSlowMs then return with, true end
    if s.card_ms > kSlowMs and t.card_ms < s.card_ms then return with, false end
    return nil
end

-- An option's value in the Options dialog's own words ("Remastered Preset High").
local function Named(key, value)
    local ok, item = pcall(function() return import('/lua/options/optionslogic.lua').FindOptionItem(key) end)
    item = ok and item or nil
    local text = tostring(value)
    for _, st in (item and item.custom and item.custom.states) or {} do
        if st.key == value then text = LOC(st.text or text) end
    end
    return LOC((item and item.title) or key) .. " " .. text
end

-- "a and b and c", in the language's own way (Chinese has a comma and no blanks).
function Joined(parts)
    local text = parts[1]
    for i = 2, table.getn(parts) do text = string.format(LOC("%s and %s"), text, parts[i]) end
    return text
end

-- What of `want` would change, in the Options' words; `noFsr`: without FSR 3's own two rows.
function Changes(want, current, noFsr)
    local changes = {}
    for _, key in kKeys do
        if want[key] ~= current[key] then table.insert(changes, Named(key, want[key])) end
    end
    for _, key in noFsr and {} or kFsrKeys do
        if want[key] ~= nil and want[key] ~= current[key] then table.insert(changes, Named(key, want[key])) end
    end
    return changes
end

-- The box's lines for an offer: what the card is (its memory in GB when `cardMB` is known, ray tracing or not when
-- `rayTracing` is not nil, and [speedtest] about how long it takes a frame at the settings as they are when `cardMsNow`
-- is known and past the renderer's "near enough", 16.7 x 1.15), what is recommended (only what would change), and where to change it later.
function Lines(want, current, cardMB, rayTracing, cardMsNow, fsr)
    local card = {}
    if cardMB and cardMB > 0 then table.insert(card, string.format(LOC("has %.0f GB of memory"), cardMB / 1024)) end
    if rayTracing == false then table.insert(card, LOC("does not do ray tracing")) end
    local slow = cardMsNow and cardMsNow > kSlowMs
    if slow then table.insert(card, string.format(LOC("would take about %.0f ms a frame at these settings"), cardMsNow)) end
    local lines = { LOC("FA Remastered starts with every look at its highest.") }
    if slow then
        table.insert(lines, string.format(LOC("Your graphics card %s; 60 frames a second need under 16.7."), Joined(card)))
    elseif table.getn(card) > 0 then
        table.insert(lines, string.format(LOC("Your graphics card %s: a large game at these settings may need more."), Joined(card)))
    else
        table.insert(lines, LOC("A large game at these settings may need more than your graphics card has."))
    end
    if fsr then  -- [fsr] (two ways to choose from)
        local less = Changes(fsr, current, true)
        if table.getn(less) == 0 then
            table.insert(lines, LOC("Use AMD FSR 3: the world is drawn a little smaller and sharpened up to your screen, and every look stays."))
        else
            table.insert(lines, string.format(LOC("Use AMD FSR 3: the world is drawn a little smaller and sharpened up to your screen, with %s."), table.concat(less, ", ")))
        end
        table.insert(lines, string.format(LOC("Or keep the full sharpness with lower settings: %s."), table.concat(Changes(want, current), ", ")))
    else
        table.insert(lines, string.format(LOC("Recommended for this PC: %s."), table.concat(Changes(want, current), ", ")))
    end
    table.insert(lines, LOC("You can change this at any time in Options."))
    return lines
end

-- The box's lines for a profile started at Low (OfferAfterLow); without a `want` they only say why.
function LinesAfterLow(want, current)
    local lines = { LOC("The graphics of this PC are built into its processor, so FA Remastered started with low settings.") }
    if want then
        local changes = Changes(want, current)
        for i = 3, table.getn(kLowOwn) do
            local key = kLowOwn[i][1]
            if want[key] ~= nil then table.insert(changes, Named(key, want[key])) end
        end
        table.insert(lines, string.format(LOC("Recommended for this PC: %s."), table.concat(changes, ", ")))
    end
    table.insert(lines, LOC("You can change this at any time in Options."))
    return lines
end

-- The three put in as the Options dialog's OK puts a choice in (optionslogic SetCurrent: each option's own `set`,
-- then the profile's options saved); a new Remastered Preset with the looks its level sets, as its row would.
function Use(want)
    local logic = import("/lua/options/optionslogic.lua")
    local current = logic.GetCurrent()
    if want.remaster_preset ~= current.remaster_preset then
        for key, value in import("/lua/options/options.lua").RemasterPresetValues(want.remaster_preset) or {} do current[key] = value end
        current.remaster_preset = want.remaster_preset
    end
    for _, own in kLowOwn do
        if want[own[1]] ~= nil then current[own[1]] = want[own[1]] end
    end
    for _, key in kFsrKeys do
        if want[key] ~= nil then current[key] = want[key] end
    end
    logic.SetCurrent(current)
end

-- The box for an offer. Enter or "Use recommended" puts it in; Escape, "Keep my settings" or a click beside it
-- changes nothing (and, where `speedKnown`, the box resting on the card's measured speed, marks the first match's
-- check done). Of the game's own parts (its Popup, its text, its buttons), as the report's box.
-- [builtin] Without a `want` (a profile started at Low, nothing else to recommend) the box only says so: one button, OK.
-- [fsr] With `fsr` (what FSR 3 allows, a choice beside `want`) three buttons: FSR 3 first, for Enter too.
function Show(want, lines, speedKnown, fsr)
    return Box({
        title = "Recommended settings for this PC", lines = lines,
        white = fsr and 3 or table.getn(lines) == 4 and 3 or table.getn(lines) == 3 and 2 or 1,  -- (the recommendation itself)
        yes = fsr and "Use FSR 3" or want and "Use recommended" or "<LOC _Ok>", no = want and "Keep my settings" or false,
        other = fsr and "Lower the settings" or false,
        answer = function(used, no, other)
            local chosen = other and want or used and (fsr or want) or false
            used = chosen and true or false
            if used then Use(chosen) end
            MarkAsked(used and (other and 3 or 2) or 1, not used and speedKnown)  -- (kept, by the card's speed: the first match does not ask either)
            State.state = used and 'used' or 'kept'
            LOG("FA Remastered: the first start's recommendation: " .. (used and (chosen == fsr and "FSR 3 used" or "used") or "kept as it was"))
        end,
    })
end

-- A box of ours on the main menu, one at a time (cardnotice.lua's too): title, lines (sentences, wrapped here; number `white`
-- in white), one button or two (yes, no). answer(true) once for yes and Enter, answer(false, true) for no, answer(false) for Escape and a click beside it.
-- [fsr] A third button between the two (other): answer(false, false, true). With `red` the box is in larger letters, its title and its line number `red` in red.
function Box(spec)
    if Controls.box and not IsDestroyed(Controls.box) then return Controls.box end
    local Popup = import("/lua/ui/controls/popups/popup.lua").Popup
    local Group = import("/lua/maui/group.lua").Group
    local LayoutHelpers = import("/lua/maui/layouthelpers.lua")
    local WrapText = import("/lua/maui/text.lua").WrapText
    local parent = GetFrame(0)
    local content = Group(parent)
    local size = spec.red and 16 or 14
    local probe = UIUtil.CreateText(content, "", size, UIUtil.bodyFont)
    probe:Hide()
    local width = 600
    local rows = { { text = spec.title, size = spec.red and 24 or 18, colour = spec.red and 'FFFF4D5E' or UIUtil.fontColor }, { text = "", size = 6 } }
    for i, line in spec.lines do
        local colour = i == spec.red and 'FFFF4D5E' or i == spec.white and 'FFFFFFFF' or 'FFA0A8B0'
        for _, part in WrapText(line, LayoutHelpers.ScaleNumber(width), function(t) return probe:GetStringAdvance(t) end) do
            table.insert(rows, { text = part, size = size, colour = colour })
        end
        table.insert(rows, { text = "", size = 2 })
    end
    local height = 14
    for _, row in rows do height = height + row.size + 6 end
    LayoutHelpers.SetDimensions(content, width + 40, height + 84)
    local texts, top = {}, 14
    for _, row in rows do
        local t = UIUtil.CreateText(content, row.text, row.size, UIUtil.bodyFont)
        if row.colour then t:SetColor(row.colour) end
        LayoutHelpers.AtTopIn(t, content, top)
        LayoutHelpers.AtHorizontalCenterIn(t, content)
        top = top + row.size + 6
        table.insert(texts, t)
    end
    local use = UIUtil.CreateButtonWithDropshadow(content, '/BUTTON/large/', spec.yes)
    local keep = spec.no and UIUtil.CreateButtonWithDropshadow(content, '/BUTTON/large/', spec.no) or false
    local other = keep and spec.other and UIUtil.CreateButtonWithDropshadow(content, '/BUTTON/large/', spec.other) or false
    LayoutHelpers.AtBottomIn(use, content, 10)
    LayoutHelpers.AtHorizontalCenterIn(use, content)
    if keep then
        LayoutHelpers.AtBottomIn(keep, content, 10)
        -- (their middles 300 apart, or as far as they are wide: the original's button is wider than FAF's; the box as wide as both)
        local count = other and 3 or 2
        content.Width:Set(function() return math.max(LayoutHelpers.ScaleNumber(width + 40), use.Width() * count + LayoutHelpers.ScaleNumber(12 * count)) end)
        local function middle() return content.Left() + content.Width() / 2 end
        local function away(button) return other and button.Width() + LayoutHelpers.ScaleNumber(4) or math.max(LayoutHelpers.ScaleNumber(150), button.Width() / 2) end
        use.Left:Set(function() return math.floor(middle() - away(use) - use.Width() / 2) end)
        keep.Left:Set(function() return math.ceil(middle() + away(keep) - keep.Width() / 2) end)
    end
    local box = Popup(parent, content)
    box.texts, box.content, box.use, box.keep, box.other = texts, content, use, keep, other
    if other then
        LayoutHelpers.AtBottomIn(other, content, 10)
        LayoutHelpers.AtHorizontalCenterIn(other, content)
    end
    local answered, escaped = false, false
    local function Answer(used, no, third)
        if answered then return end
        answered = true
        spec.answer(used, no, third)
        if not IsDestroyed(box) then box:Close() end
    end
    -- (the game's popup takes its escape handler off the stack twice when Escape closes it by that handler: once here)
    box.OnEscapePressed = function(self)
        escaped = true
        Answer(false)
    end
    -- (and on the main menu Escape goes past that handler to the menu's own: named here while the box is up,
    -- ui/data/hook/lua/ui/uimain.lua)
    local uimain = import("/lua/ui/uimain.lua")
    local function OnEscape() Answer(false) end
    uimain.RemasterEscapePush(OnEscape)
    box.OnClosed = function(self)
        uimain.RemasterEscapeDrop(OnEscape)
        if not escaped then import("/lua/ui/dialogs/eschandler.lua").PopEscapeHandler() end
        Controls.box = false
        Answer(false)  -- (a click beside it: kept)
    end
    use.OnClick = function() Answer(true) end
    if keep then keep.OnClick = function() Answer(false, true) end end
    if other then other.OnClick = function() Answer(false, false, true) end end
    UIUtil.MakeInputModal(box, function() Answer(true) end, function() Answer(false) end)
    Controls.box = box
    return box
end

-- One try, by the main menu's hook each time it looks (every two seconds while the menu is up): nothing once the
-- profile was asked or a box is up; nothing yet while no graphics device answers (a menu without its live
-- background has none: the measured check in the first game is then the only one); nothing yet while the card's
-- speed test waits or runs (state 'testing'); else the box, or the note that nothing is to recommend. Returns the state.
function Try()
    if Controls.box and not IsDestroyed(Controls.box) then return State.state end
    if ProfileUnsure() then return State.state end
    if StartLow() then State.state = 'off' end  -- (also another new profile made in this run: the box is for it too)
    if State.state == 'used' or State.state == 'kept' or State.state == 'none' then return State.state end
    -- (started at Low, the first match's check decides nothing: the box still says why, and may offer more)
    if Asked() or (CheckDone() and not StillLow(import("/lua/options/optionslogic.lua").GetCurrent())) then
        State.state = 'before'
        return State.state
    end
    local ask = rawget(_G, 'moho64ui_SuggestedPreset')
    local logic = import("/lua/options/optionslogic.lua")
    local current = logic.GetCurrent()
    local s = ask and ask(current.remaster_preset)
    if not s then
        State.state = 'waiting'
        return State.state
    end
    if SpeedWaits() then
        State.state = 'testing'
        return State.state
    end
    s = ask(current.remaster_preset) or s  -- (again: a result given back or just come in)
    if s.pending then
        State.state = 'testing'
        return State.state
    end
    local measured = rawget(_G, 'moho64ui_SpeedTestText') and moho64ui_SpeedTestText() or ""
    if measured ~= "" and GetPreference(kSpeedKey) ~= measured then
        SetPreference(kSpeedKey, measured)
        SavePreferences()
        LOG("FA Remastered: the first start's recommendation: the card's speed kept (" .. measured .. ")")
    end
    if StillLow(current) then
        local want = OfferAfterLow(s, current)
        local with, beside = FsrOffer(s, current, want, ask)
        if with and not beside then want = with end  -- [fsr] (too slow even at Low: FSR 3 with it)
        local lines = LinesAfterLow(want, current)
        State.want, State.text, State.state = want or false, table.concat(lines, " "), 'asking'
        State.speedKnown = false  -- (the first match still measures: Low is where it starts)
        LOG("FA Remastered: the first start's recommendation: started at Low, " .. (want and "asking (" .. tostring(s.reason) .. "): " .. lines[2] or "nothing else to recommend (" .. tostring(s.reason) .. ")"))
        Show(want, lines, false)
        return State.state
    end
    local noRays = rawget(_G, 'moho64ui_RayTracingSupported') and moho64ui_RayTracingSupported() == false
    local want = Offer(s, current, noRays)
    local with, beside = FsrOffer(s, current, want, ask, noRays)  -- [fsr]
    if with and not beside then want, with = with, nil end
    if not want then
        MarkAsked(1)
        State.state = 'none'
        LOG("FA Remastered: the first start's recommendation: nothing lower to recommend for this card (" .. tostring(s.reason) .. ")")
        return State.state
    end
    local now = rawget(_G, 'moho64ui_CardMemoryNow') and moho64ui_CardMemoryNow()
    local rays = rawget(_G, 'moho64ui_RayTracingSupported') and moho64ui_RayTracingSupported()
    local lines = Lines(want, current, now and now.total, rays, s.card_ms_now and s.card_ms_now > 0 and s.card_ms_now or nil, with)
    State.fsr = with or false
    State.want, State.text, State.state = want, table.concat(lines, " "), 'asking'
    State.speedKnown = (s.card_ms or -1) > 0
    LOG("FA Remastered: the first start's recommendation: asking (" .. tostring(s.reason) .. "): " .. lines[3])
    Show(want, lines, State.speedKnown, with)
    return State.state
end
