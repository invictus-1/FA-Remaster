
-- BlackOps Unleashed fix (FA Remastered): this tower switches itself off when the energy is gone and on again when there is enough, as the
-- Cybran and Seraphim ones do. It asks a field "AIBrain" for the energy, which nobody fills in: its watch ended at the first look.
do
    local Before = TypeClass
    local function Watch(name)
        return function(self)
            if not self.AIBrain then
                local brain = self:GetAIBrain()
                -- (asked both as a method and as a plain function: the resource's name is the last argument)
                self.AIBrain = {GetEconomyStored = function(first, second) return brain:GetEconomyStored(second or first) end}
            end
            return Before[name](self)
        end
    end
    BEB4309 = Class(Before) {
        ResourceThread = Watch('ResourceThread'),
        ResourceThread2 = Watch('ResourceThread2'),
    }
    TypeClass = BEB4309
end
