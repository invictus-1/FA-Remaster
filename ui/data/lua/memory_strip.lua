-- The Options' graphics-memory strip (ours; Chris's wish of 2026-11-14 through the engine: "a small vram calculator
-- spot that tells you how much vram it'll eat and if too much is on it'll recommend to lower a few settings"; his aim:
-- weak PCs as close to max as they carry). The numbers are the renderer's (ui/REQUESTS.md 57, render 106f227f:
-- WorldPicture::EstimateCardMemory, pure arithmetic from its measures, those of the units taken anew on 2026-12-25, the map's, units' and effects' share on 2026-12-28; within 1.4 % of every late-game run of 2026-11-14
-- at 8 GB; only the Large game is measured) through the host's moho64ui_CardMemoryEstimate, and the card's own memory
-- and the system's budget for the program through moho64ui_CardMemoryNow (nil where no picture of the world is drawn on
-- the interface's thread). The original game has no such thing.
-- A small panel under the Options dialog, on its Video and Remastered tabs: the estimate for the settings AS CHOSEN IN
-- THE DIALOG (its working set, before Apply) against the card's own memory, a bar, the largest parts, the parts the renderer has
-- not counted yet (never shown as free), and over the budget the settings that give the most back (each asked of the
-- estimate one step lower, the others as chosen). It changes no setting. It follows the dialog every 15 frames.
-- Its place and look are for Chris's eye (handoff: build it, show him a picture, not finished before his word).
local LayoutHelpers = import('/lua/maui/layouthelpers.lua')
local Bitmap = import('/lua/maui/bitmap.lua').Bitmap
local UIUtil = import('/lua/ui/uiutil.lua')

-- For the tests: the panel, the lines shown, the last estimate and the advice.
State = { panel = false, lines = {}, estimate = false, now = false, advice = {}, hidden = true, needed = 0, card = false }

local kWidth = 664    -- (the Options dialog's panel is 698 wide at scale 1: the strip a little narrower)
local kGameSize = "large"  -- (only the Large game is measured: the strip says "a large late game")
local kRows = 13      -- (the text's rows at most: the lines wrapped to the panel's width)

-- The working set's values (the dialog's currentOptionsSet: every option's value as chosen, before Apply) as the
-- renderer's CardMemoryChoice. The window's size is the screen's now (a change of the display mode in the Video tab
-- is not followed until it is applied: INFERRED good enough for a first look).
function Choice(set)
    set = set or {}
    local function num(key, otherwise)
        local v = set[key]
        if type(v) == 'number' then return v end
        if type(v) == 'string' and tonumber(v) then return tonumber(v) end
        return otherwise
    end
    local function on(key, otherwise) return num(key, otherwise and 1 or 0) ~= 0 end
    local fsr3, fg = on('remaster_temporal_upscale', false), on('remaster_frame_generation', false)
    local aa = num('antialiasing', 0)
    local samples = 1
    if not fsr3 and not fg then samples = aa >= 4 and 4 or aa >= 2 and 2 or 1 end  -- (LookSettings::SceneSamples)
    local shadow = num('shadow_quality', 1)
    local rays = on('remaster_ray_tracing', false)
    if rawget(_G, 'moho64ui_RayTracingSupported') and moho64ui_RayTracingSupported() == false then rays = false end
    local frame = GetFrame(0)
    local width, height = frame and frame.Width() or 1920, frame and frame.Height() or 1080
    if rawget(_G, 'moho64ui_WindowPixels') then width, height = moho64ui_WindowPixels(0) end  -- (a larger interface has a smaller frame)
    return {
        width = width, height = height,
        upscale = num('remaster_upscale', 1), temporalUpscale = fsr3, frameGeneration = fg, samples = samples,
        textureDetail = num('texture_level', 1), rayTracing = rays,
        shadowSize = shadow <= 0 and 0 or shadow == 1 and 1024 or shadow == 2 and 2048 or 4096,  -- (game_session.cpp's)
        softShadows = on('remaster_soft_shadows', true), atmosphere = on('remaster_atmosphere', true),
        groundDetail = on('remaster_ground_detail', true), weatherEffects = on('remaster_weather_effects', true),
        -- (a part of its own since the renderer's d2356337, its request 104)
        realOcean = on('remaster_real_ocean', on('remaster_weather_effects', true)),
        surround = true,  -- (the land round the map: on by default where a map has one; counted, the largest case)
        -- (Texture Streaming: the renderer's side, 512 on, 0 off; its request 101: the units' textures, their finest models and what is
        -- made ahead move)
        textureStreaming = on('remaster_texture_streaming', true) and 512 or 0,
        -- (Snow Bake: its map-wide texture, counted by the host at 32 MB while on: ui/user/card_memory.cpp)
        snowBake = on('remaster_snow_bake', true),
        -- (Deeper Clouds in the renderer's own numbers: 0 off, 1 full, 2 light; Light of Fires and Shots: its request 104)
        deepClouds = ({ [0] = 0, [1] = 2, [2] = 1 })[num('remaster_deep_clouds', 2)] or 1,
        effectsLight = on('remaster_effects_light', true),
        gameSize = kGameSize,
    }
end

-- The settings that give memory back, each one step lower than chosen (the option's next value toward less),
-- as the estimate's own differences. The steps: the option's values in its list's order, the next one that costs less.
local kLowerable = { 'texture_level', 'remaster_ray_tracing', 'shadow_quality', 'antialiasing', 'remaster_upscale',
    'remaster_frame_generation', 'remaster_atmosphere', 'remaster_weather_effects', 'remaster_real_ocean', 'remaster_ground_detail',
    'remaster_soft_shadows', 'remaster_texture_streaming' }

local function Copy(t)
    local c = {}
    for k, v in t or {} do c[k] = v end
    return c
end

local function ItemOf(key)
    local ok, item = pcall(function() return import('/lua/options/optionslogic.lua').FindOptionItem(key) end)
    return ok and item or nil
end

-- {key, title, valueText, savesMB} for each option that gives back over 50 MB, the most first
-- What a game NEEDS of an estimate: its total without the part "made_ahead" (the renderer's rule, read by its Fable
-- lead 2026-11-17, render world.cpp: what the armies may build is made ahead only while the memory in use plus 1 GB is
-- under 85 % of the budget, so it fills free room and never takes a card over; counted in, a 4 GB card with Medium
-- textures read 5.3 GB and warned, while the game needs 2.9 GB there and fits). The part's id is the renderer's, kept
-- stable for this.
function Needed(e)
    local ahead = 0
    for _, p in e.parts or {} do
        if p.id == 'made_ahead' then ahead = ahead + p.mb end
    end
    return e.total - ahead, ahead
end

-- (`total`: what the settings as chosen need, Needed's)
function Advice(set, total)
    local out = {}
    for _, key in kLowerable do
        local item = ItemOf(key)
        local states = item and item.custom and item.custom.states
        if states and set[key] ~= nil then
            local best = nil
            for _, s in states do
                if s.key ~= set[key] then
                    local trial = Copy(set)
                    trial[key] = s.key
                    local e = moho64ui_CardMemoryEstimate(Choice(trial))
                    local saves = total - Needed(e)
                    if saves > 50 and (not best or saves < best.saves) then  -- (the smallest step that gives back: "one step lower")
                        best = { key = key, title = LOC(item.title or key), value = LOC(s.text or tostring(s.key)), saves = saves }
                    end
                end
            end
            if best then table.insert(out, best) end
        end
    end
    table.sort(out, function(a, b) return a.saves > b.saves end)
    return out
end

-- THE RECOMMENDATION (Chris, 2026-11-17: "it should recommend settings and if users want to use it but max is
-- default"): what the renderer suggests for this card (moho64ui_SuggestedPreset: the Remastered Preset, Texture Detail
-- and Shadow Fidelity, by the card's memory and ray tracing alone), set against what the dialog has chosen. Nothing
-- is set by itself, at a first start or ever: where the choice differs the strip says what is recommended and a
-- button puts those three into the dialog, as picking them there would; the player still presses Apply or OK.
local kRecommended = { 'remaster_preset', 'texture_level', 'shadow_quality' }

-- [builtin] The game runs on graphics built into the processor (moho64ui_CardKind 2; 3: on the processor itself).
local function BuiltIn()
    local kind = rawget(_G, 'moho64ui_CardKind') and moho64ui_CardKind()
    return kind == 2 or kind == 3
end

-- The renderer's suggestion for the dialog's choice, nil without one; its `card_ms_now` for the preset `preset`. [builtin] On
-- built-in graphics it is Low until the card's speed is known: an earlier start's result is given back first, as the first
-- start's advice does (/moho64ui/lua/firstadvice.lua). On the processor itself (3) the renderer goes by the memory: Low here.
local function Suggested(set, preset)
    if not rawget(_G, 'moho64ui_SuggestedPreset') then return nil end
    -- (Texture Streaming as the dialog has it: the renderer's request 102, the need with or without it)
    local streaming = Choice(set).textureStreaming
    local s = moho64ui_SuggestedPreset(preset, streaming)
    if not s or not BuiltIn() or (s.card_ms or -1) > 0 then return s end
    local kept = GetPreference(import('/moho64ui/lua/firstadvice.lua').kSpeedKey)
    if type(kept) == 'string' and kept ~= "" and rawget(_G, 'moho64ui_SetSpeedTest') and moho64ui_SpeedTestText() == "" and moho64ui_SetSpeedTest(kept) then
        s = moho64ui_SuggestedPreset(preset, streaming) or s
        if (s.card_ms or -1) > 0 then return s end
    end
    s.preset, s.texture_level, s.shadow_quality = math.min(s.preset, 1), math.max(s.texture_level, 1), math.min(s.shadow_quality, 1)
    return s
end

-- [builtin] The line for a preset above Low chosen on built-in graphics, nil where there is nothing to say: also for Custom,
-- and where by its measured speed the card draws the preset at about 60 frames a second (the renderer's "near enough", 16.7 x
-- 1.15). It only says so; the choice stays the player's.
function SlowPreset(set)
    local preset = (set or {}).remaster_preset
    if not BuiltIn() or type(preset) ~= 'number' or preset < 2 or preset > 4 then return nil end
    -- (without ray tracing Ultra is High's picture)
    if preset == 4 and rawget(_G, 'moho64ui_RayTracingSupported') and moho64ui_RayTracingSupported() == false then preset = 3 end
    local s = Suggested(set, preset)
    local ms = s and s.card_ms_now or -1
    if ms > 0 and ms <= 16.7 * 1.15 then return nil end
    return LOC("The graphics of this PC are built into its processor: with a Remastered Preset above Low the picture can become very slow.")
end

-- nil without a suggestion; else { want = {key = value}, differs, text = "Remastered Preset High, ...", reason }
function Recommendation(set)
    local s = Suggested(set)
    if not s then return nil end
    local want = { remaster_preset = s.preset, texture_level = s.texture_level, shadow_quality = s.shadow_quality }
    local names, differs = {}, false
    -- (without ray tracing Ultra is High: the two presets differ only in it, and the preset's values turn it off where the
    -- card has none; the renderer then advises High. A player on Ultra there is not told to "change" to the same picture)
    local noRays = rawget(_G, 'moho64ui_RayTracingSupported') and moho64ui_RayTracingSupported() == false
    for _, key in kRecommended do
        local item = ItemOf(key)
        local value = tostring(want[key])
        for _, st in (item and item.custom and item.custom.states) or {} do
            if st.key == want[key] then value = LOC(st.text or value) end
        end
        table.insert(names, LOC((item and item.title) or key) .. " " .. value)
        local now = (set or {})[key]
        local same = now == want[key] or (key == 'remaster_preset' and noRays and now == 4 and want[key] == 3)
        if not same then differs = true end
    end
    return { want = want, differs = differs, text = table.concat(names, ", "), reason = s.reason }
end

-- The three put into the dialog's working set `set`. A setting whose control is on the tab shown goes the dialog's own
-- way (optionslogic.SetValue: the control shows it, and the preset's control sets its looks); one on another tab has
-- no control now (the dialog makes a tab's controls when it is shown), so its value is written into the working set,
-- the preset's with the looks its level sets, as its control would.
function UseRecommended(set, want)
    if not set or not want then return end
    local logic = import('/lua/options/optionslogic.lua')
    local preset = ItemOf('remaster_preset')
    if preset and preset.control and not IsDestroyed(preset.control) then
        logic.SetValue('remaster_preset', want.remaster_preset)
    else
        local values = import('/lua/options/options.lua').RemasterPresetValues(want.remaster_preset)
        for key, value in values or {} do set[key] = value end
    end
    set.remaster_preset = want.remaster_preset
    for _, key in { 'texture_level', 'shadow_quality' } do
        set[key] = want[key]
        logic.SetValue(key, want[key], true)
    end
end

local function GB(mb) return string.format("%.1f GB", mb / 1024) end

-- The lines for an estimate and the card's memory now (`now` nil: no card known). The first line holds what the game
-- needs against THE CARD'S OWN memory, a figure that stands still (the Fable lead's check, 2026-11-17, with the
-- renderer: the first version showed the system's budget for the program, which falls and rises as other programs
-- use the card: 3.9 GB alone, 1.8 GB beside a second game, on the same card). Over the card: the warning and the
-- settings that give the most back. Under the card but over what the system gives the program right now: one line
-- that says so (other programs hold the rest), no advice to lower a setting.
function Lines(e, now, advice)
    local lines = {}
    local needed, ahead = Needed(e)
    local card = now and now.total or nil
    local budget = now and now.budget and now.budget > 0 and now.budget < now.total and now.budget or card
    local about = GB(needed) .. (e.margin > 0 and string.format(" (+/- %.1f)", e.margin / 1024) or "")
    local head = card and string.format(LOC("Graphics memory, estimated for a large late game: about %s of the card's %s"), about, GB(card))
        or string.format(LOC("Graphics memory, estimated for a large late game: about %s"), about)
    local over = card ~= nil and needed > card
    table.insert(lines, { text = head, over = over })
    local parts, unmeasured = {}, {}
    for _, p in e.parts or {} do
        if p.mb > 0 and p.id ~= 'made_ahead' then table.insert(parts, p) end
        if p.mb <= 0 and not p.measured then table.insert(unmeasured, LOC(p.name)) end
    end
    table.sort(parts, function(a, b) return a.mb > b.mb end)
    local largest = {}
    for i = 1, math.min(4, table.getn(parts)) do table.insert(largest, LOC(parts[i].name) .. " " .. GB(parts[i].mb)) end
    if table.getn(largest) > 0 then table.insert(lines, { text = string.format(LOC("Largest: %s"), table.concat(largest, ", ")), spare = true }) end
    if ahead > 0 then
        table.insert(lines, { text = string.format(LOC("Plus up to %s made ahead while there is room (never over the card)."), GB(ahead)), dim = true, spare = true })
    end
    if table.getn(unmeasured) > 0 then
        table.insert(lines, { text = string.format(LOC("Not counted yet (not free): %s"), table.concat(unmeasured, ", ")), dim = true, spare = true })
    end
    if over then
        local tips = {}
        for i = 1, math.min(3, table.getn(advice or {})) do
            local a = advice[i]
            table.insert(tips, LOC(a.title) .. " " .. LOC(a.value) .. " (" .. GB(a.saves) .. ")")
        end
        local text = string.format(LOC("Over the card's memory by %s."), GB(needed - card))
        if table.getn(tips) > 0 then text = text .. " " .. string.format(LOC("Gives the most back: %s"), table.concat(tips, ", ")) end
        table.insert(lines, { text = text, over = true })
    elseif budget and needed > budget then
        table.insert(lines, { text = string.format(LOC("It fits the card, but the system gives the game only %s of it right now: other programs hold the rest. Close them before a large game."), GB(budget)), over = true })
    end
    return lines, card, needed
end

-- The panel under `dialog`; `tabNow()` gives the tab button shown, `setNow()` the dialog's working set. Shown on the
-- Video and Remastered tabs only.
function Attach(dialog, tabNow, setNow)
    if not rawget(_G, 'moho64ui_CardMemoryEstimate') or not dialog or IsDestroyed(dialog) then return false end
    local O = import('/lua/options/options.lua')
    local panel = Bitmap(dialog)
    panel:SetSolidColor('E0101418')
    panel.Depth:Set(function() return dialog.Depth() + 50 end)
    LayoutHelpers.SetWidth(panel, kWidth)
    -- centred under the dialog (Chris, 2026-11-14: "center it with the menu so it flows with it"). Only the top is
    -- set from the dialog's bottom: the layout helpers' Below also pins the left edge, which undid the centring.
    panel.Top:Set(function() return dialog.Bottom() + LayoutHelpers.ScaleNumber(4) end)
    LayoutHelpers.AtHorizontalCenterIn(panel, dialog)
    panel:DisableHitTest()
    local texts = {}
    for i = 1, kRows do
        local t = UIUtil.CreateText(panel, "", 13, UIUtil.bodyFont)
        t:DisableHitTest()
        if i == 1 then LayoutHelpers.AtLeftTopIn(t, panel, 10, 6) else LayoutHelpers.Below(t, texts[i - 1], 2) end
        t.Right:Set(function() return panel.Right() - LayoutHelpers.ScaleNumber(10) end)
        t:SetClipToWidth(true)
        texts[i] = t
    end
    -- the bar under the first line: its trough, the estimate's share of the budget, a mark at the budget's end
    local trough = Bitmap(panel)
    trough:SetSolidColor('FF303840')
    trough:DisableHitTest()
    LayoutHelpers.SetHeight(trough, 6)
    local fill = Bitmap(trough)
    fill:DisableHitTest()
    LayoutHelpers.SetHeight(fill, 6)
    -- a whole layout from the start (Chris's log 2026-12-18: opened by a click, the dialog was drawn once before the
    -- watcher's first Lay below, and the trough's Left and Top, never set yet, were the controls' circular defaults:
    -- two LazyVar warnings per opening). Lay sets them again with the lines; the panel stays hidden until then.
    LayoutHelpers.Below(trough, texts[1], 3)
    trough.Left:Set(function() return panel.Left() + LayoutHelpers.ScaleNumber(10) end)
    trough.Right:Set(function() return panel.Right() - LayoutHelpers.ScaleNumber(10) end)
    fill.Left:Set(trough.Left)
    fill.Top:Set(trough.Top)
    fill.Width:Set(0)
    panel.Height:Set(function() return trough.Bottom() - panel.Top() + LayoutHelpers.ScaleNumber(6) end)
    -- the recommendation's button, under the last line when the dialog's choice is not the recommended one
    local use = Bitmap(panel)
    use:SetSolidColor('FF244A68')
    local useLabel = UIUtil.CreateText(use, "Use recommended", 13, UIUtil.bodyFont)
    useLabel:SetColor('FFE8F0F8')
    useLabel:DisableHitTest()
    LayoutHelpers.AtCenterIn(useLabel, use)
    use.Width:Set(function() return useLabel.Width() + LayoutHelpers.ScaleNumber(20) end)
    use.Height:Set(function() return useLabel.Height() + LayoutHelpers.ScaleNumber(8) end)
    use.Left:Set(function() return panel.Left() + LayoutHelpers.ScaleNumber(10) end)
    use.Depth:Set(function() return panel.Depth() + 2 end)
    use:Hide()
    panel:Hide()  -- (the watcher shows it, laid out, on the Video and Remastered tabs)
    State = { panel = panel, lines = {}, estimate = false, now = false, advice = {}, hidden = true, needed = 0, card = false,
              recommendation = false, use = use, trough = trough, fill = fill, texts = texts }  -- (trough, fill, texts: for the tests)
    local mine = State
    local shown = ""
    use.HandleEvent = function(self, event)
        if event.Type == 'MouseEnter' then self:SetSolidColor('FF34668C') end
        if event.Type == 'MouseExit' then self:SetSolidColor('FF244A68') end
        if event.Type == 'ButtonPress' and mine.recommendation and mine.recommendation.differs then
            UseRecommended(setNow and setNow(), mine.recommendation.want)
            LOG("FA Remastered: the recommended settings were put into the Options dialog (" .. mine.recommendation.text .. ")")
            shown = ""  -- (the lines are made anew at the next look)
        end
        return true
    end
    local function Lay(lines, share, over, withUse)
        -- each line wrapped to the panel's width (a long one goes on over two or three rows, never cut off)
        local rows, first = {}, 0  -- (first: how many rows the first line takes, more than one in a language of longer words)
        local width = panel.Width() - LayoutHelpers.ScaleNumber(20)
        local wraps, count = {}, 0
        for i, l in lines do
            wraps[i] = import('/lua/maui/text.lua').WrapText(l.text, width, function(t) return texts[1]:GetStringAdvance(t) end)
            count = count + table.getn(wraps[i])
        end
        -- (more rows than fit under the dialog: the `spare` lines go, the last first, so that a warning, the recommendation and
        -- its button stay on the screen; on 768 lines the dialog leaves room for the warning alone)
        local room = panel:GetRootFrame().Bottom() - texts[1].Top() - LayoutHelpers.ScaleNumber(16) - (withUse and use.Height() + LayoutHelpers.ScaleNumber(8) or 0)
        local fit = math.min(kRows, math.floor(room / (texts[1].Height() + LayoutHelpers.ScaleNumber(2))))
        for i = table.getn(lines), 1, -1 do
            if count > fit and lines[i].spare then
                count = count - table.getn(wraps[i])
                wraps[i] = {}
            end
        end
        for i, l in lines do
            for _, w in wraps[i] do
                if table.getn(rows) < kRows then table.insert(rows, { text = w, over = l.over, dim = l.dim }) end
            end
            if first == 0 then first = math.max(1, table.getn(rows)) end
        end
        local n = table.getn(rows)
        for i = 1, kRows do
            local l = rows[i]
            texts[i]:SetText(l and l.text or "")
            texts[i]:SetColor(l and (l.over and 'FFE8A048' or l.dim and 'FF8C949C' or 'FFD0D8E0') or 'FFD0D8E0')
        end
        -- (the bar sits under the first line; the other lines under the bar. In this order no two hang on each other)
        first = math.max(1, first)
        LayoutHelpers.Below(trough, texts[1], 3)
        for i = 2, kRows do
            if i == first + 1 then LayoutHelpers.Below(texts[i], trough, 3) else LayoutHelpers.Below(texts[i], texts[i - 1], 2) end
        end
        LayoutHelpers.Below(trough, texts[first], 3)
        trough.Left:Set(function() return panel.Left() + LayoutHelpers.ScaleNumber(10) end)
        trough.Right:Set(function() return panel.Right() - LayoutHelpers.ScaleNumber(10) end)
        fill.Left:Set(trough.Left)
        fill.Top:Set(trough.Top)
        local w = math.max(0, math.min(1, share or 0))
        fill.Width:Set(function() return (trough.Right() - trough.Left()) * w end)
        fill:SetSolidColor(over and 'FFC86428' or 'FF4C9CD8')
        local last = texts[math.max(1, n)]
        if withUse then
            use.Top:Set(function() return last.Bottom() + LayoutHelpers.ScaleNumber(5) end)
            if use:IsHidden() then use:Show() end
            panel.Height:Set(function() return use.Bottom() - panel.Top() + LayoutHelpers.ScaleNumber(7) end)
        else
            if not use:IsHidden() then use:Hide() end
            panel.Height:Set(function() return last.Bottom() - panel.Top() + LayoutHelpers.ScaleNumber(6) end)
        end
    end
    ForkThread(function()
        while State == mine and not IsDestroyed(panel) and not IsDestroyed(dialog) do
            local tab = tabNow and tabNow()
            local onTab = tab and (tab.tabData == O.options.video or tab.tabData == O.options.remaster)
            if not onTab then
                if not panel:IsHidden() then panel:Hide() end  -- (its button with it: a hidden parent's child)
                mine.hidden = true
                shown = ""  -- (shown again: laid out anew, the button's own showing with it)
            else
                if panel:IsHidden() then panel:Show() end
                mine.hidden = false
                local set = (setNow and setNow()) or {}
                local e = moho64ui_CardMemoryEstimate(Choice(set))
                local now = moho64ui_CardMemoryNow()
                local needed = Needed(e)
                local card = now and now.total or nil
                local advice = (card and needed > card) and Advice(set, needed) or {}
                local lines = Lines(e, now, advice)
                local slow = SlowPreset(set)
                if slow then table.insert(lines, 2, { text = slow, over = true }) end
                local rec = Recommendation(set)
                local offer = rec ~= nil and rec.differs
                if offer then table.insert(lines, { text = string.format(LOC("Recommended for this card: %s."), rec.text), dim = true }) end
                local key = (offer and "use|" or "")
                for _, l in lines do key = key .. l.text .. "|" end
                if key ~= shown then
                    shown = key
                    if rec and not (mine.recommendation and mine.recommendation.reason == rec.reason) then
                        LOG("FA Remastered: recommended for this card: " .. rec.text .. " (" .. tostring(rec.reason) .. ")")
                    end
                    mine.estimate, mine.now, mine.advice, mine.lines, mine.needed, mine.card = e, now, advice, {}, needed, card
                    mine.recommendation = rec or false
                    for _, l in lines do table.insert(mine.lines, l.text) end
                    Lay(lines, card and needed / card or 0, card ~= nil and needed > card, offer)
                end
            end
            WaitFrames(15)  -- (frames, not seconds: in a game the interface's seconds are the game's, which stand while it is paused)
        end
    end)
    return true
end
