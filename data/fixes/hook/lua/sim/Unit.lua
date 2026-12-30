-- FA Remastered, the engine's script fixes (docs/deviations.md, "The movement event, the same with less work"). Joined
-- to the end of /lua/sim/Unit.lua when Sim::fixes is on; never in the playback of the original's replays.
--
-- In a large battle some 300 units a beat start, stop or change their pace, and each tells its script. Two parts of
-- what the script then does came out the same every time, and are kept here instead of worked out again:
--   1. which effects (dust, wash, exhaust) a unit's blueprint gives it on the ground it stands on;
--   2. that its weapons have nothing to do while it stays in motion (they act only when it starts or stops).
-- The same effects are made, in the same order, at the same bones; the same sounds are played. Each part stands in
-- only for the very function it was written for (Remastered.CodeOf: a sum of its code), so that another version of the
-- game, or a mod's own function, runs as it is.
do
    local Native = rawget(_G, 'Remastered')
    local CodeOf = Native and Native.CodeOf

    if CodeOf and CodeOf(Unit.CreateTerrainTypeEffects) == '5363f9b477b85071'
        and CodeOf(Unit.GetTerrainTypeEffects) == '175611b24087b0b1' then

        local FAFCreate = Unit.CreateTerrainTypeEffects
        local FAFGet = Unit.GetTerrainTypeEffects
        local AddToBag = TrashAdd
        local DefaultGround = DefaultTerrainType

        -- the blueprint's effect groups -> the ground's type -> a plan: which call it is for (fx, layer, suffix) and, six
        -- values an effect: bone, emitter, scale (or false), offset x (or false), y, z
        local Plans = {}

        -- nil when anything is not as expected: FAF's own function then does it, with its warnings and errors
        local function MakePlan(groups, fx, layer, suffix, ground)
            local here = ground[fx] and ground[fx][layer]
            local default = DefaultGround[fx] and DefaultGround[fx][layer]
            if not here or not default then
                return nil
            end
            local plan = { fx = fx, layer = layer, suffix = suffix, count = 0 }
            local at = 0
            for _, group in groups do
                local kind = group.Type
                if not kind or table.empty(group.Bones) then
                    return nil
                end
                if suffix then
                    kind = kind .. suffix
                end
                local effects = here[kind] or default[kind]
                if effects then
                    local scale = group.Scale
                    if not scale or scale == 1 then
                        scale = false
                    end
                    local x, y, z = false, 0, 0
                    local offset = group.Offset
                    if offset then
                        x, y, z = offset[1] or 0, offset[2] or 0, offset[3] or 0
                        if x == 0 and y == 0 and z == 0 then
                            x = false
                        end
                    end
                    for _, bone in group.Bones do
                        for _, effect in effects do
                            plan[at + 1], plan[at + 2], plan[at + 3] = bone, effect, scale
                            plan[at + 4], plan[at + 5], plan[at + 6] = x, y, z
                            at = at + 6
                            plan.count = plan.count + 1
                        end
                    end
                end
            end
            return plan
        end

        Unit.CreateTerrainTypeEffects = function(self, groups, fx, layer, suffix, bag, terrainType)
            if terrainType or not groups or self.GetTerrainTypeEffects ~= FAFGet then
                return FAFCreate(self, groups, fx, layer, suffix, bag, terrainType)
            end
            -- (GetPosition, as FAF's: a unit has one table for its position, and scripts that keep it count on its being
            -- brought up to date here: the commander's way home in AIBehaviors.lua, a bomber's second bomb)
            local position = self:GetPosition()
            local ground = GetTerrainType(position[1], position[3])
            local plans = Plans[groups]
            if not plans then
                plans = {}
                Plans[groups] = plans
            end
            local plan = plans[ground]
            if not plan or plan.fx ~= fx or plan.layer ~= layer or plan.suffix ~= suffix then
                plan = MakePlan(groups, fx, layer, suffix, ground)
                if not plan then
                    return FAFCreate(self, groups, fx, layer, suffix, bag, terrainType)
                end
                plans[ground] = plan
            end
            local army = self.Army
            local make = CreateAttachedEmitter
            local at = 1
            for _ = 1, plan.count do
                local emitter = make(self, plan[at], army, plan[at + 1])
                local scale, x = plan[at + 2], plan[at + 3]
                if scale then
                    emitter:ScaleEmitter(scale)
                end
                if x then
                    emitter:OffsetEmitter(x, plan[at + 4], plan[at + 5])
                end
                if bag then
                    AddToBag(bag, emitter)
                end
                at = at + 6
            end
        end
    end

    local HorzCode = CodeOf and CodeOf(Unit.OnMotionHorzEventChange)
    -- (FAF 3841's: the same, but it notes the new state first, for the sound after a change of layer)
    local NotesState = HorzCode == '1726bbe5f9a7df3f'
    if HorzCode == '098493a515dcc7c4' or NotesState then
        local FAFHorz = Unit.OnMotionHorzEventChange

        -- a weapon's function for this event -> true when it does nothing unless the unit starts or stops: the empty one
        -- of /lua/sim/weapon.lua, or the projectile weapons' one, which calls that and looks for 'Stopped'
        local Quiet = {}
        local Nothing = '09a702dbf3b8d60e'
        local function IsQuiet(f)
            if not f then
                return false
            end
            local quiet = Quiet[f]
            if quiet == nil then
                local code = CodeOf(f)
                quiet = code == Nothing or (code == 'b21238947b10f639' and
                    CodeOf(import("/lua/sim/weapon.lua").Weapon.OnMotionHorzEventChange) == Nothing)
                Quiet[f] = quiet
            end
            return quiet
        end

        Unit.OnMotionHorzEventChange = function(self, new, old)
            if old == 'Stopped' or new == 'Stopped' then
                return FAFHorz(self, new, old)
            end
            if self.Dead then
                return
            end
            local quiet = self.WeaponsQuietInMotion
            if quiet == nil then
                -- (anything missing: FAF's function then meets it in its own place)
                local weapons, count = self.WeaponInstances, self.WeaponCount
                quiet = weapons and count and true or false
                for k = 1, quiet and count or 0 do
                    if not IsQuiet(weapons[k] and weapons[k].OnMotionHorzEventChange) then
                        quiet = false
                    end
                end
                self.WeaponsQuietInMotion = quiet
            end
            if not quiet then
                return FAFHorz(self, new, old)
            end
            if NotesState then
                self.HorzMotionState = new
            end
            if new == 'Stopping' then
                if not self:PlayUnitSound('StopMove' .. self.Layer) then
                    self:PlayUnitSound('StopMove')
                end
                self:StopUnitAmbientSound()
            end
            if self.MovementEffectsExist then
                self:UpdateMovementEffectsOnMotionEventChange(new, old)
            end
        end
    end
end

-- A hit on a unit that is dead already and has no health left (docs/deviations.md, "Hits on the dead"). When many
-- aircraft come down close together, each crash strikes every other dead one lying there, and each of those hits ran the
-- whole script of a hit: 300 fighters on one spot cost a quarter of a second in one beat. Nothing comes of such a hit: the
-- health stays 0 and the engine kills nothing twice. Left out here. 'Reclaimed' still goes through (it takes the unit away),
-- and so does a hit on a unit for whose hits somebody waits (a mission's call at a share of its health).
do
    local Hit = Unit.OnDamage
    local function OnDamage(self, instigator, amount, vector, damageType)
        if self.Dead and damageType ~= 'Reclaimed' and self:GetHealth() <= 0 then
            local waiting = self.EventCallbacks and self.EventCallbacks.OnDamaged
            if not waiting or not next(waiting) then
                return
            end
        end
        return Hit(self, instigator, amount, vector, damageType)
    end
    -- (the class's own table for itself, its __spec for the classes made from it)
    Unit.OnDamage = OnDamage
    if Unit.__spec then
        Unit.__spec.OnDamage = OnDamage
    end
end
