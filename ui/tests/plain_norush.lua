-- The no-rush time against the original's computer players (outside report 15: "ignored by the bots"): ten minutes of it, every
-- army's units measured from their start each few seconds; none far outside its circle until the time is up.
--   moho64ui --files plain --stage setup --no-world --session <a human, five computer players, NoRushOption "10"> --game-lua ...
if not rawget(_G, "GetFrame") then  -- (run by the simulation's state, below)
    ForkThread(function()
        local worst, orders = {}, 0
        local radius = ScenarioInfo.norushradius
        while GetGameTimeSeconds() < 660 do
            WaitSeconds(5)
            local now = GetGameTimeSeconds()
            for i, brain in ArmyBrains do
                local setup = ScenarioInfo.ArmySetup[brain.Name]
                if setup and not setup.Civilian then
                    local x, z = brain:GetArmyStartPos()
                    x = x + (ScenarioInfo["norushoffsetX_" .. brain.Name] or 0)
                    z = z + (ScenarioInfo["norushoffsetY_" .. brain.Name] or 0)
                    local far, who = 0, "-"
                    for _, u in brain:GetListOfUnits(categories.ALLUNITS, false) or {} do
                        local p = u:GetPosition()
                        local d = VDist2(p[1], p[3], x, z)
                        if d > far then far, who = d, u:GetUnitId() end
                    end
                    if now < 598 and far > (worst[i] and worst[i][1] or 0) then worst[i] = {far, who, now} end
                    if now > 650 then print("NORUSH after " .. i .. " " .. math.floor(far)) end
                end
            end
        end
        for i, w in worst do print(string.format("NORUSH during %d %.1f %s at %d s, radius %s", i, w[1], w[2], w[3], tostring(radius))) end
        print("NORUSH end")
    end)
    return
end
local failed, heard, ended = 0, 0, false
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what)
    else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
ForkThread(function()
    AddConsoleOutputReciever(function(text)
        if string.find(text, "^NORUSH") then
            LOG("TEST note " .. text)
            local _, _, far, radius = string.find(text, "during %d+ ([%d%.]+) .*radius ([%d%.]+)")
            if far then
                heard = heard + 1
                check("army " .. heard .. " kept to its circle (ten more allowed: what drives on or flies round)", tonumber(far) <= tonumber(radius) + 10, true)
            end
            if text == "NORUSH end" then ended = true end
        end
    end)
    WaitSeconds(2)
    ExecLuaInSim("dofile", "ui/tests/plain_norush.lua")
    ConExecute("WLD_GameSpeed 10")
    local last = GetSystemTimeSeconds() + 1500
    while not ended and GetSystemTimeSeconds() < last do WaitSeconds(1) end
    check("six armies measured", heard, 6)
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
