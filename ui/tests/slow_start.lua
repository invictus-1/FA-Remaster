-- A game's start on a slow PC (the Linux laptop, 2026-12-20): the game's time runs on while the panels still come, so FAF's
-- own tries to select the commander (until game tick 50) end before it can be selected; ours go on (gamemain's
-- StartupSequence). Here the game runs five times as fast as the interface, which is the same to the script.
--   moho64ui --init <init.lua> --stage setup --session session_ai.lua --seed 7 --game-lua ui/tests/slow_start.lua --frames 900
-- Every check logs "TEST ok ..." or "TEST FAIL ..."; the last line is "TEST done: <n> failed".
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
check("no beats ran ahead (else the other opening runs: ahead_start.lua)", rawget(_G, 'moho64ui_aheadTick'), nil)
ForkThread(function()
    ConExecute("WLD_GameSpeed 5")
    local main = import("/lua/ui/game/gamemain.lua")
    local shown, selectedAt
    while GameTick() < 150 do
        if not shown and main.RemasterScreenShown then shown = GameTick() end
        if not table.empty(GetSelectedUnits() or {}) then selectedAt = GameTick() break end
        WaitFrames(1)
    end
    LOG("TEST note: the panels shown at tick " .. tostring(shown) .. ", the commander selected at tick " .. tostring(selectedAt))
    check("the game ran on before the commander was selected: past FAF's last try", selectedAt and selectedAt > 50, true)
    check("the commander gets selected", selectedAt and GetSelectedUnits()[1]:IsInCategory("COMMAND"), true)
    -- the player's own: nothing selected again once it was
    WaitFrames(2)
    SelectUnits(nil)
    WaitSeconds(1)
    check("deselected, it stays so", table.empty(GetSelectedUnits() or {}), true)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
