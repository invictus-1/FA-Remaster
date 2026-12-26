
-- FA Remastered, the engine's script fixes for the game's files without FAF: a factory's next job, see BuilderManager.lua beside this.
do
    local Best = import('/lua/sim/BuilderManager.lua').BestJob
    local asked, made = FactoryBuilderManager.BuilderParamCheck, FactoryBuilderManager.GetFactoryTemplate
    function JobFits(manager, job, params)      -- (false only where BuilderParamCheck says no as well)
        if manager.BuilderParamCheck ~= asked or manager.GetFactoryTemplate ~= made then return true end      -- (a mod's own question)
        local template = PlatoonTemplates[job:GetPlatoonTemplate()]
        local faction = manager:GetFactoryFaction(params[1])
        if not template or not template.FactionSquads or not faction then return true end
        local squads = template.FactionSquads[faction]
        return squads and manager.Brain:CanBuildPlatoon({template.Name, '', unpack(squads)}, params) and true or false
    end
    FactoryBuilderManager.GetHighestBuilder = function(self, kind, params)
        return Best(self, kind, params, JobFits)
    end
end

-- A base takes its own factories only, not an ally's that one of its engineers helped to build: see EngineerManager.lua beside this.
do
    local old = FactoryBuilderManager.AddFactory
    FactoryBuilderManager.AddFactory = function(self, unit)
        if unit:GetAIBrain() ~= self.Brain then return end
        -- (once in the list: an engineer who helps at a factory or mends it reports it as finished each time he stops, and it was
        -- entered each time anew. After 32 minutes of a match one factory stood 292 times in a list of 901 with 16 different ones; the
        -- base then counted it 292 times, against its limit of factories too, and every question to the list grew with it.)
        local known = false
        for _, factory in self.FactoryList do
            if factory == unit then known = true end
        end
        if not known then return old(self, unit) end
        -- (all else as it was: the factory is asked for its next job again. It is entered into a list that nobody reads.)
        local list = self.FactoryList
        self.FactoryList = {}
        old(self, unit)
        self.FactoryList = list
    end
end
