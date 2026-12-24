-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): an objective whose
-- targets are gone when it is given (shot while its dialogue was still spoken), or go while a dialogue or a camera flight is on, is
-- done before the mission has said what comes next. It never heard of it, and stood still for good. It is told now.
do
    local give = AddObjective
    function AddObjective(...)
        local objective = give(unpack(arg))
        local add, finish = objective.AddResultCallback, objective.OnResult
        if not add or not finish then return objective end
        local over, success, data = false
        objective.OnResult = function(self, result, what)
            finish(self, result, what)
            over, success, data = true, result, what
        end
        objective.AddResultCallback = function(self, callback)
            add(self, callback)
            if over then ForkThread(callback, success, data) end
        end
        return objective
    end
end
