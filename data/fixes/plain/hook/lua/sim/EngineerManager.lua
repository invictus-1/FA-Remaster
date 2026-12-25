
-- FA Remastered, the engine's script fixes for the game's files without FAF: an engineer's next job, see BuilderManager.lua beside this.
do
    local Best = import('/lua/sim/BuilderManager.lua').BestJob
    local asked, made = EngineerManager.BuilderParamCheck, EngineerManager.GetEngineerPlatoonTemplate
    local kinds = {}      -- (a job's name -> the kind of engineer it is for; false: BuilderParamCheck is to say it)
    function JobFits(manager, job, params)      -- (false only where BuilderParamCheck says no as well)
        if manager.BuilderParamCheck ~= asked or manager.GetEngineerPlatoonTemplate ~= made then return true end      -- (a mod's own question)
        if params[1]:IsDead() then return false end
        local kind = kinds[job.BuilderName]
        if kind == nil then
            local template = PlatoonTemplates[job:GetPlatoonTemplate()]
            local squad = template and template.GlobalSquads and template.GlobalSquads[1]
            kind = squad and squad[1] or false
            kinds[job.BuilderName] = kind
        end
        return not kind or EntityCategoryContains(kind, params[1]) and job:CheckInstanceCount()
    end
    EngineerManager.GetHighestBuilder = function(self, kind, params)
        return Best(self, kind, params, JobFits)
    end
end
