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
for _, news in import(__thinkPlan).News do
  local path, names = news[1], news[2]
  local m = import(path)
  if not names then
    names = {}
    for k, v in m do if type(v) == 'function' then table.insert(names, k) end end
  end
  for _, n in names do
    local name = n
    if type(rawget(m, name)) == 'function' then m[name] = function(...) send(path, name, unpack(arg)) end end
  end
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
local each = rawget(import(__thinkPlan), 'Brain')
rawset(_G, '__thinkBrain', function(index, brain, name, nickname, human, civilian, own)
  if each then each(brain, own) end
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
local function order(how, a, b, args)
  for i = 1, args.n do args[i] = keep(args[i], 1) end
  nOrders = nOrders + 1
  orders[nOrders] = { how, a, b, args }
end
rawset(_G, '__thinkFlush', function()
  while nOrders > 0 do
    local list, n = orders, nOrders
    orders, nOrders = {}, 0
    for i = 1, n do
      local o = list[i]
      local ok, err = pcall(o[1], o[2], o[3], unpack(o[4]))
      if not ok then WARN('Error running lua script: (order ' .. tostring(o[3]) .. ') ' .. tostring(err)) end
    end
  end
end)
local scripted = {}
local function act(kind, names, where)
  own[kind], scripted[kind] = own[kind] or {}, scripted[kind] or {}
  where = where or own
  for _, n in names do
    local name = n
    where[kind][name] = function(self, ...) order(__thinkDo, self, name, arg) end
  end
end
act('Unit', {'SetPaused', 'SetCustomName', 'SetAutoMode', 'SetScriptBit', 'ToggleScriptBit', 'SetFireState', 'Kill', 'Destroy', 'SetProductionPerSecondMass',
  'SetProductionPerSecondEnergy', 'DetachFrom', 'SetStat', 'SetBuildRate', 'SetHealth', 'SetMaxHealth', 'SetRegenRate', 'SetSpeedMult', 'SetAccMult', 'SetTurnMult'})
act('Unit', {'EnableShield', 'DisableShield', 'OnScriptBitSet', 'OnScriptBitClear', 'OnProductionPaused', 'OnProductionUnpaused', 'UpdateStat', 'SetRotation',
  'OnTargetLocation', 'DestroyUnit', 'HideUnit'}, scripted)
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
own.Unit.HasEnhancement = function(self, name)
  for _, v in __thinkPeek('SimUnitEnhancements', self.EntityId) or {} do if v == name then return true end end
  return false
end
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
  OldBuffBlueprint(def)
  order(__thinkCall, '', 'BuffBlueprint', { def, n = 1 })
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
    m[name] = function(...) order(__thinkCall, path, name, arg) end
  end
end
there('/lua/ai/aiutilities.lua', {'SetupCheat'})
there('/lua/simutils.lua', {'TransferUnitsOwnership'})
there('/lua/sim/buff.lua', {'ApplyBuff', 'RemoveBuff'})
there('/lua/ai/sorianutilities.lua')
there('/lua/sim/commands/discharge-shields.lua', {'DischargeShields'})
-- News of the match: the function that takes it here (the mod's think.lua may put one of its own before it)
local plan = import(__thinkPlan)
local receive = rawget(plan, 'Receive')
rawset(_G, '__thinkGet', function(path, name) return receive and receive(path, name) or import(path)[name] end)
)lua";

}  // namespace moho
