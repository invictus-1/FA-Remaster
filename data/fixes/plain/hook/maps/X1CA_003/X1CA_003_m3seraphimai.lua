-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): a base of the third mission
-- never sent its siege bots, for a letter in their name.
do
    local attacks = SeraphimM3MiniD3Attacks
    function SeraphimM3MiniD3Attacks()
        local base = SeraphimM3Mini10
        local add = base.AddOpAI
        base.AddOpAI = function(self, kind, name, data)
            local opai = add(self, kind, name, data)
            if name == 'M3Mini10_LandAttack' then
                local set = opai.SetChildQuantity
                opai.SetChildQuantity = function(self, child, number)
                    return set(self, child == 'SeigeBots' and 'SiegeBots' or child, number)
                end
            end
            return opai
        end
        attacks()
        base.AddOpAI = add
    end
end
