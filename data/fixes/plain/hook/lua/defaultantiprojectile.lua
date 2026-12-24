-- FA Remastered, the engine's script fixes for the game's files without FAF (docs/deviations.md, "Without FAF"): the
-- field that turns missiles back (the Loyalist) went out for good when the missile it had just caught was gone at once.
do
    local caught = MissileRedirect.RedirectingState.Main
    local function Main(self)
        if not self:BeenDestroyed() and (not self.EnemyProj or self.EnemyProj:BeenDestroyed()) and self.Owner and not self.Owner:IsDead() then
            ChangeState(self, self.WaitingState)
            return
        end
        caught(self)
    end
    local seen = {}
    local function Give(class)
        if seen[class] then return end
        seen[class] = true
        if rawget(class, 'Main') == caught then class.Main = Main end
        local spec = rawget(class, '__spec')        -- (what classes made from it later will copy)
        if spec and rawget(spec, 'Main') == caught then spec.Main = Main end
        for _, v in class do
            if type(v) == 'table' and getmetatable(v) == State then Give(v) end
        end
    end
    Give(MissileRedirect)
end
