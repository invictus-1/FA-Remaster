-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): an objective whose
-- targets are gone when it is given (shot while its dialogue was still spoken) is done in the moment it is made, before the
-- mission has said what comes next. It never heard of it, and stood still for good. It is told now.
do
    local give = AddObjective
    function AddObjective(...)
        local objective = give(unpack(arg))
        local add, finish = objective.AddResultCallback, objective.OnResult
        if not add or not finish then return objective end
        local made, over, success, data = GetGameTick(), false
        objective.OnResult = function(self, result, what)
            over, success, data = true, result, what
            return finish(self, result, what)
        end
        objective.AddResultCallback = function(self, callback)
            add(self, callback)
            if over and GetGameTick() == made then ForkThread(callback, success, data) end
        end
        return objective
    end
end
