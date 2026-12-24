-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): the
-- commander's second drone hangs on the first one's upgrade, and either one's death took the other with it. The one left stays.
do
    local Before = TypeClass
    TypeClass = Class(Before) {
        NotifyOfPodDeath = function(self, pod)
            local left = pod == 'RightPod' and self.LeftPod or self.RightPod
            if self.PodsGo or not left or left:BeenDestroyed() or left:IsDead() then
                self.HasRightPod = false
                return Before.NotifyOfPodDeath(self, pod)
            end
            self.LeftPod, self.RightPod = nil, nil      -- (what the removal below would kill)
            self:CreateEnhancement('RightPodRemove')
            TWalkingLandUnit.CreateEnhancement(self, 'LeftPod')     -- (the first drone's upgrade, without a new drone)
            self.LeftPod, self.HasLeftPod, self.HasRightPod = left, true, false
            left:SetParent(self, 'LeftPod')
            self:RequestRefreshUI()
        end,
        CreateEnhancement = function(self, enh)      -- (the upgrade itself is taken off: both go, as they did)
            local before = self.PodsGo
            if enh == 'LeftPodRemove' or enh == 'RightPodRemove' then self.PodsGo = true end
            Before.CreateEnhancement(self, enh)
            self.PodsGo = before
        end,
    }
    UEL0001 = TypeClass
end
