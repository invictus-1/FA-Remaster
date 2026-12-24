-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): headquarters' two
-- lines for a control centre that is taken by somebody else than the player were never spoken (their condition was always false).
do
    local taken = ControlCenterCaptured
    function ControlCenterCaptured(center, captor)
        if captor:GetArmy() ~= Player then
            ScenarioFramework.Dialogue(ScenarioInfo.ControlCenterPossession == Player and OpStrings.X06_M02_160 or OpStrings.X06_M02_200)
        end
        return taken(center, captor)
    end

    -- Thel-Uuthow's lines about his victims waited for the victims of Fletcher, who is dead by then, and two of his lines were
    -- Vendetta's; one line of Fletcher's stood there twice, so that the other was never heard.
    local fletcher, tau = SetupFletcherTauntTriggers, SetupTauTauntTriggers
    function SetupFletcherTauntTriggers()
        local add = FletcherTM.AddEnemiesKilledTaunt
        FletcherTM.AddEnemiesKilledTaunt = function(self, line, brain, category, number)
            return add(self, line == 'TAUNT48' and number == 1 and 'TAUNT49' or line, brain, category, number)
        end
        fletcher()
        FletcherTM.AddEnemiesKilledTaunt = add
    end
    function SetupTauTauntTriggers()
        local lost, killed = TauTM.AddUnitsKilledTaunt, TauTM.AddEnemiesKilledTaunt
        TauTM.AddUnitsKilledTaunt = function(self, line, ...)
            return lost(self, line == 'TAUNT8' and 'TAUNT16' or line, unpack(arg))
        end
        TauTM.AddEnemiesKilledTaunt = function(self, line, brain, category, number)
            return killed(self, line == 'TAUNT9' and 'TAUNT17' or line, ArmyBrains[Seraphim], category, number)
        end
        tau()
        TauTM.AddUnitsKilledTaunt, TauTM.AddEnemiesKilledTaunt = lost, killed
    end

    -- The Order's answer to the player's fleet: its cruisers and destroyers asked for the numbers of the paragraph before (2, 5, 10)
    -- and not for their own, and the bombers against battleships were counted by, and sent at, the experimentals a second time.
    local answer = M2OrderCounterattack
    function M2OrderCounterattack()
        local make, most, bombers = ScenarioUtils.CreateArmyGroupAsPlatoon, ({2, 5, 10})[Difficulty], 0
        local brain, nobody = ArmyBrains[Player], {GetPlatoonUnits = function() return {} end, Patrol = function() end}
        local function count(what) return table.getn(brain:GetListOfUnits(what, false)) end
        local wanted = math.min(count(categories.EXPERIMENTAL), most)
        -- (it calls itself for the groups within a group, with the last three)
        ScenarioUtils.CreateArmyGroupAsPlatoon = function(army, group, formation, node, platoon, balance)
            if node then return make(army, group, formation, node, platoon, balance) end
            if group == 'M2_Order_Adapt_Naval_Cruiser' or group == 'M2_Order_Adapt_Naval_Destro' then return nobody end
            if group == 'M2_Order_Adapt_Bombers' then
                bombers = bombers + 1
                if bombers > wanted then return nobody end
            end
            return make(army, group, formation)
        end
        local ok, fault = pcall(answer)
        ScenarioUtils.CreateArmyGroupAsPlatoon = make
        if not ok then error(fault, 0) end

        for i, ship in brain:GetListOfUnits(categories.uas0302 + categories.ues0302 + categories.urs0302, false) do
            if i > most then break end
            local platoon = make('Order', 'M2_Order_Adapt_Bombers', 'GrowthFormation')
            IssueAttack(platoon:GetPlatoonUnits(), ship)
            ScenarioFramework.PlatoonPatrolChain(platoon, 'M2_Order_AirAttack_' .. Random(1, 3) .. '_Chain')
        end
        local function fleet(group)
            for _, ship in make('Order', group, 'GrowthFormation'):GetPlatoonUnits() do
                ScenarioFramework.GroupPatrolChain({ship}, 'M2_Order_NavalAttack_' .. Random(1, 2) .. '_Chain')
            end
        end
        local ships = categories.MOBILE * categories.NAVAL
        if count(ships) > 0 and count(categories.MOBILE * categories.AIR - categories.TECH1) > ({60, 40, 20})[Difficulty] then
            fleet('M2_Order_Adapt_Naval_Cruiser')
        end
        if count(ships - categories.TECH1) > ({8, 5, 3})[Difficulty] then fleet('M2_Order_Adapt_Naval_Destro') end
    end
end
