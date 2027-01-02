-- FA Remastered variant of M28AI (CC BY-NC-SA 4.0, see LICENSE; M28AI by maudlin27, https://github.com/maudlin27/M28AI):
-- how M28's players think apart. The engine reads this file when a game asks for it (its src/sim/think_scripts.h says what
-- each name means): the M28 players of a team then run in a script state of their own, all teams at the same time
-- (from two teams on, in games of before FA Remastered 1.3 from three, a player without a team counting as one; at most
-- four states, which more teams share).
-- Everywhere else, and on any other engine, nothing reads it and M28 runs as always.
local A = '/mods/m28-variant/lua/AI/'

Personality = 'm28'
Elsewhere = 'adaptive'
--M28's own marks on the game's objects (M28UnitPaused, M28Team ...)
Own = 'M28'

--What the game's scripts tell M28 (the hooks of this mod)
News = {
    { A .. 'M28Events.lua' },
    { A .. 'M28Map.lua', { 'RecordResourcePoint' } },
    { A .. 'M28Chat.lua', { 'SendMessage' } },
    { A .. 'M28VariantNavAhead.lua', { 'GenerateAhead' } },
    { A .. 'M28VariantBuildCache.lua', { 'MarkFlatten', 'MarkUnitSafe', 'MarkAll', 'RegisterAttached' } },
}
--A unit's place matters to the building sites only where it stands
Still = { 'MarkUnitSafe' }

--What M28 says in the chat without FAF, which has a file of its own for it: carried out in the match. (One text and no list: a table here
--would be one more object in every game, docs/parallel-mode.md)
Match = A .. 'Steam/sorianutilities.lua'

function Load()
    for _, sFile in { 'M28Team', 'M28Land', 'M28Engineer', 'M28Air', 'M28Navy', 'M28Factory', 'M28Events' } do
        import(A .. sFile .. '.lua')
    end
end

function Brain(oBrain, bOwn)
    if not(bOwn) then rawset(oBrain, 'M28AI', false) end
end

--An engineer's report of a unit that ended in the same beat (it helped a mex whose upgrade has just taken its place): M28 counted it when it
--was first finished, and the later report changes nothing that lasts
local function OnConstructed(oEngineer, oJustBuilt)
    if IsDestroyed(oJustBuilt) then return end
    return import(A .. 'M28Events.lua').OnConstructed(oEngineer, oJustBuilt)
end

function Receive(sFile, sFunction)
    if sFunction == 'OnConstructed' then return OnConstructed end
    if sFunction == 'OnGameStart' then
        import(A .. 'M28Overseer.lua').bBeginSessionTriggered = true
    elseif sFunction == 'OnCreateBrain' then
        for _, oBrain in ArmyBrains do
            if oBrain.M28AI then import(A .. 'M28Utilities.lua').bM28AIInGame = true end
        end
    end
end
