-- The unit spawner's search, typed one key at a time (Chris's test of 2026-12-03, for_ui.md item 1: "there are times
-- where I'd search for a unit and it causes a lag spike", with his 13 mods' units). Alt-F2 opens FAF's "Debug Spawn
-- and Army Focus" window (createunit.lua's CreateDialog); its search box has the keyboard; each key typed runs the
-- box's OnTextChanged, which runs RefreshList: FAF's own list of every unit, filtered. Measured: the PC's time of each
-- key (moho64ui_Type is the key's whole handling, the filter included: what the frame of that key pays), its 99th
-- percentile (with this few keys: the largest), the mean, the first key apart (it also ticks the search's filter on,
-- whose OnCheck runs RefreshList a second time). Kept the same as FAF's window shows it: after every key the list is
-- the units FAF's filters pass (the "Spawnable" choice, on by default, and the search: the id, the description or the
-- name holds the text, as FAF's SearchInUnit finds it), playable units first, then by FAF's description from Z to A
-- (createunit.logic.lua's GetBlueprintsFor order); each list's size and a checksum of its ids go to the log as "TEST
-- note" lines, so two builds' runs can be compared line by line.
-- Run in a launched game with Chris's mods: a copy of session_ai_cheats.lua with the GameMods of his game of
-- 2026-12-03 (_scratch/bigtest/replay.42.session.lua), seed 7, --frames 3000, --no-world.
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function Upvalue(fn, name)
    if type(fn) ~= 'function' then return nil end
    for i = 1, 200 do
        local n, v = debug.getupvalue(fn, i)
        if not n then return nil end
        if n == name then return v end
    end
end
local BUDGET_MS = 16  -- a key's whole handling, at the 99th percentile: under one frame at 60 a second
local BACKSPACE = 8

local CU = import("/lua/ui/dialogs/createunit.lua")
local Logic = import("/lua/ui/dialogs/createunit.logic.lua")

-- FAF's search as it reads (createunit.lua SearchInUnit), written out here: the reference the window's list is held to
local function Finds(id, text)
    local bp = __blueprints[id]
    local t = string.lower(text)
    return string.find(id, t) or string.find(string.lower(LOC(bp.Description or '')), t)
        or string.find(string.lower(LOC(bp.General.UnitName or '')), t)
end
local function Shown()
    local list = Upvalue(CU.RefreshList, 'UnitList') or {}
    local ids = {}
    for i, e in list do ids[i] = e.id end
    return ids
end
-- a checksum of a list of ids, in order (ordered) or as a set (sorted first)
local function Sum(ids, ordered)
    local l = ids
    if not ordered then
        l = {}
        for i, v in ids do l[i] = v end
        table.sort(l)
    end
    -- (two sums mod 65521, each step under 2^24: exact in the scripts' 32-bit numbers)
    local a, b = 1, 0
    for i, id in l do
        for k = 1, string.len(id) do
            a = math.mod(a + string.byte(id, k), 65521)
            b = math.mod(b + a, 65521)
        end
        a = math.mod(a + 255, 65521)
    end
    return string.format("%d-%d", b, a)
end
-- the window's list for a search text against the reference: the same units, in FAF's order
local function Compare(what, text)
    local ids = Shown()
    local want, wanted = {}, 0
    for _, id in EntityCategoryGetUnitList(categories.ALLUNITS) do
        if Logic.IsSpawnable(id) and (text == '' or Finds(id, text)) then
            want[id] = true
            wanted = wanted + 1
        end
    end
    local same = table.getn(ids) == wanted
    for _, id in ids do same = same and want[id] == true end
    check(what .. ": the units FAF's filters pass (" .. table.getn(ids) .. " of " .. wanted .. ")", same, true)
    local inOrder, at = true, nil
    for i = 2, table.getn(ids) do
        local a, b = ids[i - 1], ids[i]
        local pa, pb = Logic.IsUnitPlayable(a) and true or false, Logic.IsUnitPlayable(b) and true or false
        local ok = (pa and not pb) or (pa == pb and Logic.GetUnitDescription(a) >= Logic.GetUnitDescription(b))
        if not ok and inOrder then inOrder, at = false, a .. " before " .. b end
    end
    check(what .. ": in FAF's order (playable first, then by description)" .. (at and (": " .. at) or ""), inOrder, true)
    LOG("TEST note spawn list " .. what .. ": " .. table.getn(ids) .. " units, set " .. Sum(ids) .. ", order " .. Sum(ids, true)
        .. ", first " .. tostring(ids[1]))
end
local function Percentile(list, p)
    local l = {}
    for i, v in list do l[i] = v end
    table.sort(l)
    local n = table.getn(l)
    if n == 0 then return 0 end
    local k = math.ceil(p * n)
    if k < 1 then k = 1 end
    return l[k]
end

ForkThread(function()
    WaitSeconds(6)
    local all = EntityCategoryGetUnitList(categories.ALLUNITS)
    local mods = 0
    for _ in __active_mods do mods = mods + 1 end
    LOG("TEST note spawn: " .. table.getn(all) .. " unit blueprints, " .. mods .. " mods on")
    check("the mods' units are there (more than 1,200 unit blueprints; the game's own have some 500)", table.getn(all) > 1200, true)

    import("/lua/user/prefs.lua").SetToCurrentProfile("spawn_window", nil)
    moho64ui_MouseMove(1500, 700)
    WaitSeconds(0.2)
    local t0 = moho64ui_WallSeconds()
    moho64ui_Key(343, "Alt")  -- Alt-F2: PopupCreateUnitMenu
    local openMs = (moho64ui_WallSeconds() - t0) * 1000
    LOG(string.format("TEST note spawn: the window opened in %.1f ms", openMs))
    WaitSeconds(0.5)
    check("the window is open with its list", table.getn(Shown()) > 0, true)
    Compare("nothing typed", '')

    local keys, firstKeys = {}, {}
    local function Key(code, text)
        local s = moho64ui_WallSeconds()
        if code then moho64ui_Key(code) else moho64ui_Type(text) end
        local ms = (moho64ui_WallSeconds() - s) * 1000
        WaitSeconds(0.05)
        return ms
    end
    for _, word in {"uel0201", "tank", "bomber", "xsl"} do
        local line, typed = {}, ''
        for k = 1, string.len(word) do
            local ch = string.sub(word, k, k)
            local ms = Key(nil, ch)
            typed = typed .. ch
            if k == 1 then table.insert(firstKeys, ms) else table.insert(keys, ms) end
            table.insert(line, string.format("%s %.1f", ch, ms))
        end
        LOG("TEST note spawn keys '" .. word .. "' (ms): " .. table.concat(line, ", "))
        WaitSeconds(0.3)
        local dialog = Upvalue(CU.RefreshUI, 'dialog')  -- (a local of FAF's file)
        local edit = dialog and dialog.searchBox
        check("the search box holds '" .. word .. "'", edit and edit:GetText(), word)
        Compare("'" .. word .. "'", word)
        line = {}
        for k = string.len(word), 1, -1 do
            local ms = Key(BACKSPACE)
            table.insert(keys, ms)
            table.insert(line, string.format("%.1f", ms))
        end
        LOG("TEST note spawn backspaces '" .. word .. "' (ms): " .. table.concat(line, ", "))
        WaitSeconds(0.3)
        check("emptied by Backspace ('" .. word .. "')", edit and edit:GetText(), '')
        Compare("emptied after '" .. word .. "'", '')
    end
    local sum = 0
    for _, v in keys do sum = sum + v end
    local p99, mean = Percentile(keys, 0.99), sum / math.max(table.getn(keys), 1)
    local firstMax = Percentile(firstKeys, 1)
    LOG(string.format("TEST note spawn: %d keys after the first: mean %.1f ms, 99th percentile %.1f ms; first keys (the filter ticked on): largest %.1f ms",
        table.getn(keys), mean, p99, firstMax))
    check(string.format("a key costs under %d ms at the 99th percentile (%.1f)", BUDGET_MS, p99), p99 < BUDGET_MS, true)
    check(string.format("and the first key of a search too (%.1f)", firstMax), firstMax < BUDGET_MS, true)

    moho64ui_Key(343, "Alt")  -- closed again
    WaitSeconds(0.5)
    LOG("TEST done: " .. failed .. " failed")
end)
