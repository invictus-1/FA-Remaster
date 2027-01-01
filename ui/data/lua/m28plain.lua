-- FA Remastered without FAF (ours): M28AI in the skirmish setup, as two computer players of its own beside the game's. The mod (our
-- variant, mods/m28-variant; the program mounts it) is never chosen in the mods window and never noted in a profile: it goes into a
-- match exactly when a place has one of the two. Asked by ui/data/plain/hook/lua/ui/lobby/lobby.lua; a skirmish on this PC only (over
-- the network the others would need the same program).
-- The two keys are the variant's (mods/m28-variant/hook/lua/aibrain.lua); the game's own easy and medium stay the game's.
local kUid = '0d29f3a8-74a8-4458-ad1e-a1609bca6973'
local kinds = {  -- (the names as with FAF, in every language)
    { key = 'm28ai', name = 'AI: M28 Adaptive' },
    { key = 'm28aie', name = 'AI: M28 Easy' },
}

-- The mod as the game's list has it, nil where it is not here.
function Mod()
    return import('/lua/mods.lua').AllMods()[kUid]
end

-- The two stand first in the game's list of computer players, or are not in it. The list's table stays the same one: others hold it.
function Offer(types, on)
    for i = table.getn(types), 1, -1 do
        for _, kind in kinds do
            if types[i] and types[i].key == kind.key then table.remove(types, i) end
        end
    end
    if not on or not Mod() then return false end
    for i, kind in ipairs(kinds) do table.insert(types, i, kind) end
    return true
end

-- Whether one of the two plays. `players`: the setup's places.
function Plays(players)
    for _, player in players or {} do
        if not player.Human then
            for _, kind in kinds do
                if player.AIPersonality == kind.key then return true end
            end
        end
    end
    return false
end

-- The match's mods with M28AI among them, once.
function With(mods)
    local m28 = Mod()
    for _, mod in mods do
        if mod.uid == kUid then return mods end
    end
    if m28 then table.insert(mods, m28) end
    return mods
end

-- M28AI's own choices, which its lobby page offers with FAF: each as that page has it at first (without them it plays another way).
-- What the setup has itself, such as the unit cap, stays the player's. Taken out again when M28AI does not play.
local given = {}
function Choices(options, plays)
    for key in given do options[key] = nil end
    given = {}
    local m28 = plays and Mod()
    local file = m28 and m28.location .. '/lua/AI/LobbyOptions/lobbyoptions.lua'
    if not file or not DiskGetFileInfo(file) then return end
    local page = {}
    doscript(file, page)
    for _, option in ipairs(page.AIOpts or {}) do
        local value = option.values[option.default]
        if type(value) == 'table' then value = value.key end
        if option.key == 'M28CombinedArmy' then value = 5 end  -- (off as on its page, and no button for it on the player's units)
        if options[option.key] == nil then options[option.key], given[option.key] = value, true end
    end
    -- (from three teams of it on, its teams would think side by side: with FAF that is proven, without it not yet)
    if options.RemasterThinkApart == nil then options.RemasterThinkApart, given.RemasterThinkApart = 'off', true end
end

-- Is it in the match that runs? (asked at each beat that brings a line)
function InMatch()
    for _, mod in rawget(_G, '__active_mods') or {} do
        if mod.uid == kUid then return true end
    end
    return false
end
