
-- FA Remastered, the engine's script fixes for the game's files without FAF: an engineer's next job, see BuilderManager.lua beside this.
do
    local Best = import('/lua/sim/BuilderManager.lua').BestJob
    local asked, made = EngineerManager.BuilderParamCheck, EngineerManager.GetEngineerPlatoonTemplate
    local kinds = {}      -- (a job's name -> the kind of engineer it is for; false: BuilderParamCheck is to say it)
    function JobFits(manager, job, params, taken)      -- (false only where BuilderParamCheck says no as well; taken: also a job that has its full number of groups)
        if manager.BuilderParamCheck ~= asked or manager.GetEngineerPlatoonTemplate ~= made then return true end      -- (a mod's own question)
        if params[1]:IsDead() then return false end
        local kind = kinds[job.BuilderName]
        if kind == nil then
            local template = PlatoonTemplates[job:GetPlatoonTemplate()]
            local squad = template and template.GlobalSquads and template.GlobalSquads[1]
            kind = squad and squad[1] or false
            kinds[job.BuilderName] = kind
        end
        return not kind or EntityCategoryContains(kind, params[1]) and (taken or job:CheckInstanceCount())
    end
    EngineerManager.GetHighestBuilder = function(self, kind, params)
        return Best(self, kind, params, JobFits)
    end
end

-- An engineer that finds no job asks again after five seconds. The game starts such a wait anew each time a group of its ends, and a group
-- is often ended twice, so one engineer had up to 230 of them side by side after half an hour, each asking on its own; finished buildings
-- are handed in as well and asked for good, also when destroyed. Six side by side are enough. (Not one: a wait that finds something also
-- takes the engineer away from a lesser job or a plan broken off, and with one wait an engineer the computer players did a little worse in
-- 24 duels against the old way; with six no difference.) The dead do not wait, nor does what is no engineer and no job on the list is for.
do
    local kMost = 6

    local function Useful(manager, unit)
        if EntityCategoryContains(categories.ENGINEER + categories.COMMAND + categories.SUBCOMMANDER, unit) then return true end
        for _, job in manager.BuilderData.Any.Builders do
            if JobFits(manager, job, {unit}, true) then return true end
        end
        return false
    end

    EngineerManager.EngineerWaiting = function(self, unit)
        local waits = unit.WaitsForJob or 0
        if waits >= kMost or unit:IsDead() or not Useful(self, unit) then return end
        unit.WaitsForJob = waits + 1
        WaitSeconds(5)
        unit.WaitsForJob = unit.WaitsForJob - 1
        self:AssignEngineerTask(unit)
    end
end

-- A commander in the middle of his upgrades is given no other job by a wait left over from before (ai/aibehaviors.lua, WatchUpgrades, hands
-- him back when he is through).
do
    local old = EngineerManager.AssignEngineerTask
    EngineerManager.AssignEngineerTask = function(self, unit)
        if unit.InUpgrades then return end
        return old(self, unit)
    end
end

-- What an engineer has built is handed to its base, whoever owns it. An engineer that helped with a building of an ally's (its own plan met one
-- on the place, or it repaired it) so took the ally's building, and all that one built later, into the computer player's base: it gave
-- orders to a human ally's factories, engineers and support commanders and threw away the player's own (issue 15). A base takes its own only.
-- What belongs to another computer player goes to that one's own base, if it stands in one: its builder may be dead, and nobody else would.
do
    -- (a second later: an engineer of the owner's that worked on it too has told its base by then. The original calls this also when the work
    -- was only broken off)
    local function ToItsOwner(building, owner)
        WaitSeconds(1)
        if building:IsDead() or building:GetFractionComplete() < 1 or building.BuilderManagerData then return end
        local at = building:GetPosition()
        for _, base in owner.BuilderManagers do
            local place = base.EngineerManager and base.EngineerManager:GetLocationCoords()
            if place and VDist2(at[1], at[3], place[1], place[3]) <= base.EngineerManager:GetLocationRadius() then
                if EntityCategoryContains(categories.FACTORY, building) and base.FactoryManager then
                    base.FactoryManager:AddFactory(building)
                end
                base.EngineerManager:AddUnit(building)
                return
            end
        end
    end
    local finished = EngineerManager.UnitConstructionFinished
    EngineerManager.UnitConstructionFinished = function(self, unit, building)
        finished(self, unit, building)
        local owner = building:GetAIBrain()
        if owner ~= self.Brain and owner.BuilderManagers and EntityCategoryContains(categories.STRUCTURE, building) then
            ForkThread(ToItsOwner, building, owner)
        end
    end

    local old = EngineerManager.AddUnit
    EngineerManager.AddUnit = function(self, unit, dontAssign)
        if unit:GetAIBrain() ~= self.Brain then return end
        return old(self, unit, dontAssign)
    end
end
