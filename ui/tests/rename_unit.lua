-- The rename window (Ctrl-N): the name goes to the unit it was opened for, also when another is selected before Enter, and
-- the window closes in order when that unit is lost meanwhile (ui/data/hook/lua/ui/game/rename.lua).
-- Units made in the simulation by ui/tests/orders_sim.lua (cheats on). Run it like orders_air.lua:
--   . ./env.sh; game rename_unit session_ai_cheats.lua rename_unit 6000
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function done()
    LOG("TEST done: " .. failed .. " failed")
end

-- the simulation's answers ("ORDERS <key> <value>" lines of ui/tests/orders_sim.lua)
local facts = {}
AddConsoleOutputReciever(function(text)
    local _, _, k, v = string.find(text, "^ORDERS (%S+) (.*)$")
    if k then facts[k] = v end
end)
local function ask(fn, arg, key, timeout)
    facts[key] = nil
    ExecLuaInSim(fn, arg)
    local waited = 0
    while facts[key] == nil and waited < (timeout or 3) do
        WaitSeconds(0.1)
        waited = waited + 0.1
    end
    return facts[key]
end
local function unitOf(id)  -- (a unit made in the simulation reaches the interface with the next sync)
    local u, waited = nil, 0
    while not u and waited < 5 do
        u = id and GetUnitById(id)
        if not u then WaitSeconds(0.1) end
        waited = waited + 0.1
    end
    return u
end
local function selectNow(units)  -- (a unit just made, or a commander still arriving, cannot be selected at once)
    SelectUnits(units)
    local waited = 0
    while table.getn(GetSelectedUnits() or {}) < table.getn(units) and waited < 10 do
        WaitSeconds(0.5)
        waited = waited + 0.5
        SelectUnits(units)
    end
    return table.getn(GetSelectedUnits() or {})
end

ForkThread(function()
    local cdr
    while not cdr do cdr = (GetArmyAvatars() or {})[1] WaitSeconds(0.5) end
    WaitSeconds(8)
    ExecLuaInSim("dofile", "ui/tests/orders_sim.lua")
    local army, c = GetFocusArmy(), cdr:GetPosition()
    local function make(along, key) return unitOf(ask("OrdersMake", {army, "uel0201", c[1] + along, c[3] + 12, key}, key)) end
    local a, b, other = make(-6, "a"), make(0, "b"), make(6, "c")
    check("three tanks are there", a ~= nil and b ~= nil and other ~= nil, true)
    local function typed(word)
        for i = 1, string.len(word) do moho64ui_Key(string.sub(word, i, i)) WaitSeconds(0.1) end
        moho64ui_Key(13)
        WaitSeconds(0.5)
    end
    local function name(u) return u:GetCustomName() or "" end

    selectNow({a})
    moho64ui_Key("n", "Ctrl")
    WaitSeconds(0.5)
    typed("bob")
    check("a name typed is the selected unit's", name(a), "bob")

    selectNow({b})
    moho64ui_Key("n", "Ctrl")
    WaitSeconds(0.5)
    SelectUnits({other})
    WaitSeconds(0.3)
    typed("joe")
    check("another unit selected before Enter: the name is the first one's", name(b), "joe")
    check("and not the other's", name(other), "")

    selectNow({b})
    moho64ui_Key("n", "Ctrl")
    WaitSeconds(0.5)
    ask("OrdersKill", "b", "killed")
    WaitSeconds(1)
    check("that unit is lost and nothing is selected", table.getn(GetSelectedUnits() or {}), 0)
    typed("sam")
    -- (the window closed: it opens for the next unit, and takes its name)
    selectNow({other})
    moho64ui_Key("n", "Ctrl")
    WaitSeconds(0.5)
    typed("tim")
    check("the window closed with it and opens for the next unit", name(other), "tim")
    check("the first keeps its name", name(a), "bob")
    LOG("TEST done: " .. failed .. " failed")
    ConExecute("exit")
end)
