-- FA Remastered: our own AI in the lobby's list of AIs (this file is a hook: the program reads it after the game's
-- /lua/ui/lobby/aitypes.lua, which stays as it is). Its four skills (Chris, docs/ai-design-goals.md: Recruit,
-- Veteran, Commander, Supreme Commander) and each one's cheating twin, by the keys the engine's AI knows
-- (data/ai/hook/lua/aibrains/index.lua: remastered_<skill> and remastered_<skill>_cheat; the simulation mounts its
-- folder only in a game where an army plays one of them). First in the list, the game's own and the mods' AIs after
-- them as before. Personality, aggression, economy and teacher mode are per-slot options (our lobby.lua hook).
-- It is not finished: only the command line's word /ownAi offers it (Chris, 2026-12-05: "leave only m28 and then later
-- ship our ai once its ready"). Without it M28AI stands first, and a slot kept from an older game with our AI gets
-- another (RemasterOfferedAI). Replays and saved games with it play as before: they do not ask this list.
do
    local own = HasCommandLineArg('/ownAi')
    local skills = {  -- [texts]
        { key = 'recruit', name = 'Remastered AI: Recruit', cheat = 'Remastered AIx: Recruit' },
        { key = 'veteran', name = 'Remastered AI: Veteran', cheat = 'Remastered AIx: Veteran' },
        { key = 'commander', name = 'Remastered AI: Commander', cheat = 'Remastered AIx: Commander' },
        { key = 'supreme', name = 'Remastered AI: Supreme Commander', cheat = 'Remastered AIx: Supreme Commander' },
    }
    local RemasterGameGetAItypes = GetAItypes
    function GetAItypes()
        local game = RemasterGameGetAItypes()
        local list, after = {}, {}
        if own then
            for _, skill in skills do
                table.insert(list, { key = 'remastered_' .. skill.key, name = skill.name })
            end
            for _, skill in skills do
                table.insert(list, { key = 'remastered_' .. skill.key .. '_cheat', name = skill.cheat })
            end
        end
        for _, entry in game do
            if not own and type(entry.key) == 'string' and string.sub(entry.key, 1, 5) == 'm28ai' then
                table.insert(list, entry)
            else
                table.insert(after, entry)
            end
        end
        for _, entry in after do table.insert(list, entry) end
        return list
    end

    -- the AI a slot gets for the key asked for, and its name: the same one, but M28AI, else the game's Adaptive, for
    -- one of ours while they are not offered (a game set up again after a match, played with an older version of ours)
    function RemasterOfferedAI(key, name)
        if own or type(key) ~= 'string' or string.sub(key, 1, 11) ~= 'remastered_' then return key, name end
        local cheats = string.sub(key, -6) == '_cheat' and 'cheat' or ''
        local list = GetAItypes()
        for _, want in { 'm28ai' .. cheats, 'adaptive' .. cheats } do
            for _, entry in list do
                if entry.key == want then return want, LOC(entry.name) end
            end
        end
        return 'adaptive' .. cheats, LOC('<LOC lobui_0368>AI: Adaptive')
    end
end
