-- What the mouse takes of a wreck and of a tree (GitHub issue 36: "the reclaim selection with the mouse is too small"). The original
-- (UpdateSelection 0x86f520) has one pick for units and these: the thing's whole box, ui_SelectTolerance pixels wider, up to a zoom of
-- 150; a unit before a wreck, and of several the one whose place lies nearest the mouse.
-- Checked, with the commander selected: a tank's and an experimental's wreck have their unit's box; the cursor says Reclaim over the
-- whole of it and the player's pixels beyond, not farther; a click at its edge gives a Reclaim of that wreck; nothing beyond a zoom of
-- 150; in FAF's ignore mode (ui_SelectTolerance below 0) nothing; a unit on the wreck comes first; of a tree and a wreck side by side
-- each answers to a click on itself.
-- The world is drawn (the place under the mouse is the picture's). Wrecks by ui/tests/orders_sim.lua, so cheats on:
--   game wreck_pick session_ai_cheats.lua wreck_pick 20000
-- With /keep the last thing is the mouse left on the experimental's edge (for --screenshot).
local failed = 0
local function check(what, ok, got)
    if ok then
        LOG("TEST ok   " .. what .. ": " .. tostring(got))
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": " .. tostring(got))
    end
end
local facts = {}
AddConsoleOutputReciever(function(text)
    local _, _, k, v = string.find(text, "^ORDERS (%S+) (.*)$")
    if k then facts[k] = v end
end)
local function ask(fn, arg, key)
    facts[key] = nil
    ExecLuaInSim(fn, arg)
    local since = GetSystemTimeSeconds()
    while not facts[key] and GetSystemTimeSeconds() - since < 30 do WaitSeconds(0.1) end
    local t = {}
    for w in string.gfind(facts[key] or "", "%S+") do table.insert(t, w) end
    return t
end
local issued = {}
local commandmode = import("/lua/ui/game/commandmode.lua")
local onIssued = commandmode.OnCommandIssued
commandmode.OnCommandIssued = function(command)
    table.insert(issued, command)
    return onIssued(command)
end

ForkThread(function()
    WaitSeconds(6)
    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local cam = GetCamera("WorldCamera")
    local me = GetArmyAvatars()[1]
    local p = me:GetPosition()
    local army = GetFocusArmy()
    local function look(at, zoom)
        cam:SnapTo(at, nil, zoom)
        WaitSeconds(0.7)
        SelectUnits({me})
        WaitSeconds(0.3)
    end
    local function orderAt(x, y)
        moho64ui_MouseMove(x, y)
        WaitFrames(2)
        return view:GetRightMouseButtonOrder()
    end
    local function click(x, y)  -- the target of the order a right click gives there
        issued = {}
        moho64ui_MouseMove(x, y)
        WaitFrames(1)
        moho64ui_MouseButton("Right", true, x, y)
        moho64ui_MouseButton("Right", false, x, y)
        WaitSeconds(0.3)
        local c = issued[table.getn(issued)] or {}
        return tostring(c.CommandType) .. " " .. tostring((c.Target or {}).EntityId)
    end
    local function reach(w, dirx)  -- how many pixels beside the wreck's middle the cursor still says Reclaim
        local s = view:Project(w)
        for d = 0, 500 do
            if orderAt(s[1] + dirx * d, s[2]) ~= "RULEUCC_Reclaim" then return d - 1 end
        end
        return 500
    end
    ExecLuaInSim('dofile', 'ui/tests/orders_sim.lua')
    WaitSeconds(0.5)
    local wrecks = {}
    local function bare(x, z)  -- (nothing else to reclaim for 12 map units to both sides)
        for d = -12, 12, 3 do
            if moho64ui_ReclaimableAt(x + d, z, 3) then return false end
        end
        return true
    end
    for _, id in {'uel0201', 'uel0401'} do
        local t = {id}
        for i = 0, 200 do  -- (round the commander, from 10 units out)
            local x, z = p[1] + math.cos(i * 0.7) * (10 + i * 0.2), p[3] + math.sin(i * 0.7) * (10 + i * 0.2)
            if bare(x, z) then t[2], t[3] = x, z break end
        end
        check("bare ground for " .. id, t[2] ~= nil, tostring(t[2]) .. " " .. tostring(t[3]))
        t[4] = __blueprints[id].SizeX * 0.5
        local w = ask('OrdersWreck', {army, t[1], t[2] or p[1], t[3] or p[3]}, "wreck")
        check("a wreck of " .. t[1], table.getn(w) == 5, table.concat(w, " "))
        if table.getn(w) == 5 then
            local at = {tonumber(w[2]), tonumber(w[5]), tonumber(w[3])}
            local found = moho64ui_ReclaimableAt(at[1], at[3], 0) or {}
            check(t[1] .. ": its box is the unit's, half its width " .. t[4], math.abs((found.halfX or 0) - t[4]) < 0.05, found.halfX)
            wrecks[t[1]] = {id = w[1], at = at, half = t[4]}
            for _, zoom in {40, 100, 200} do
                look(at, zoom)
                local unit = view:Project({at[1] + 1, at[2], at[3]})[1] - view:Project(at)[1]
                local a, b = reach(at, 1), reach(at, -1)
                if zoom > 150 then
                    check(t[1] .. " beyond a zoom of 150: none", a < 0 and b < 0, b .. " " .. a)
                else
                    local least, most = t[4] * unit + 8, t[4] * unit * 1.5 + 16
                    check(t[1] .. " at " .. zoom .. ": its box and the player's pixels, " .. string.format("%.0f to %.0f", least, most),
                        a >= least and a <= most and b >= least, b .. " " .. a)
                end
            end
        end
    end
    local big = wrecks.uel0401
    if big then
        look(big.at, 40)
        local s, unit = view:Project(big.at), 0
        unit = view:Project({big.at[1] + 1, big.at[2], big.at[3]})[1] - s[1]
        local ex = s[1] + big.half * unit - 3
        check("a click at the big wreck's edge reclaims it", click(ex, s[2]) == "Reclaim " .. big.id, click(ex, s[2]) .. ", wreck " .. big.id)
        ConExecute("ui_SelectTolerance -1000")
        check("in the ignore mode none", orderAt(ex, s[2]) ~= "RULEUCC_Reclaim", orderAt(ex, s[2]))
        ConExecute("ui_SelectTolerance 10")
        check("and again after it", orderAt(ex, s[2]) == "RULEUCC_Reclaim", orderAt(ex, s[2]))
        local u = ask('OrdersMake', {army, 'uel0201', big.at[1] + 1, big.at[3], "tank"}, "tank")
        WaitSeconds(1)
        local tank = u[1] and GetUnitById(u[1])
        if tank then
            SelectUnits({me})
            WaitSeconds(0.3)
            local at = view:Project(tank:GetPosition())
            local order = orderAt(at[1], at[2])
            check("a tank on the wreck comes first", order ~= nil and order ~= "RULEUCC_Reclaim", order)
            check("and the wreck beside it still answers", orderAt(s[1] - big.half * unit + 6, s[2]) == "RULEUCC_Reclaim", "")
        else
            check("a tank on the wreck", false, u[1])
        end
    end
    local tree = ask('OrdersTree', {p[1], p[3], 60}, "tree")
    check("a tree near", table.getn(tree) == 6, table.concat(tree, " "))
    if table.getn(tree) == 6 then
        local tx, tz, ty = tonumber(tree[2]), tonumber(tree[3]), tonumber(tree[6])
        local w = ask('OrdersWreck', {army, 'uel0201', tx + 1.5, tz}, "wreck")
        check("a wreck beside the tree", table.getn(w) == 5, table.concat(w, " "))
        if table.getn(w) == 5 then
            look({tx, ty, tz}, 40)
            local s = view:Project({tonumber(w[2]), tonumber(w[5]), tonumber(w[3])})
            local got = click(s[1], s[2])
            check("a click on the wreck takes the wreck", got == "Reclaim " .. w[1], got .. ", wreck " .. w[1] .. ", tree " .. tree[1])
            -- (a tree of a group may have gone down under the tank: the one nearest now)
            local again = ask('OrdersTree', {tx, tz, 3}, "tree")
            if table.getn(again) == 6 then
                s = view:Project({tonumber(again[2]), tonumber(again[6]), tonumber(again[3])})
                got = click(s[1], s[2])
                check("a click on the tree takes the tree", got == "Reclaim " .. again[1], got .. ", tree " .. again[1])
            else
                LOG("TEST note: the tree went down under the tank")
            end
        end
    end
    if HasCommandLineArg("/keep") and big then
        look(big.at, 40)
        local s = view:Project(big.at)
        local unit = view:Project({big.at[1] + 1, big.at[2], big.at[3]})[1] - s[1]
        LOG("TEST note: the mouse at the edge: " .. tostring(orderAt(s[1] + big.half * unit - 3, s[2])))
        WaitSeconds(0.5)
    end
    LOG("TEST done: " .. failed .. " failed")
    ConExecute("exit")
end)
