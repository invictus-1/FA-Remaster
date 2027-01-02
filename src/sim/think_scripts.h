// The engine's own Lua texts for computer players that think apart (sim/think.h): what a think space's state is made
// ready with, and what the match's state is told. A mod's part is in its own think.lua (read as `import(__thinkPlan)`):
//   Personality    the players it thinks for: those whose AIPersonality begins with this
//   Elsewhere      what a player of another space is to a space's scripts (an AIPersonality of the game's own)
//   News           a list of { file[, names] }: functions of the mod that the game's scripts call. In the match they do
//                  nothing but hand the call over; they run in every space
//   Own            fields of the game's objects whose name begins so are the mod's own: never looked for in the match
//   Still          names of those that only concern what stands (not told of a unit that moves on the ground)
//   Load()         run in a space when it is made, before the session is known
//   Brain(b, own)  run in a space for each player: own = this space thinks for it
//   Receive(f, n)  a function to run in a space instead of the mod's own n of file f, or nil
//   Match          a file of the mod whose functions act in the match and are carried out there (its lines in the chat where the
//                  game has no file for them); only in games of order version 3, as the match gets its tables then
#pragma once

namespace moho {

inline const char kThinkLoad[] = R"lua(
local load = rawget(import(__thinkPlan), 'Load')
if load then load() end
)lua";

// In the match's state: the mod's functions the game calls hand their news to the spaces.
inline const char kThinkForward[] = R"lua(
local send = __thinkSend
local all = {}  -- (first all of them, then the change: a fault in the list changes nothing)
for _, news in import(__thinkPlan).News do
  local path, names = news[1], news[2]
  local m = import(path)
  if not names then
    names = {}
    for k, v in m do if type(v) == 'function' then table.insert(names, k) end end
  end
  for _, n in names do
    local name = n
    if type(rawget(m, name)) == 'function' then table.insert(all, { m, name, function(...) send(path, name, unpack(arg)) end }) end
  end
end
for _, f in all do f[1][f[2]] = f[3] end
-- the resource deposits and the playable area, as the match makes them (kThinkSession)
for _, n in {'CreateResourceDeposit', 'SetPlayableRect'} do
  local name, make = n, rawget(_G, n)
  rawset(_G, name, function(...)
    make(unpack(arg))
    send('', name, unpack(arg))
  end)
end
)lua";

// The session as a space's scripts read it: the map's save file (markers, areas) in ScenarioInfo.Env and the players.
inline const char kThinkSession[] = R"lua(
rawset(_G, 'ArmyBrains', {})
for _, k in {'PlatoonHandles', 'UnitGroups', 'UnitNames', 'VarTable', 'OSPlatoonCounter'} do ScenarioInfo[k] = {} end
ScenarioInfo.Env = import('/lua/scenarioenvironment.lua')
doscript('/lua/dataInit.lua')
doscript(ScenarioInfo.save, ScenarioInfo.Env)
rawset(_G, 'Scenario', ScenarioInfo.Env.Scenario)
ResetSyncTable()
-- The playable area as FAF's scripts read it (the navigation's mesh, the mod's map), when the match sets it (kThinkForward)
ScenarioInfo.MapData = {}
rawset(_G, 'SetPlayableRect', function(x0, z0, x1, z1) ScenarioInfo.MapData.PlayableRect = {x0, z0, x1, z1} end)
-- FAF's lists of the start places and of the mass and hydrocarbon points: made as the match makes them, each point when the
-- match has made its deposit; the ground itself is the match's
rawset(_G, 'CreateResourceDeposit', function() end)
if DiskGetFileInfo('/lua/sim/markerutilities.lua') then
  local ok, err = pcall(import('/lua/sim/markerutilities.lua').Setup)
  if not ok then WARN('Error running lua script: (the lists of places) ' .. tostring(err)) end
end
local each = rawget(import(__thinkPlan), 'Brain')
rawset(_G, '__thinkMinds', {})
rawset(_G, '__thinkBrain', function(index, brain, name, nickname, human, civilian, own, minds)
  __thinkMinds[index] = minds
  if each then
    local ok, err = pcall(each, brain, own)
    if not ok then WARN('Error running lua script: (Brain of ' .. __thinkPlan .. ') ' .. tostring(err)) end
  end
  brain.Army = index brain.Name = name brain.Nickname = nickname brain.Human = human brain.Civilian = civilian
  ArmyBrains[index] = brain
end)
)lua";

// A space's objects are stand-ins: what they answer, and what is an order to the match.
inline const char kThinkMake[] = R"lua(
-- A stand-in's fields and script functions come from the object's own table in the match (sim/think.cpp), except these
local own = { Unit = {}, CAiBrain = {} }  -- (HasEnhancement, IsDefeated, IsUp: asked while the match's scripts stand still)
-- What acts in the match is an order: kept here with its arguments as they are now, and carried out there when all
-- threads of this pass have run (__thinkFlush), in the order given.
local metas, twin = {}, {}
local orders, nOrders = {}, 0
local function keep(v, depth)
  if type(v) ~= 'table' or depth > 4 or twin[getmetatable(v) or 0] then return v end
  local c = {}
  for k, x in v do c[k] = keep(x, depth + 1) end
  return c
end
-- Every space hears of all units, and each acts for its own players only (and for those nobody thinks for: __thinkMinds): what the mod
-- does once to every unit of a match (a computer player's bonus) would be done by each of them otherwise.
local minds = __thinkMinds
local function anothers(x)
  if type(x) ~= 'table' or not twin[getmetatable(x) or 0] then return false end
  local army = rawget(x, 'Army')
  if not army and x.unit then army = x.unit.Army end
  return army and minds[army] == false
end
-- The orders a unit was given in this pass and that are still on their way: its queue shows them already, as it does in the match
-- right after an order (M28 reads it to see whether what it noted of a unit still stands), and a unit that was killed is dead.
-- Each order takes its own share out again when it is carried out: from then on the match shows it. A rally point is not in
-- that queue.
local given = {}  -- unit -> { clear = its own queue is emptied, the entries behind it }
local kinds = { IssueStop = 1, IssueMove = 2, IssueMoveOffFactory = 2, IssueDive = 3, IssueFormMove = 4, IssueBuildFactory = 7, IssueBuildMobile = 8,
  IssueBuildAllMobile = 8, IssueAttack = 10, IssueFormAttack = 11, IssueNuke = 12, IssueTactical = 13, IssueTeleport = 14, IssueGuard = 15,
  IssueFactoryAssist = 15, IssuePatrol = 16, IssueFerry = 17, IssueFormPatrol = 18, IssueReclaim = 19, IssueRepair = 20, IssueCapture = 21,
  IssueTransportLoad = 22, IssueTransportUnload = 24, IssueTeleportToBeacon = 24, IssueTransportUnloadSpecific = 25, IssueUpgrade = 27,
  IssueScript = 28, IssueKillSelf = 30, IssueDestroySelf = 31, IssueSacrifice = 32, IssuePause = 33, IssueOverCharge = 34,
  IssueAggressiveMove = 35, IssueFormAggressiveMove = 36, IssueToUnitMove = 2, IssueToUnitMoveOffFactory = 2, IssueToUnitStop = 1,
  IssueClearCommands = 0, IssueToUnitClearCommands = 0 }  -- (the command's number: commands.h, CommandType; 0: the queue is emptied)
-- what the order will show in its units' queues, and the shares it takes out again: { a unit's list, how many }
local function queue(name, args)
  local kind, units = kinds[name], args[1]
  if not kind or type(units) ~= 'table' then return end
  if string.sub(name, 1, 11) == 'IssueToUnit' then units = { units } end
  local shares = {}
  local function add(u, e, n)
    local g = given[u]
    if not g then g = { n = 0 } given[u] = g end
    for _ = 1, n do
      g.n = g.n + 1
      g[g.n] = e
    end
    table.insert(shares, { g, n })
  end
  local e, n = { commandType = kind, x = 0, y = 0, z = 0 }, 1
  local at, bp = args[2], args[3]
  if type(at) == 'string' then
    e.blueprintId = at
  elseif type(at) == 'table' then
    if twin[getmetatable(at) or 0] then
      e.target = at
      local p = at:GetPosition()
      if p then e.x, e.y, e.z = p[1], p[2], p[3] end
    elseif type(at[1]) == 'number' then
      e.x, e.y, e.z = at[1], at[2], at[3]
    end
    if type(bp) == 'string' then e.blueprintId = bp end
  end
  if kind == 7 and type(bp) == 'number' and bp > 1 then n = bp end
  local any
  for i, u in units do
    if type(i) == 'number' and type(u) == 'table' and twin[getmetatable(u) or 0] and not anothers(u) then
      any = true
      if kind == 0 then
        local g = { clear = true, n = 0 }
        given[u] = g
        table.insert(shares, { g, 0 })
      else
        add(u, e, n)
      end
    end
  end
  if any and kind == 22 and e.target and not anothers(e.target) then  -- (the transport gets the same command)
    add(e.target, e, 1)
  end
  return shares
end
local function carried(shares)
  for _, share in shares do
    local g = share[1]
    if g.dead then
      if not g.dead:BeenDestroyed() then rawset(g.dead, 'Dead', nil) end  -- (one that has ended meanwhile stays dead)
    elseif share[2] == 0 then
      g.clear = nil
    else
      for i = 1, g.n do g[i] = g[i + share[2]] end
      g.n = g.n - share[2]
    end
  end
end
local function order(how, a, b, args, shares)
  for i = 1, args.n do args[i] = keep(args[i], 1) end
  nOrders = nOrders + 1
  orders[nOrders] = { how, a, b, args, shares }
end
-- The buffs a mod makes itself (BuffBlueprint, below): name -> as the match has it (false: not yet). A script may change its
-- buff's fields afterwards: every pass compares, and the match gets it anew before the orders that use it.
local buffs = {}
local function same(a, b)
  if type(a) ~= 'table' or type(b) ~= 'table' then return a == b end
  for k, v in a do if not same(v, b[k]) then return false end end
  for k in b do if a[k] == nil then return false end end
  return true
end
local paused, enginePaused = {}, nil  -- (units paused or not in this pass, the order still on its way: IsPaused says so already)
rawset(_G, '__thinkFlush', function()
  if next(paused) then paused = {} end
  for name, sent in buffs do
    if not same(Buffs[name], sent) then
      buffs[name] = keep(Buffs[name], 1)
      local ok, err = pcall(__thinkCall, '', 'BuffBlueprint', buffs[name])
      if not ok then WARN('Error running lua script: (buff ' .. name .. ') ' .. tostring(err)) end
    end
  end
  while nOrders > 0 do
    local list, n = orders, nOrders
    orders, nOrders = {}, 0
    for i = 1, n do
      local o = list[i]
      if o[5] then carried(o[5]) end
      local ok, err = pcall(o[1], o[2], o[3], unpack(o[4]))
      if not ok then WARN('Error running lua script: (order ' .. tostring(o[3]) .. ') ' .. tostring(err)) end
    end
  end
  given = {}
  if next(paused) then paused = {} end  -- (news an order gave rise to)
end)
local scripted = {}
local waits = { HideUnit = true, DestroyUnit = true }  -- (the script functions among these that wait)
local function act(kind, names, where)
  own[kind], scripted[kind] = own[kind] or {}, scripted[kind] or {}
  where = where or own
  for _, n in names do
    local name = n
    local how = waits[name] and __thinkDoThread or __thinkDo
    where[kind][name] = function(self, ...) if not anothers(self) then order(how, self, name, arg) end end
  end
end
act('Unit', {'SetPaused', 'SetCustomName', 'SetAutoMode', 'SetScriptBit', 'ToggleScriptBit', 'SetFireState', 'Kill', 'Destroy', 'SetProductionPerSecondMass',
  'SetProductionPerSecondEnergy', 'DetachFrom', 'SetStat', 'SetBuildRate', 'SetHealth', 'SetMaxHealth', 'SetRegenRate', 'SetSpeedMult', 'SetAccMult', 'SetTurnMult', 'ForceAltFootprint'})
act('Unit', {'EnableShield', 'DisableShield', 'OnScriptBitSet', 'OnScriptBitClear', 'OnProductionPaused', 'OnProductionUnpaused', 'UpdateStat', 'SetRotation',
  'OnTargetLocation', 'DestroyUnit', 'HideUnit', 'Open', 'DoUnitCallbacks', 'InvisState'}, scripted)
act('UnitWeapon', {'SetTargetingPriorities', 'SetTargetGround', 'SetTargetEntity', 'ResetTarget', 'SetEnabled'})
act('UnitWeapon', {'SetWeaponPriorities', 'SetAutoOvercharge'}, scripted)
act('CAiBrain', {'GiveResource', 'TakeResource', 'AssignUnitsToPlatoon', 'SetCurrentPlan', 'GiveStorage', 'SetResourceSharing'})
act('CAiNavigatorImpl', {'SetGoal', 'AbortMove', 'SetSpeedThroughGoal', 'SetDestUnit'})
for k, v in _G do
  if type(k) == 'string' and (type(v) == 'function' or type(v) == 'cfunction') and string.sub(k, 1, 5) == 'Issue' then
    local name = k
    rawset(_G, name, function(...) order(__thinkCall, '', name, arg, queue(name, arg)) end)
  end
end
-- (the engine's other functions that change the match)
for _, n in {'Warp', 'SetAlliance', 'SetArmyUnitCap'} do
  local name = n
  rawset(_G, name, function(...) order(__thinkCall, '', name, arg) end)
end
-- Of the engine's other functions only the questions, by their first word or by name: every other one could change the match, draw from its
-- random stream or fill something the match keeps, and is refused while the spaces think
local asks = {}
for _, n in {'Get', 'Is', 'Been', 'Has', 'Num', 'Reached', 'At', 'Following', 'Platoon', 'Calculate', 'Check', 'Weapon', 'Test', 'Entity',
  'CanBuild', 'CanBuildStructureAt', 'CanBuildPlatoon', 'CanFormPlatoon', 'FindPlaceToBuild', 'FindUpgradeBP', 'FindClosestArmyWithBase', 'CanConsiderFormingPlatoon',
  'ArmyGetHandicap', 'ArmyIsCivilian', 'ArmyIsOutOfGame', 'ListArmies', 'OkayToMessWithArmy', 'SessionIsReplay', 'ShouldCreateInitialArmyUnits',
  'EconomyEventIsDone', 'ParseEntityCategory', 'SecondsPerTick', 'SelectedUnit', 'DebugGetSelection', 'EnumColorNames',
  'Dirname', 'Basename', 'FileCollapsePath', 'DiskFindFiles', 'DiskGetFileInfo', 'DiskToLocal', 'StringJoin', 'DrawCircle', 'DrawLine', 'DrawLinePop',
  'Sound', 'RPCSound', 'Rect', 'Vector', 'Vector2', 'VAdd', 'VDiff', 'VDist2', 'VDist2Sq', 'VDist3', 'VDist3Sq', 'VDot', 'VMult', 'VPerpDot',
  'EulerToQuaternion', 'OrientFromDir', 'MinLerp', 'MinSlerp', 'MATH_IRound', 'MATH_Lerp', 'STR_GetTokens', 'STR_Utf8Len', 'STR_Utf8SubString', 'STR_itox', 'STR_xtoi',
  'Random', 'LOG', 'WARN', 'SPEW', 'Trace', 'CreatePrefetchSet',
  'CurrentThread', 'ForkThread', 'KillThread', 'ResumeThread', 'SuspendCurrentThread', 'WaitFor', 'WaitTicks'} do asks[n] = true end
local function question(n)
  local _, _, w = string.find(n, '^(%u%l+)')
  return asks[n] or w and asks[w] or string.find(n, '^[%l_]') and string.sub(n, 1, 3) ~= '_c_'  -- (Lua's own, and ours)
end
local function refuse(to, from)
  local names = {}
  for n, f in from do
    if type(n) == 'string' and type(f) == 'cfunction' and rawget(to, n) == (to == from and f or nil) and not question(n) then table.insert(names, n) end
  end
  for _, n in names do
    local name, told = n, false
    rawset(to, name, function()
      if not told then WARN('Error running lua script: ' .. name .. ' has no version for players that think apart: left out') end
      told = true
    end)
  end
end
refuse(_G, _G)
-- (a killed unit is dead at once for the scripts that go on in this pass)
for _, n in {'Kill', 'Destroy'} do
  local name = n
  own.Unit[name] = function(self, ...)
    if anothers(self) then return end
    local alive = rawget(self, 'Dead') == nil
    if alive then rawset(self, 'Dead', true) end
    order(__thinkDo, self, name, arg, alive and { { { dead = self }, 0 } } or nil)
  end
end
local orderPaused = own.Unit.SetPaused
own.Unit.SetPaused = function(self, on) if anothers(self) then return end paused[self] = on and true or false orderPaused(self, on) end
own.Unit.IsPaused = function(self)
  if paused[self] ~= nil then return paused[self] end
  return enginePaused(self)
end
own.Unit.HasEnhancement = function(self, name)
  for _, v in __thinkPeek('SimUnitEnhancements', self.EntityId) or {} do if v == name then return true end end
  return false
end
own.Unit.GetHealthPercent = function(self) return self:GetHealth() / self.Blueprint.Defense.MaxHealth end
own.CAiBrain.IsDefeated = function(self)
  local s = self.Status
  return s == 'Defeat' or s == 'Recalled' or ArmyIsOutOfGame(self:GetArmyIndex())
end
own.Shield = {
  IsOn = function(self) return __thinkSame(self, 'IsOn', 'OnState') end,
  IsUp = function(self) return self:IsOn() and self.Enabled end,
}
own.UnitWeapon = { GetAimManipulator = function(self) return self.AimControl end }
act('CAiBrain', {'CreateBrainShared'}, scripted)
local queueNow, engineIdle = import('/lua/sim/Unit.lua').Unit.GetCommandQueue, nil
own.Unit.GetCommandQueue = function(self)
  local g = given[self]
  if not g or g.n == 0 and not g.clear then return queueNow(self) end
  local q = not g.clear and queueNow(self) or {}
  for i = 1, g.n do table.insert(q, g[i]) end
  return q
end
own.Unit.IsIdleState = function(self)
  local g = given[self]
  return not g and engineIdle(self) or g and g.n == 0 and (g.clear or engineIdle(self)) or false
end
for _, k in {'GetListOfUnits', 'GetUnitsAroundPoint'} do own.CAiBrain[k] = import('/lua/aibrain.lua').AIBrain[k] end
-- (engine functions such players call all the time: from the kind's own table, without asking the match which one it is; a class whose
-- script has replaced one: __thinkScripted)
local often = {
  Unit = {'BeenDestroyed', 'GetAIBrain', 'GetPosition', 'IsUnitState', 'GetFractionComplete', 'GetBlueprint', 'GetHealth', 'GetMaxHealth', 'GetWorkProgress'},
  Prop = {'BeenDestroyed'},
  CAiBrain = {'CanBuildStructureAt', 'GetArmyIndex', 'GetEconomyStored', 'GetEconomyStoredRatio'},
}
rawset(_G, '__thinkMake', function(t, kind, class)
  local meta = metas[kind]
  if not meta then
    if kind == 'Unit' then enginePaused, engineIdle = rawget(class, 'IsPaused'), rawget(class, 'IsIdleState') end
    own[kind] = own[kind] or {}
    refuse(own[kind], class)
    if often[kind] then
      local mine = own[kind] or {}
      own[kind] = mine
      local names = {}
      for _, n in often[kind] do
        if not mine[n] and rawget(class, n) then mine[n] = rawget(class, n) table.insert(names, n) end
      end
      often[kind] = names
    end
    meta = { __index = __thinkIndex(class, own[kind] or {}, scripted[kind] or {}) }
    metas[kind] = meta
    twin[meta] = true
  end
  setmetatable(t, meta)
  if often[kind] then __thinkScripted(t, often[kind]) end
  if kind == 'Unit' then
    local bp = t:GetBlueprint()
    t.EntityId = t:GetEntityId() t.UnitId = bp.BlueprintId t.Blueprint = bp t.Army = t:GetArmy()
  elseif kind == 'UnitWeapon' or kind == 'Projectile' then
    t.Blueprint = t:GetBlueprint()
  elseif kind == 'CAiBrain' then
    t.Army = t:GetArmyIndex()
  end
end)
-- the game functions that act in the match
rawset(_G, '__thinkGone', function(t)
  local kind = t.UnitId and 'Unit' or t.CachePosition and 'Prop' or 'Projectile'
  if metas[kind] then setmetatable(t, metas[kind]) end
end)
local OldBuffBlueprint = rawget(_G, 'BuffBlueprint')
if OldBuffBlueprint then
rawset(_G, 'BuffBlueprint', function(def)
  local name = OldBuffBlueprint(def)
  if name and not __thinkPeek('Buffs', name) then buffs[name] = false end
  return name
end)
end
local function there(path, names)
  if not DiskGetFileInfo(path) then return end  -- (the plain game has not all of them)
  local m = import(path)
  if not names then
    names = {}
    for k, v in m do if type(v) == 'function' then table.insert(names, k) end end
  end
  for _, n in names do
    local name = n
    m[name] = function(...) if not anothers(arg[1]) then order(__thinkCall, path, name, arg) end end
  end
end
there('/lua/ai/aiutilities.lua', {'SetupCheat'})
there('/lua/simutils.lua', {'TransferUnitsOwnership'})
there('/lua/sim/buff.lua', {'ApplyBuff', 'RemoveBuff'})
there('/lua/ai/sorianutilities.lua')
there('/lua/sim/commands/discharge-shields.lua', {'DischargeShields'})
-- Pings on the map: a mark's number is known once the match has set it (GetPingID right after SpawnPing gives a promise of it,
-- which UpdateMarker redeems)
if DiskGetFileInfo('/lua/simping.lua') then
  local path = '/lua/simping.lua'
  local m, last = import(path), {}
  there(path, {'OnArmyChange'})
  m.SpawnPing = function(data)
    local mark = {}
    setmetatable(mark, { __sub = function() return mark end })
    last[data.Owner] = mark
    order(function(_, _, d)
      __thinkCall(path, 'SpawnPing', d)
      local free = d.Marker and __thinkCall(path, 'GetPingID', d.Owner)
      mark.id = free and free - 1
    end, '', 'SpawnPing', { data, n = 1 })
  end
  m.GetPingID = function(owner) return last[owner] end
  m.UpdateMarker = function(data)
    local mark = data.ID
    order(function(_, _, d)
      if type(mark) == 'table' then d.ID = mark.id end
      if d.ID then __thinkCall(path, 'UpdateMarker', d) end
    end, '', 'UpdateMarker', { data, n = 1 })
  end
end
-- News of the match: the function that takes it here (the mod's think.lua may put one of its own before it)
local plan = import(__thinkPlan)
local ours = rawget(_G, 'Remastered')
if ours and (ours.OrderVersion or 0) >= 3 and rawget(plan, 'Match') then there(plan.Match) end
local receive = rawget(plan, 'Receive')
rawset(_G, '__thinkGet', function(path, name)
  if path == '' then return rawget(_G, name) end
  return receive and receive(path, name) or import(path)[name]
end)
)lua";

}  // namespace moho
