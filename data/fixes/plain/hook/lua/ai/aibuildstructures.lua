-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): a balanced computer player
-- founds bases at "Expansion Areas", but no plan of a base answers for such a place to him: the small one meant for him names another kind
-- of place. All stood at nought, and one was drawn from every plan there is, those for harbours and for the main base among them:
-- shipyards far from the place, ships that never counted as there and never left. The small balanced plan answers now.
do
    local expand, told = AINewExpansionBase, false
    function AINewExpansionBase(aiBrain, baseName, position, builder, constructionData)
        local plan = BaseBuilderTemplates.RushExpansionBalancedSmall
        if plan and not told then
            told = true
            local before = plan.ExpansionFunction
            plan.ExpansionFunction = function(brain, place, kind)
                if kind == 'Expansion Area' and ScenarioInfo.ArmySetup[brain.Name].AIPersonality == 'rushbalanced' then return 100 end
                return before(brain, place, kind)
            end
        end
        return expand(aiBrain, baseName, position, builder, constructionData)
    end
end
