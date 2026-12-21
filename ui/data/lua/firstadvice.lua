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
-- advice 2, and the match then measures without a word and asks only if the card is still too slow, saying "still";
-- nothing to recommend: the match's check as before. A profile whose first match has checked already (a game begun
-- while the menu still waited for its test) gets no box: the match has decided.
local UIUtil = import("/lua/ui/uiutil.lua")

-- How things stand, for the tests: state 'off' (not tried yet), 'waiting' (no graphics device to ask yet), 'none'
-- (nothing lower to recommend: no box), 'before' (the profile was asked before), 'asking', 'used', 'kept'; text (the
-- box's lines joined), want (the three values offered).
State = { state = 'off', text = "", want = false }
Controls = { box = false }

local kKey = 'remaster_first_start_advice'
local kKeys = { 'remaster_preset', 'texture_level', 'shadow_quality' }
local kCheckKey = 'remaster_first_start_check'  -- (the first match's check: the hook of /lua/ui/game/gamemain.lua)
kSpeedKey = 'remaster_card_speed'  -- (all profiles: one result per card and driver)
local kBudgetMs = 1000 / 60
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

-- The box's lines for an offer: what the card is (its memory in GB when `cardMB` is known, ray tracing or not when
-- `rayTracing` is not nil, and [speedtest] about how long it takes a frame at the settings as they are when `cardMsNow`
-- is known and past the renderer's "near enough", 16.7 x 1.15), what is recommended (only what would change), and where to change it later.
function Lines(want, current, cardMB, rayTracing, cardMsNow)
    local card = {}
    if cardMB and cardMB > 0 then table.insert(card, string.format(LOC("has %.0f GB of memory"), cardMB / 1024)) end
    if rayTracing == false then table.insert(card, LOC("does not do ray tracing")) end
    local slow = cardMsNow and cardMsNow > kBudgetMs * 1.15  -- (the renderer's "near enough": WorldPicture::SuggestedPreset's kNear)
    if slow then table.insert(card, string.format(LOC("would take about %.0f ms a frame at these settings"), cardMsNow)) end
    local changes = {}
    for _, key in kKeys do
        if want[key] ~= current[key] then table.insert(changes, Named(key, want[key])) end
    end
    local lines = { LOC("FA Remastered starts with every look at its highest.") }
    if slow then
        table.insert(lines, string.format(LOC("Your graphics card %s; 60 frames a second need under 16.7."), Joined(card)))
    elseif table.getn(card) > 0 then
        table.insert(lines, string.format(LOC("Your graphics card %s: a large game at these settings may need more."), Joined(card)))
    else
        table.insert(lines, LOC("A large game at these settings may need more than your graphics card has."))
    end
    table.insert(lines, string.format(LOC("Recommended for this PC: %s."), table.concat(changes, ", ")))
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
    current.texture_level, current.shadow_quality = want.texture_level, want.shadow_quality
    logic.SetCurrent(current)
end

-- The box for an offer. Enter or "Use recommended" puts it in; Escape, "Keep my settings" or a click beside it
-- changes nothing (and, where `speedKnown`, the box resting on the card's measured speed, marks the first match's
-- check done). Of the game's own parts (its Popup, its text, its buttons), as the report's box.
function Show(want, lines, speedKnown)
    if Controls.box and not IsDestroyed(Controls.box) then return Controls.box end
    local Popup = import("/lua/ui/controls/popups/popup.lua").Popup
    local Group = import("/lua/maui/group.lua").Group
    local LayoutHelpers = import("/lua/maui/layouthelpers.lua")
    local WrapText = import("/lua/maui/text.lua").WrapText
    local parent = GetFrame(0)
    local content = Group(parent)
    local probe = UIUtil.CreateText(content, "", 14, UIUtil.bodyFont)
    probe:Hide()
    local width = 600
    local rows = { { text = "Recommended settings for this PC", size = 18, colour = UIUtil.fontColor }, { text = "", size = 6 } }
    for i, line in lines do
        local colour = i == 3 and 'FFFFFFFF' or 'FFA0A8B0'  -- (the recommendation itself in white)
        for _, part in WrapText(line, LayoutHelpers.ScaleNumber(width), function(t) return probe:GetStringAdvance(t) end) do
            table.insert(rows, { text = part, size = 14, colour = colour })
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
    local use = UIUtil.CreateButtonWithDropshadow(content, '/BUTTON/large/', "Use recommended")
    local keep = UIUtil.CreateButtonWithDropshadow(content, '/BUTTON/large/', "Keep my settings")
    LayoutHelpers.AtBottomIn(use, content, 10)
    LayoutHelpers.AtBottomIn(keep, content, 10)
    LayoutHelpers.AtHorizontalCenterIn(use, content, -150)
    LayoutHelpers.AtHorizontalCenterIn(keep, content, 150)
    local box = Popup(parent, content)
    box.texts, box.content, box.use, box.keep = texts, content, use, keep
    local answered, escaped = false, false
    local function Answer(used)
        if answered then return end
        answered = true
        if used then Use(want) end
        MarkAsked(used and 2 or 1, not used and speedKnown)  -- (kept, by the card's speed: the first match does not ask either)
        State.state = used and 'used' or 'kept'
        LOG("FA Remastered: the first start's recommendation: " .. (used and "used" or "kept as it was"))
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
    keep.OnClick = function() Answer(false) end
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
    if State.state == 'used' or State.state == 'kept' or State.state == 'none' then return State.state end
    if Asked() or CheckDone() then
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
    local want = Offer(s, current, rawget(_G, 'moho64ui_RayTracingSupported') and moho64ui_RayTracingSupported() == false)
    if not want then
        MarkAsked(1)
        State.state = 'none'
        LOG("FA Remastered: the first start's recommendation: nothing lower to recommend for this card (" .. tostring(s.reason) .. ")")
        return State.state
    end
    local now = rawget(_G, 'moho64ui_CardMemoryNow') and moho64ui_CardMemoryNow()
    local rays = rawget(_G, 'moho64ui_RayTracingSupported') and moho64ui_RayTracingSupported()
    local lines = Lines(want, current, now and now.total, rays, s.card_ms_now and s.card_ms_now > 0 and s.card_ms_now or nil)
    State.want, State.text, State.state = want, table.concat(lines, " "), 'asking'
    State.speedKnown = (s.card_ms or -1) > 0
    LOG("FA Remastered: the first start's recommendation: asking (" .. tostring(s.reason) .. "): " .. lines[3])
    Show(want, lines, State.speedKnown)
    return State.state
end
