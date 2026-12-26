-- The Options' graphics-memory strip (ours; /moho64ui/lua/memory_strip.lua, ui/user/card_memory.cpp; Chris's wish of
-- 2026-11-14, ui/REQUESTS.md 57). In a game whose pictures imitate a smaller card (MOHO64UI_CARD_IMITATION=<MB>, given
-- again as "-- /stripcase <MB>" so that the test knows it): the strip shows under the Options dialog on the Video and
-- Remastered tabs and not on the others; its first line has the estimate and the card's memory; it follows a change
-- made in the dialog before Apply (Texture Detail through the dialog's own control); a part not counted yet is never
-- shown as free; at 4096 MB with the settings high the strip says the card is too small and names the settings that
-- give the most back, each one a real saving. The runner: the lab's suite/memory_strip.sh (8192 and 4096).
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local card = tonumber((GetCommandLineArg("/stripcase", 1) or {})[1] or "") or 8192
local O = import('/lua/options/options.lua')
local Dialog = import('/lua/ui/dialogs/options.lua')
local optionslogic = import('/lua/options/optionslogic.lua')
local strip = import('/moho64ui/lua/memory_strip.lua')
local function Button(buttons, key)
    for _, b in buttons do if b.tabData == O.options[key] then return b end end
end
local function Item(key) return optionslogic.FindOptionItem(key) end
local function Choose(key, value)  -- a drop-down chosen as a click chooses it
    local combo = Item(key).control
    for index, k in combo.keyMap do
        if k == value then
            combo:SetItem(index)
            combo:OnClick(index, nil)
            return true
        end
    end
    return false
end
local function Wait(n) for i = 1, n do WaitFrames(1) end end
ForkThread(function()
    WaitSeconds(3)
    check("the host's estimate is there", moho64ui_CardMemoryEstimate ~= nil, true)
    local now = moho64ui_CardMemoryNow()
    check("the card's memory is the imitated card's", now and math.floor(now.total + 0.5), card)
    LOG("TEST note the card now: total " .. tostring(now and now.total) .. " MB, budget " .. tostring(now and now.budget) .. " MB, used " .. tostring(now and now.used) .. " MB")

    Dialog.CreateDialog(GetFrame(0))
    local buttons = Dialog.RemasterOptionsTabButtons(GetFrame(0))
    local dialog = buttons[1] and buttons[1]:GetParent()
    -- laid out whole from the start, before the strip's watcher first runs (Chris's log 2026-12-18: drawn once before
    -- it, the trough's Left and Top were the controls' circular defaults: LazyVar warnings at each opening)
    local whole = true
    for _, name in { 'panel', 'trough', 'fill' } do
        local c = strip.State[name]
        for _, edge in { 'Left', 'Right', 'Top', 'Bottom', 'Width', 'Height' } do
            local ok, v = pcall(function() return c[edge]() end)
            if not ok or type(v) ~= 'number' then
                whole = false
                LOG("TEST note the strip's " .. name .. "." .. edge .. " before its first look: " .. tostring(v))
            end
        end
    end
    check("the strip's panel, trough and fill have a whole layout before its first look", whole, true)
    check("and it stays hidden until then", strip.State.panel:IsHidden(), true)
    Button(buttons, 'video'):OnClick()
    Wait(40)
    local S = strip.State
    check("the strip is made with the dialog", S.panel ~= false and not IsDestroyed(S.panel), true)
    check("and shown on the Video tab", S.hidden, false)
    local first = S.lines[1] or ""
    LOG("TEST note the strip: " .. table.concat(S.lines, " / "))
    check("its first line: the estimate", string.find(first, "Graphics memory, estimated for a large late game: about ", 1, true) == 1, true)
    check("and the card's own memory, a figure that stands still", string.find(first, string.format(" of the card's %.1f GB", card / 1024), 1, true) ~= nil, true)
    -- what the armies may build is made ahead only while there is room: kept out of the sum, said on a line of its own
    local needed, ahead = strip.Needed(S.estimate)
    LOG(string.format("TEST note needed %.0f MB, made ahead %.0f MB, the estimate's total %.0f MB", needed, ahead, S.estimate.total))
    check("the first line's number is what the game needs (the total without what is made ahead)", string.find(first, string.format("about %.1f GB", needed / 1024), 1, true) ~= nil and ahead > 0, true)
    local said = false
    for _, l in S.lines do
        if string.find(l, "made ahead while there is room", 1, true) then said = true end
    end
    check("and what is made ahead has its own line", said, true)
    -- (the bar right under the first line, however many rows that takes, and the next line under the bar)
    local rows, bar = 0, S.trough.Top()
    for _, t in S.texts do if t.Bottom() <= bar and t:GetText() ~= "" then rows = rows + 1 end end
    check("the first line is one row, the bar under it, the next line under the bar", rows .. " " .. tostring(S.texts[2].Top() >= S.trough.Bottom()), "1 true")
    check("the strip lies under the dialog", S.panel.Top() >= dialog.Bottom(), true)
    -- centred with the dialog (Chris, 2026-11-14): the two centres within a pixel
    check("and centred with it", math.abs((S.panel.Left() + S.panel.Right()) - (dialog.Left() + dialog.Right())) <= 2, true)
    -- a part not counted yet is never shown as free: every part with 0 and measured false is named as not counted
    local unmeasured = 0
    for _, p in S.estimate.parts do
        if p.mb <= 0 and not p.measured then unmeasured = unmeasured + 1 end
    end
    local said = false
    for _, l in S.lines do
        if string.find(l, "Not counted yet (not free): ", 1, true) == 1 then said = true end
    end
    check("the parts not counted yet are named as such where there are any", said, unmeasured > 0)
    -- Snow Bake's map-wide texture (2026-12-18): counted while on (32 MB, the host's), nothing off; the total follows
    local function SnowPart(e)
        for _, p in e.parts do if p.id == 'snow_bake' then return p.mb end end
        return nil
    end
    local snowOn = moho64ui_CardMemoryEstimate(strip.Choice({ remaster_snow_bake = 1 }))
    local snowOff = moho64ui_CardMemoryEstimate(strip.Choice({ remaster_snow_bake = 0 }))
    check("Snow Bake on: its part counted (32 MB)", SnowPart(snowOn), 32)
    check("off: the part there at 0", SnowPart(snowOff), 0)
    check("and the total 32 MB less", math.abs((snowOn.total - snowOff.total) - 32) < 0.01, true)

    -- Light of Fires and Shots and Deeper Clouds (the renderer's request 104): the choice reaches its estimate
    local function Part(id, set)
        for _, p in moho64ui_CardMemoryEstimate(strip.Choice(set)).parts do if p.id == id then return p.mb end end
        return nil
    end
    check("Light of Fires and Shots: counted while on, nothing off", tostring((Part('effects_light', { remaster_effects_light = 1 }) or 0) > 0) ..
        " " .. tostring(Part('effects_light', { remaster_effects_light = 0 })), "true 0")
    local full, light, off = Part('atmosphere', { remaster_deep_clouds = 2 }), Part('atmosphere', { remaster_deep_clouds = 1 }), Part('atmosphere', { remaster_deep_clouds = 0 })
    check("Deeper Clouds: Full needs more than Light, Light more than Off", full > light and light > off, true)

    -- the Real Ocean and Weather Effects each a part of their own; the surf goes with whichever is on
    local function Sea(ocean, weather, detail)
        local set = { remaster_real_ocean = ocean, remaster_weather_effects = weather, texture_level = detail or 0 }
        return Part('real_ocean', set) or -1, Part('weather_effects', set) or -1
    end
    local oceanBoth, weatherBoth = Sea(1, 1)
    local oceanOnly, weatherNone = Sea(1, 0)
    local oceanNone, weatherOnly = Sea(0, 1)
    local oceanOff, weatherOff = Sea(0, 0)
    LOG(string.format("TEST note: ocean and weather in MB: both %.0f %.0f, ocean alone %.0f, weather alone %.0f", oceanBoth, weatherBoth, oceanOnly, weatherOnly))
    check("both on: each has its part", oceanBoth > 0 and weatherBoth > oceanBoth, true)
    check("the ocean off: nothing of it, the weather's stays", oceanNone .. " " .. tostring(weatherOnly == weatherBoth), "0 true")
    check("the weather off: nothing of it, the ocean has the surf too", weatherNone .. " " .. tostring(oceanOnly > oceanBoth), "0 true")
    check("both off: nothing", oceanOff .. " " .. weatherOff, "0 0")

    -- a change in the dialog, before Apply: Texture Detail High -> Low lowers the estimate
    Choose('texture_level', 0)
    Wait(40)
    local high = S.estimate.total
    Choose('texture_level', 2)
    Wait(40)
    local low = S.estimate.total
    LOG(string.format("TEST note Texture Detail High %.0f MB, Low %.0f MB", high, low))
    check("Texture Detail Low in the dialog lowers the estimate at once", low < high - 100, true)
    check("and nothing is applied: the profile keeps its value", optionslogic.GetCurrent().texture_level ~= 2 or high == low, true)

    -- THE RECOMMENDATION (Chris, 2026-11-17: recommended, never set by itself; max stays the default): on this
    -- imitated card without ray tracing the renderer suggests less than the defaults, so the strip says so and shows
    -- its button; nothing is changed until the button is pressed, and then only in the dialog (not applied)
    local rec = S.recommendation
    LOG("TEST note recommended: " .. tostring(rec and rec.text) .. " | " .. tostring(rec and rec.reason))
    check("the renderer's suggestion is there", rec ~= false and rec ~= nil, true)
    -- (the renderer's request 102, 2026-12-18: the advice by the late game's need without what is made ahead, with Texture
    -- Streaming on by default: 4 GB High with Medium textures; 8 GB High with full textures, the defaults' picture: the
    -- imitated card has no ray tracing, so Ultra is High there and the strip asks no change)
    check("the advice counts the streaming chosen", rec and string.find(rec.reason or "", "with texture streaming", 1, true) ~= nil, true)
    if rec and card > 4096 then
        Choose('texture_level', 0)
        Wait(40)
        check("at " .. card .. " MB High with full textures recommended (no ray tracing here)", rec.want.remaster_preset == 3 and rec.want.texture_level == 0, true)
        check("the defaults' Ultra is that picture without ray tracing: the strip asks no change, no button", S.recommendation.differs == false and S.use:IsHidden(), true)
    elseif rec then
        Choose('texture_level', 0)
        Wait(40)
        check("at " .. card .. " MB: High with Medium textures recommended", rec.want.remaster_preset == 3 and rec.want.texture_level == 1, true)
        check("the defaults are not what is recommended for this card: the strip says so", S.recommendation.differs, true)
        local line = false
        for _, l in S.lines do
            if string.find(l, "Recommended for this card: ", 1, true) == 1 then line = l end
        end
        check("in a line of its own", line ~= false, true)
        check("with the button shown", S.use:IsHidden(), false)
        check("and nothing set by itself: the profile's preset is still the default's (Ultra)", optionslogic.GetCurrent().remaster_preset, 4)
        -- a real click on the button (the mouse, as a player's)
        local x, y = (S.use.Left() + S.use.Right()) / 2, (S.use.Top() + S.use.Bottom()) / 2
        moho64ui_MouseMove(x, y)
        Wait(3)
        moho64ui_MouseButton("Left", true, x, y)
        moho64ui_MouseButton("Left", false, x, y)
        Wait(40)
        check("a click on it: the dialog's choice is the recommended one", S.recommendation.differs, false)
        check("the button and the line are gone", S.use:IsHidden(), true)
        check("Texture Detail's control shows the recommended value", Item('texture_level').control.keyMap[Item('texture_level').control:GetItem()], rec.want.texture_level)
        check("still nothing applied: the profile keeps Ultra until Apply", optionslogic.GetCurrent().remaster_preset, 4)
        Button(buttons, 'remaster'):OnClick()
        Wait(40)
        local preset = Item('remaster_preset').control
        check("the Remastered tab shows the recommended preset", preset and preset.keyMap[preset:GetItem()], rec.want.remaster_preset)
        Button(buttons, 'video'):OnClick()
        Wait(40)
    end

    -- the other tabs: no strip
    Button(buttons, 'gameplay'):OnClick()
    Wait(40)
    check("the Gameplay tab: no strip", S.hidden, true)
    Button(buttons, 'remaster'):OnClick()
    Wait(40)
    check("the Remastered tab: the strip again", S.hidden, false)

    -- Texture Streaming (2026-12-18, the renderer's request 101: only the units' textures and what is made ahead move;
    -- since 2026-12-25 the units' finest models too, at every texture setting): the estimate with it off is higher at High
    -- textures, and at Low by less than half as much
    local function Total(set) return moho64ui_CardMemoryEstimate(strip.Choice(set)).total end
    local hiOn, hiOff = Total({ texture_level = 0, remaster_texture_streaming = 1 }), Total({ texture_level = 0, remaster_texture_streaming = 0 })
    local loOn, loOff = Total({ texture_level = 2, remaster_texture_streaming = 1 }), Total({ texture_level = 2, remaster_texture_streaming = 0 })
    LOG(string.format("TEST note Texture Streaming: High %.0f MB on, %.0f MB off; Low %.0f on, %.0f off", hiOn, hiOff, loOn, loOff))
    check("High textures: streaming off needs more memory", hiOff > hiOn + 500, true)
    check("Low textures: more too, less than half as much as at High", loOff > loOn and loOff - loOn < (hiOff - hiOn) / 2, true)
    check("the setting unset counts as on (its default)", Total({ texture_level = 0 }), hiOn)
    local offSet = { texture_level = 0, remaster_texture_streaming = 0 }
    local named = false
    for _, a in strip.Advice(offSet, strip.Needed(moho64ui_CardMemoryEstimate(strip.Choice(offSet)))) do
        if a.key == 'remaster_texture_streaming' then named = a.saves end
    end
    LOG("TEST note with streaming off, turning it on gives back " .. tostring(named) .. " MB")
    check("streaming off: the advice names turning it on", named ~= false and named > 50, true)
    -- the row in the dialog: with High textures chosen (the Video tab), off raises what the strip shows, on lowers it
    Button(buttons, 'video'):OnClick()
    Wait(40)
    Choose('texture_level', 0)
    Wait(40)
    Button(buttons, 'remaster'):OnClick()
    Wait(40)
    Choose('remaster_texture_streaming', 0)
    Wait(40)
    local shownOff = S.estimate.total
    Choose('remaster_texture_streaming', 1)
    Wait(40)
    local shownOn = S.estimate.total
    LOG(string.format("TEST note the strip at High textures: streaming off %.0f MB, on %.0f MB", shownOff, shownOn))
    check("the strip follows the row: streaming off shows more", shownOff > shownOn + 500, true)

    if card <= 4096 then
        -- (streaming off for this card's cases: on, High textures fit a 4 GB card, 3.2 GB needed: the renderer's 101)
        Choose('remaster_texture_streaming', 0)
        Wait(40)
        -- Low textures on a 4 GB card: the game fits (the renderer's figures of 2026-12-25: 3.2 GB needed at 1440p, though the
        -- total with what is made ahead is over the card; Medium needs 4.7 without streaming): no warning
        Button(buttons, 'video'):OnClick()
        Choose('texture_level', 2)
        Wait(40)
        local warned = false
        for _, l in S.lines do
            if string.find(l, "Over the card's memory by ", 1, true) == 1 then warned = true end
        end
        LOG(string.format("TEST note Low textures at %d MB: needed %.0f MB, the total %.0f MB", card, S.needed, S.estimate.total))
        check("Low textures on this card: no warning though the total with what is made ahead is over the card", warned == false and S.needed < card and S.estimate.total > card, true)
        -- the settings high: over the card, and the advice
        Choose('texture_level', 0)
        Wait(40)
        local over = false
        for _, l in S.lines do
            if string.find(l, "Over the card's memory by ", 1, true) == 1 then over = l end
        end
        LOG("TEST note over: " .. tostring(over))
        check("at " .. card .. " MB with Texture Detail High the strip says the card is too small", over ~= false, true)
        check("and names settings that give memory back", table.getn(S.advice) > 0, true)
        local real = true
        for _, a in S.advice do
            if not (a.saves > 50) then real = false end
        end
        check("each a real saving, the most first", real and (table.getn(S.advice) < 2 or S.advice[1].saves >= S.advice[2].saves), true)
        check("Texture Detail among them", S.advice[1] and (S.advice[1].key == 'texture_level' or (S.advice[2] and S.advice[2].key == 'texture_level')), true)
        local streams = false
        for _, a in S.advice do
            if a.key == 'remaster_texture_streaming' then streams = true end
        end
        check("and Texture Streaming on among them", streams, true)
    end

    -- Cancel: the dialog and the strip go, no setting changed
    local cancel = false
    dialog:ApplyFunction(function(control)
        if not cancel and control.label and control.label.GetText and control.label:GetText() == LOC("<LOC _Cancel>") and control.OnClick then cancel = control end
    end)
    if cancel then cancel:OnClick() end
    Wait(10)
    check("Cancel: the strip goes with the dialog", IsDestroyed(S.panel), true)
    LOG("TEST done: " .. failed .. " failed")
end)
