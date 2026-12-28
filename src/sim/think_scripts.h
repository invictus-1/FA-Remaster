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
local function order(how, a, b, args)
  for i = 1, args.n do args[i] = keep(args[i], 1) end
  nOrders = nOrders + 1
  orders[nOrders] = { how, a, b, args }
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
      local ok, err = pcall(o[1], o[2], o[3], unpack(o[4]))
      if not ok then WARN('Error running lua script: (order ' .. tostring(o[3]) .. ') ' .. tostring(err)) end
    end
  end
  if next(paused) then paused = {} end  -- (news an order gave rise to)
end)
local scripted = {}
local function act(kind, names, where)
  own[kind], scripted[kind] = own[kind] or {}, scripted[kind] or {}
  where = where or own
  for _, n in names do
    local name = n
    where[kind][name] = function(self, ...) if not anothers(self) then order(__thinkDo, self, name, arg) end end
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
    rawset(_G, name, function(...) order(__thinkCall, '', name, arg) end)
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
for _, n in {'Get', 'Is', 'Been', 'Has', 'Find', 'Num', 'Reached', 'At', 'Following', 'Platoon', 'Calculate', 'Check', 'Weapon', 'Test', 'Entity',
  'CanFire', 'CanBuild', 'CanBuildStructureAt', 'CanBuildPlatoon', 'CanAttackTarget', 'CanFormPlatoon', 'CanConsiderFormingPlatoon',
  'ArmyGetHandicap', 'ArmyIsCivilian', 'ArmyIsOutOfGame', 'ListArmies', 'OkayToMessWithArmy', 'CheatsEnabled', 'SessionIsReplay', 'ShouldCreateInitialArmyUnits',
  'EconomyEventIsDone', 'ParseEntityCategory', 'SpecFootprints', 'SecondsPerTick', 'SelectedUnit', 'DebugGetSelection', 'EnumColorNames',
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
own.Unit.GetCommandQueue = import('/lua/sim/Unit.lua').Unit.GetCommandQueue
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
    if kind == 'Unit' then enginePaused = rawget(class, 'IsPaused') end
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
local receive = rawget(plan, 'Receive')
rawset(_G, '__thinkGet', function(path, name) return receive and receive(path, name) or import(path)[name] end)
)lua";

}  // namespace moho
