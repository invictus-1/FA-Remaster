-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- A typed letter whose code is above 300 (Chinese, Russian, most Polish ones) comes to a text field as a key without a
-- character, and the game's own field does nothing with it: names could only be typed in plain Latin letters. Here it
-- goes in where the caret stands. The keys the game knows come with Windows' codes, all below 256.
local function Utf8(code)
    local function Tail(shift)
        return string.char(128 + math.mod(math.floor(code / shift), 64))
    end
    if code < 2048 then return string.char(192 + math.floor(code / 64)) .. Tail(1) end
    if code < 65536 then return string.char(224 + math.floor(code / 4096)) .. Tail(64) .. Tail(1) end
    return string.char(240 + math.floor(code / 262144)) .. Tail(4096) .. Tail(64) .. Tail(1)
end

Edit.OnNonTextKeyPressed = function(self, keycode, modifiers)
    if keycode <= 300 or keycode > 1114111 or (keycode >= 55296 and keycode < 57344) then return end
    local text, at = self:GetText(), self:GetCaretPosition()
    local length, most = STR_Utf8Len(text), self:GetMaxChars()
    if most and most > 0 and length >= most then return end
    self:SetText(STR_Utf8SubString(text, 1, at) .. Utf8(keycode) .. STR_Utf8SubString(text, at + 1, length - at))
    self:SetCaretPosition(at + 1)
end
