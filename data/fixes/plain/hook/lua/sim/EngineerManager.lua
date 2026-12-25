
-- FA Remastered, the engine's script fixes for the game's files without FAF: an engineer's next job, see BuilderManager.lua beside this.
do
    local Best = import('/lua/sim/BuilderManager.lua').BestJob
    local asked = EngineerManager.BuilderParamCheck
    function JobFits(manager, job, params)      -- (false only where BuilderParamCheck says no as well)
        if manager.BuilderParamCheck ~= asked then return true end      -- (a mod's own question)
        if params[1]:IsDead() then return false end
        local template = PlatoonTemplates[job:GetPlatoonTemplate()]
        local squad = template and template.GlobalSquads and template.GlobalSquads[1]
        return not squad or not squad[1] or EntityCategoryContains(squad[1], params[1]) and job:CheckInstanceCount()
    end
    EngineerManager.GetHighestBuilder = function(self, kind, params)
        return Best(self, kind, params, JobFits)
    end
end
