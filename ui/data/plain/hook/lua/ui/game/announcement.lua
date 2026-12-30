-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- Announcements that come close together are all shown, one after the other: in the original a third one took the second's
-- place while the first still faded, and what hung on the second (a finished objective's icon going away) never happened.
-- One waits at least a second and a half for its turn to end when others wait behind it. And the closing sound starts once.
-- Two of them are not like the rest (RemasterNext, set by tabs.lua's hook): the player's own result goes before what still
-- waits, and "Paused" / "Resumed" takes the place of one that waits, since only the last one is true.
RemasterNext = false
do
    local gameCreate = CreateAnnouncement
    local waiting, serving = {}, false
    local shown = false  -- (what the box on the screen says)
    local least = 1.5

    -- What the announcement flies out of and back into: at the goal's place, and where it last was once the goal is gone
    -- (the original read a control that was not there any more, in every frame); the middle above when there is none, or
    -- while it has no place yet (an objective is announced as it is made, before it gets its place in the row).
    local function Goal(goal)
        local frame = GetFrame(0)
        local group = Group(frame)
        group:DisableHitTest()
        local last = {Left = frame.Left() + frame.Width() / 2, Top = frame.Top() + 60, Width = 0, Height = 0}
        local function Look()
            if not goal or IsDestroyed(goal) then return last end
            local placed, left, top, width, height = pcall(function() return goal.Left(), goal.Top(), goal.Width(), goal.Height() end)
            if placed then last, group.placed = {Left = left, Top = top, Width = width, Height = height}, true end
            return last
        end
        group.Follow = function()
            for name in {Left = 1, Top = 1, Width = 1, Height = 1} do
                local side = name
                group[side]:Set(function() return Look()[side] end)
            end
        end
        group.Follow()
        return group
    end

    local function Show(one)
        local goal = Goal(one.goal)
        one.stand = goal
        shown = one
        local ok, why = pcall(gameCreate, one.text, goal, one.second, one.done)
        if not ok then
            WARN("FA Remastered: an announcement was not shown: " .. tostring(why))
            if bg then
                bg:Destroy()
                bg = false
            end
            if one.done then pcall(one.done) end
            goal:Destroy()
            return
        end
        local box = bg
        if not box then return end
        local gameFrame = box.OnFrame
        box.OnFrame = function(self, delta)
            if one.goal and not goal.placed and not IsDestroyed(goal) then goal.Follow() end  -- (it may have its place by now)
            gameFrame(self, delta)
            if bg == self and self.time >= 3.5 then self.CloseSoundPlayed = true end
        end
    end

    local function Leave(box)
        local done = box.OnFinished
        box.OnFinished = nil
        if done then pcall(done) end
        box.OnFrame = function(self, delta)
            local alpha = self:GetAlpha() - delta * 2
            if alpha > 0 then return self:SetAlpha(alpha, true) end
            self:Destroy()
            if bg == self then bg = false end
        end
    end

    local function Serve()
        while waiting[1] do
            local one = table.remove(waiting, 1)
            Show(one)
            local box, since, leaving = bg, GetSystemTimeSeconds(), false
            while bg and bg == box and not IsDestroyed(box) do
                if waiting[1] and not leaving and GetSystemTimeSeconds() - since >= least then
                    leaving = true
                    Leave(box)
                end
                WaitFrames(1)
            end
            if bg == box then bg = false end
            shown = false
            if one.stand and not IsDestroyed(one.stand) then one.stand:Destroy() end
        end
        serving = false
    end

    function CreateAnnouncement(text, goalControl, secondaryText, onFinished)
        if import('/lua/ui/dialogs/score.lua').dialog then return gameCreate(text, goalControl, secondaryText, onFinished) end
        local one, kind = {text = text, goal = goalControl, second = secondaryText, done = onFinished, kind = RemasterNext}, RemasterNext
        RemasterNext = false
        local at = table.getn(waiting) + 1
        if kind == 'own' then
            at = 1
        elseif kind == 'pause' then
            for i, other in waiting do
                if other.kind == 'pause' then
                    table.remove(waiting, i)
                    at = i
                    break
                end
            end
        end
        -- (paused, resumed, paused in a second: the box that says "Paused" is still there)
        if kind == 'pause' and shown and shown.kind == 'pause' and shown.text == text and shown.second == secondaryText then return end
        table.insert(waiting, at, one)
        if not serving then
            serving = true
            ForkThread(Serve)
        end
    end
end
