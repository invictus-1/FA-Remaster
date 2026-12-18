-- The unit inspector (ours; the debugger's step B, planned with Chris on 2026-11-28: "lab only first"; for him and the
-- lab, a debug key and a plain look, not a player's panel): what the simulation knows of the first selected unit, as
-- the engine writes it (sim/describe.h DescribeUnitText, through moho64ui_DescribeUnit: identity and states, its
-- orders, its tasks, its movement and why it stands, each weapon's target and gate, its economy and its army's,
-- its intel). A panel at the screen's left, followed every few frames while it is open; between beats only (while a
-- beat runs on its own thread the host answers "beat" and the panel asks again at a later frame: never a wait).
-- It only reads: the game plays the same with it open. Ctrl-Alt-I (the key action remaster_inspector) or the
-- console's UI_Lua import("/moho64ui/lua/inspector.lua").Toggle() opens and closes it.
local LayoutHelpers = import('/lua/maui/layouthelpers.lua')
local Bitmap = import('/lua/maui/bitmap.lua').Bitmap
local UIUtil = import('/lua/ui/uiutil.lua')

-- For the tests: the panel, the unit shown, the tick its text is of, the lines shown, the host's last "why".
State = { panel = false, id = false, tick = false, lines = {}, why = false }

local kRows = 56       -- (the text's rows at most; a cut is said on the last)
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

local function Show(texts, rows)
    local n = table.getn(rows)
    for i = 1, kRows do
        local text = rows[i] or ""
        if i == kRows and n > kRows then text = "... " .. (n - kRows + 1) .. " more rows" end
        texts[i]:SetText(text)
    end
    State.lines = rows
end

function Open()
    if State.panel and not IsDestroyed(State.panel) then return true end
    if not rawget(_G, 'moho64ui_DescribeUnit') then return false end
    local panel = Bitmap(GetFrame(0))
    panel:SetSolidColor('D0080C10')
    panel.Depth:Set(GetFrame(0):GetTopmostDepth() + 1)
    LayoutHelpers.AtLeftTopIn(panel, GetFrame(0), 8, 110)
    LayoutHelpers.SetWidth(panel, 760)
    panel:DisableHitTest()
    local texts = {}
    for i = 1, kRows do
        local t = UIUtil.CreateText(panel, "", 11, kFont)
        t:DisableHitTest()
        t:SetColor('FFD8E0E8')
        if i == 1 then LayoutHelpers.AtLeftTopIn(t, panel, 8, 6) else LayoutHelpers.Below(t, texts[i - 1], 0) end
        texts[i] = t
    end
    panel.Bottom:Set(function() return texts[kRows].Bottom() + LayoutHelpers.ScaleNumber(6) end)
    texts[1]:SetColor('FFFFD070')
    State.panel, State.id, State.tick, State.why = panel, false, false, false
    Show(texts, { "Unit inspector (Ctrl-Alt-I closes): select a unit" })
    local mine = panel
    ForkThread(function()
        while State.panel == mine and not IsDestroyed(panel) do
            local id = Chosen()
            if not id then
                if State.id then State.id, State.tick = false, false end
                Show(texts, { "Unit inspector (Ctrl-Alt-I closes): select a unit" })
            else
                local text, tickOrWhy = moho64ui_DescribeUnit(id)
                if text then
                    if id ~= State.id or tickOrWhy ~= State.tick then
                        State.id, State.tick, State.why = id, tickOrWhy, false
                        Show(texts, Rows(text))
                    end
                elseif tickOrWhy ~= "beat" then
                    State.id, State.tick, State.why = id, false, tickOrWhy
                    Show(texts, { "Unit inspector: unit " .. id .. " " .. (tickOrWhy == "gone" and "is gone" or "(no game)") })
                end
            end
            WaitFrames(kEvery)  -- (frames, not seconds: a paused game's seconds stand)
        end
    end)
    return true
end

function Close()
    local panel = State.panel
    State.panel, State.id, State.tick, State.lines, State.why = false, false, false, {}, false
    if panel and not IsDestroyed(panel) then panel:Destroy() end
end

function Toggle()
    if State.panel and not IsDestroyed(State.panel) then Close() else Open() end
end
