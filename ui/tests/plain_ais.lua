-- The original game's own computer players without FAF, one of every kind and all four factions: a match with seven of them
-- (suite/plain_ais.sh writes it). Each builds, makes no script error and grows; a game saved in the middle is there.
--   -- /minutes <n>
local minutes = tonumber((GetCommandLineArg("/minutes", 1) or {})[1] or "12")
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
local scores
local Accum = import("/lua/ui/game/scoreaccum.lua")
local update = Accum.UpdateScoreData
Accum.UpdateScoreData = function(data) scores = data return update(data) end

ForkThread(function()
    WaitSeconds(5)
    local armies = GetArmiesTable().armiesTable
    local names, first = {}, {}
    for i, army in armies do if not army.civilian then names[i] = army.nickname .. " (faction " .. tostring(army.faction) .. ")" end end
    for m = 1, minutes do
        WaitSeconds(60)
        for i, name in names do
            local s = scores and scores[i]
            local general = s and s.general or {}
            local units = general.currentunits and general.currentunits.count or general.built and general.built.count or 0
            if m == 3 then first[i] = units end
            LOG("TEST note minute " .. m .. " " .. name .. ": " .. tostring(units) .. " units, " .. tostring(general.score) .. " points" ..
                (armies[i].outOfGame and ", out" or ""))
        end
    end
    for i, name in names do
        local s = scores and scores[i] and scores[i].general or {}
        local units = s.currentunits and s.currentunits.count or 0
        if i ~= GetFocusArmy() and not GetArmiesTable().armiesTable[i].outOfGame then
            check(name .. " grew", units > 15 and units > (first[i] or 0), true)
        end
    end
    LOG("TEST note game time " .. GetGameTime())
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
