
-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): whether a job's conditions
-- hold, see BuilderManager.lua beside this. Each condition is worked out once a beat and its answer kept; the way to a kept answer was four
-- calls long, hundreds of thousands of times a minute. It is read at once now.
do
    local ask, test, check = Builder.GetBuilderStatus, Builder.BuilderConditionTest, Builder.CheckBuilderConditions
    local function Holds(self)
        if self.GetStatusFunction or self.ReportFailure or self.BuilderConditionTest ~= test or self.CheckBuilderConditions ~= check then
            return ask(self)      -- (told to report, or a mod's own way)
        end
        local now, kept = GetGameTimeSeconds(), self.Brain.ConditionsMonitor.ResultTable
        for _, key in self.BuilderConditions do
            local condition = kept[key]
            if not condition then return ask(self) end
            local holds = condition.Status
            if condition.CheckTime ~= now then holds = condition:GetStatus() end
            if not holds then
                self.BuilderStatus = false
                return false
            end
        end
        self.BuilderStatus = true
        return true
    end
    for _, class in {Builder, FactoryBuilder, PlatoonBuilder, EngineerBuilder} do
        class.GetBuilderStatus, class.__spec.GetBuilderStatus = Holds, Holds
    end
end
