-- The unit inspector (ours; the debugger's step B, planned with Chris on 2026-11-28: "lab only first"; for him and the
-- lab, a debug key and a plain look, not a player's panel): what the simulation knows of the first selected unit, as
-- the engine writes it (sim/describe.h DescribeUnitText, through moho64ui_DescribeUnit: identity and states, its
-- orders, its tasks, its movement and why it stands, each weapon's target and gate, its economy and its army's,
-- its intel). A panel at the screen's left, followed every few frames while it is open; never a wait for a beat (while
-- one runs on its own thread the host gives the description that thread made after the last beat). Redrawn when the
-- text changes (a paused game's new orders too). It only reads: the game plays the same with it open. Not in a
-- network game (the host refuses: it would show what the fog of war hides). Ctrl-Alt-I (the key action remaster_inspector) or the
-- console's UI_Lua import("/moho64ui/lua/inspector.lua").Toggle() opens and closes it.
local LayoutHelpers = import('/lua/maui/layouthelpers.lua')
local Bitmap = import('/lua/maui/bitmap.lua').Bitmap
local UIUtil = import('/lua/ui/uiutil.lua')

-- For the tests: the panel, the unit shown, the tick its text is of, the lines shown, the host's last "why", the rows
-- the panel has.
State = { panel = false, id = false, tick = false, lines = {}, why = false, rows = 0 }

local kRows = 56       -- (the text's rows at most, fewer where the screen is lower; a cut is said on the last)
local kWrap = 104      -- (characters a row: a longer line goes on, indented, on the next)
local kEvery = 3       -- (frames between looks)
local kFont = "Courier New"  -- (the engine's text lines up its columns with spaces)

-- The engine's text as rows: each line cut at kWrap characters, its rest on rows indented under it.
function Rows(text)
    local rows = {}
    for line in string.gfind((text or "") .. "\n", "([^\n]*)\n") do
        local indent = string.find(line, "[^ ]") or 1
        local pad = string.rep(" ", math.min(indent - 1, 12) + 4)
        local first = true
        while string.len(line) > kWrap do
            -- (at the last space before the width, where there is one past the indent)
            local cut = kWrap
            for i = kWrap, indent + 8, -1 do
                if string.sub(line, i, i) == " " then cut = i break end
            end
            table.insert(rows, string.sub(line, 1, cut))
            line = pad .. string.gsub(string.sub(line, cut + 1), "^ +", "")
            first = false
        end
        if line ~= "" or not first then table.insert(rows, line) end
    end
    return rows
end

-- The unit to show: the first selected (by the lowest id, so that the same unit stays while the selection's order
-- changes); false without one.
local function Chosen()
    local units = GetSelectedUnits()
    local best = false
    for _, u in units or {} do
        local id = tonumber(u:GetEntityId())
        if id and (not best or id < best) then best = id end
    end
    return best
end

local function Hex(id) return string.format("0x%x", id) end

-- (`key`: what is shown; the same again draws nothing)
local function Show(texts, rows, key)
    if key and key == State.shown then return end
    State.shown = key
    local n, m = table.getn(rows), table.getn(texts)
    for i = 1, m do
        local text = rows[i] or ""
        if i == m and n > m then text = "... " .. (n - m + 1) .. " more rows" end
        texts[i]:SetText(text)
    end
    State.lines = rows
end

function Open()
    if State.panel and not IsDestroyed(State.panel) then return true end
    if not rawget(_G, 'moho64ui_DescribeUnit') or not rawget(_G, 'GetSelectedUnits') then return false end  -- (a game's only)
    local panel = Bitmap(GetFrame(0))
    panel:SetSolidColor('D0080C10')
    panel.Depth:Set(GetFrame(0):GetTopmostDepth() + 1)
    LayoutHelpers.AtLeftTopIn(panel, GetFrame(0), 8, 110)
    LayoutHelpers.SetWidth(panel, 760)
    panel:DisableHitTest()
    -- (as many rows as the screen holds below the panel's top: 14 at scale 1 each)
    local fit = math.floor((GetFrame(0).Height() - LayoutHelpers.ScaleNumber(130)) / LayoutHelpers.ScaleNumber(14))
    local count = math.max(12, math.min(kRows, fit))
    local texts = {}
    for i = 1, count do
        local t = UIUtil.CreateText(panel, "", 11, kFont)
        t:DisableHitTest()
        t:SetColor('FFD8E0E8')
        if i == 1 then LayoutHelpers.AtLeftTopIn(t, panel, 8, 6) else LayoutHelpers.Below(t, texts[i - 1], 0) end
        texts[i] = t
    end
    panel.Bottom:Set(function() return texts[count].Bottom() + LayoutHelpers.ScaleNumber(6) end)
    texts[1]:SetColor('FFFFD070')
    State.panel, State.id, State.tick, State.why, State.shown, State.rows = panel, false, false, false, false, count
    local none = { "Unit inspector (Ctrl-Alt-I closes): select a unit" }
    Show(texts, none, "none")
    local mine = panel
    ForkThread(function()
        while State.panel == mine and not IsDestroyed(panel) do
            local id = Chosen()
            if not id then
                State.id, State.tick, State.why = false, false, false
                Show(texts, none, "none")
            else
                local text, tickOrWhy = moho64ui_DescribeUnit(id)
                -- (the beats' thread's description can be older than one read between beats: never shown over a
                -- newer one of the same unit, but after a jump back of the replay, when the game's tick is behind it)
                local older = text and id == State.id and State.tick and tickOrWhy < State.tick and GameTick() + 1 >= State.tick
                if text and not older then
                    State.id, State.tick, State.why = id, tickOrWhy, false
                    if text ~= State.shown then Show(texts, Rows(text), text) end
                elseif tickOrWhy == "beat" then
                    -- (no description of this unit from the beats' thread yet: said only when another unit is shown)
                    if State.id ~= id then
                        State.id, State.tick, State.why = id, false, "beat"
                        Show(texts, { "Unit inspector: unit " .. Hex(id) .. ": waiting for the next beat" }, "beat " .. id)
                    end
                else
                    State.id, State.tick, State.why = id, false, tickOrWhy
                    local say = tickOrWhy == "gone" and "is gone" or tickOrWhy == "network game" and "not in a network game" or "(no game)"
                    Show(texts, { "Unit inspector: unit " .. Hex(id) .. " " .. say }, tickOrWhy .. " " .. id)
                end
            end
            WaitFrames(kEvery)  -- (frames, not seconds: a paused game's seconds stand)
        end
    end)
    return true
end

function Close()
    local panel = State.panel
    State.panel, State.id, State.tick, State.lines, State.why, State.shown, State.rows = false, false, false, {}, false, false, 0
    if panel and not IsDestroyed(panel) then panel:Destroy() end
end

function Toggle()
    if State.panel and not IsDestroyed(State.panel) then Close() else Open() end
end
