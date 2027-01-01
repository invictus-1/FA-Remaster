-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): a computer player's line in the chat.
-- The plain chat shows an army's lines only where its options name the army, and they name the human players alone.
-- (Asked by /moho64ui/lua/aichat.lua before the first line of one.)
function RemasterHear(sender)
    local army = GetArmyData(sender)
    if army and ChatOptions[army.ArmyID] == nil then ChatOptions[army.ArmyID] = true end
    return army ~= nil
end

-- A line's later rows begin at the left edge, but the script measures them beside the name that happens to stand in the
-- window's first row: after a long name a sentence broke after every second word.
function WrapText(data)
    local row = GUI.chatLines[1]
    return import('/lua/maui/text.lua').WrapText(data.text,
        function(line)
            local from = row.teamColor.Right() + (line == 1 and row.name:GetStringAdvance(data.name) + 4 or 12)
            return row.Right() - from
        end,
        function(text) return row.text:GetStringAdvance(text) end)
end
