-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- Announcements that come close together are all shown, one after the other: in the original a third one took the second's
-- place while the first still faded, and what hung on the second (a finished objective's icon going away) never happened.
-- One waits at least a second and a half for its turn to end when others wait behind it. And the closing sound starts once.
do
    local gameCreate = CreateAnnouncement
    local waiting, serving = {}, false
    local least = 1.5

    local function Show(one)
        local ok, why = pcall(gameCreate, one.text, one.goal, one.second, one.done)
        if not ok then
            WARN("FA Remastered: an announcement was not shown: " .. tostring(why))
            if bg then
                bg:Destroy()
                bg = false
            end
            if one.done then pcall(one.done) end
            return
        end
        local box = bg
        if not box then return end
        local gameFrame = box.OnFrame
        box.OnFrame = function(self, delta)
            gameFrame(self, delta)
            if bg == self and self.time >= 3.5 then self.CloseSoundPlayed = true end
        end
    end

    local function Leave(box)
        local done = box.OnFinished
        box.OnFinished = nil
        if done then done() end
        box.OnFrame = function(self, delta)
            local alpha = self:GetAlpha() - delta * 2
            if alpha > 0 then return self:SetAlpha(alpha, true) end
            self:Destroy()
            if bg == self then bg = false end
        end
    end

    local function Serve()
        while waiting[1] do
            Show(table.remove(waiting, 1))
            local box, since, leaving = bg, GetSystemTimeSeconds(), false
            while bg and bg == box and not IsDestroyed(box) do
                if waiting[1] and not leaving and GetSystemTimeSeconds() - since >= least then
                    leaving = true
                    Leave(box)
                end
                WaitFrames(1)
            end
            if bg == box then bg = false end
        end
        serving = false
    end

    function CreateAnnouncement(text, goalControl, secondaryText, onFinished)
        if import('/lua/ui/dialogs/score.lua').dialog then return gameCreate(text, goalControl, secondaryText, onFinished) end
        table.insert(waiting, {text = text, goal = goalControl, second = secondaryText, done = onFinished})
        if not serving then
            serving = true
            ForkThread(Serve)
        end
    end
end
