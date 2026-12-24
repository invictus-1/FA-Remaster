
-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): a mission's enemy
-- answers an experimental, a nuke launcher or a heavy gun of the player's with aircraft that hunt just these. The hunt, its targets and
-- its rank were never handed on, only an ordinary patrol came; and two kinds of aircraft were asked for by names nobody has.
do
    local names = { FighterBomber = 'CombatFighters', FighterBombers = 'CombatFighters', StrategicBombers = 'StratBombers' }
    for _, events in ReactiveAI.ReactionData do
        for _, answer in events do
            for i, name in answer.Children do
                answer.Children[i] = names[name] or name
            end
        end
    end

    local create = ReactiveAI.Create
    ReactiveAI.Create = function(self, brain, location, event, reaction, name, data)
        local answer = self:GetBuilderType(event, reaction)
        local whole = {
            MasterPlatoonFunction = answer.PlatoonAIFunction,
            PlatoonData = { CategoryList = answer.PlatoonData.CategoryList },
            Priority = answer.Priority,
        }
        for k, v in data or {} do
            whole[k] = v
        end
        return create(self, brain, location, event, reaction, name, whole)
    end
end
