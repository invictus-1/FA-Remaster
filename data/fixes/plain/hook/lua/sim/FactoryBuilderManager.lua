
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
        return old(self, unit)
    end
end
