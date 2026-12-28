-- FA Remastered, the engine's script fixes (docs/deviations.md 33). Joined to the end of /lua/platoon.lua when Sim::fixes is on.
--
-- An engineer sent to found a base away from home first calls off those who escort him, with the old groups' word for it. The newer
-- groups do not know that word: his plan ended with an error, there was no base, and he stood idle. They have a word of their own,
-- used elsewhere in the same plan; they answer the old one with it here, for as long as the plan looks for its place (one beat: other
-- parts of the scripts tell the newer groups from the old ones by that word).
local function LeaveEscort(group)
    group.ExitGuard = true
end

local EngineerBuildAI = Platoon.EngineerBuildAI
Platoon.EngineerBuildAI = function(self)
    local plan = self.PlatoonData.Construction
    if plan and (plan.FireBase or plan.ExpansionBase) then
        local newer = {}
        for _, engineer in self:GetPlatoonUnits() do
            if not engineer.Dead then
                for _, escort in engineer:GetGuards() do
                    local group = escort.PlatoonHandle
                    if group and not group.PlatoonDisband then
                        group.PlatoonDisband = LeaveEscort
                        table.insert(newer, group)
                    end
                end
            end
        end
        if newer[1] then
            ForkThread(function()  -- (its turn comes once the plan waits or ends, still in this beat)
                for _, group in newer do
                    group.PlatoonDisband = nil
                end
            end)
        end
    end
    return EngineerBuildAI(self)
end
