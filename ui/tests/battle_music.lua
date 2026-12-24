-- The battle's music by itself, as the original starts it (READ 2026-12-24: UserEntity::UpdateEntityData 0x8b8fb2, then
-- gamemain.lua's OnFocusArmyUnitDamaged and UserMusic.lua): the script hears of each unit of the player's own that was
-- hit, once a beat, and of no other army's; more than twenty, each within three seconds of the last, start the battle's
-- music; twenty seconds without one bring the quiet music back.
-- A launched game with cheats (session_ai_cheats.lua), with FAF and with --files plain; --frames 9000.
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function battle() return import('/lua/usermusic.lua').RemasterMusicToSave().battle end
local function waitFor(test, seconds)
    for i = 1, seconds * 5 do
        if test() then return true end
        WaitSeconds(0.2)
    end
    return false
end

ForkThread(function()
    WaitSeconds(6)
    local main = import('/lua/ui/game/gamemain.lua')
    local script = main.OnFocusArmyUnitDamaged
    local calls, others, unhurt, twice, seen = 0, 0, 0, 0, {}
    main.OnFocusArmyUnitDamaged = function(unit)
        calls = calls + 1
        if unit:GetArmy() ~= GetFocusArmy() then others = others + 1 end
        -- (in the call the unit still has the health it had before, 0x8b8ff5; afterwards less)
        local before = unit:GetHealth()
        ForkThread(function() if not unit:IsDead() and unit:GetHealth() >= before then unhurt = unhurt + 1 end end)
        local key = GameTick() .. "/" .. unit:GetEntityId()
        if seen[key] then twice = twice + 1 end
        seen[key] = true
        script(unit)
    end

    local view = import("/lua/ui/game/worldview.lua").viewLeft
    local cdr = GetArmyAvatars()[1]
    local p = cdr:GetPosition()
    local size = SessionGetScenarioInfo().size
    local sx, sz = p[1] > size[1] / 2 and -1 or 1, p[3] > size[2] / 2 and -1 or 1  -- (toward the map's middle)
    GetCamera("WorldCamera"):SnapTo({p[1] + sx * 12, p[2], p[3] + sz * 12}, nil, 90)
    WaitSeconds(0.5)
    local function make(bp, army, dx, dz)
        local s = view:Project({p[1] + sx * dx, p[2], p[3] + sz * dz})
        ConExecuteSave("CreateUnit " .. bp .. " " .. army .. " " .. math.floor(s.x + view.Left()) .. " " .. math.floor(s.y + view.Top()))
    end
    check("a quiet start: nothing told", calls, 0)
    check("and no battle", battle(), false)

    for i = 0, 4 do make("uel0201", 1, 14 + i * 2, 14) end
    make("ueb1101", 0, 12, 10)
    check("the battle's music starts", waitFor(battle, 40), true)
    check("after more than twenty hits", calls > 20, true)
    LOG("TEST note " .. calls .. " hits told when it started")
    -- (the commander's army gets help, so that it ends)
    for i = 0, 5 do make("uel0303", 0, 8 + i * 2, 8) end
    local last, at = calls, GameTick()
    local quiet = waitFor(function()
        if calls ~= last then last, at = calls, GameTick() end
        return not battle()
    end, 120)
    check("the quiet music comes back", quiet, true)
    local after = (GameTick() - at) / 10
    LOG("TEST note " .. after .. " s after the last hit, " .. calls .. " hits in all")
    check("twenty seconds after the last hit", after >= 20 and after <= 22.5, true)
    check("only the player's own units were told", others, 0)
    check("each has less health right after than it had in the call", unhurt, 0)
    check("each once a beat", twice, 0)

    local from = GetSystemTimeSeconds()
    for i = 1, 20000 do script(cdr) end
    LOG("TEST note the script's part: " .. string.format("%.2f", (GetSystemTimeSeconds() - from) / 20000 * 1000000) .. " us a unit")
    LOG("TEST done: " .. failed .. " failed")
    ConExecute("exit")
end)
