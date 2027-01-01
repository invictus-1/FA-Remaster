-- FA Remastered: what a computer player of a mod writes in the chat (ours). A mod's computer player puts its lines into
-- the simulation's news as Sync.AIChat = { { group, text, sender }, ... }; the game's own scripts have no reader for them,
-- so without FAF they were never seen. They go in at the chat's own door, as a player's line does.
-- (UserSync.lua of ui/data/plain/hook asks for this; with FAF its own scripts read them.)

-- Is the line for the one who looks on? group: 'all', 'allies', or an army's number (1 = the first).
local function Mine(line)
    if line.group == 'all' then return true end
    local focus = GetFocusArmy()
    if focus < 1 then return false end
    if type(line.group) == 'number' then return line.group == focus end
    for army, data in GetArmiesTable().armiesTable do
        if data.nickname == line.sender then return army == focus or IsAlly(army, focus) end
    end
    return false
end

function Show(lines)
    local door = import('/lua/ui/game/gamemain.lua').ReceiveChat
    local hear = rawget(import('/lua/ui/game/chat.lua'), 'RemasterHear')
    for _, line in lines do
        if type(line) == 'table' and type(line.text) == 'string' and type(line.sender) == 'string' and Mine(line)
            and hear and hear(line.sender) then
            local _, _, taunt = string.find(line.text, '^/(%d+)$')
            if taunt then
                door(line.sender, { Taunt = true, data = tonumber(taunt) })
            else
                door(line.sender, { Chat = true, to = line.group == 'all' and 'all' or 'allies', text = line.text })
            end
        end
    end
end
