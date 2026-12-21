-- Hook of /lua/maui/text.lua (2026-12-21, GitHub issue 26): lines of a Chinese game broken where a reader expects it.
-- The game breaks a Chinese text after any character (FitText): English words in it came apart, a line could start with
-- a full stop, line breaks in the text were not followed, and a last line of exactly one character was lost. With the game
-- in Chinese the lines are made here; every other language keeps the game's own way.
local GameWrapText = WrapText

-- (characters that may not start a line, and those that may not end one)
local kNotFirst, kNotLast = {}, {}
for c in string.gfind("。，、；：？！）」』》〉】…”’％.,;:?!)%]", "[%z\1-\127\194-\244][\128-\191]*") do kNotFirst[c] = true end
for c in string.gfind("（「『《〈【“‘([", "[%z\1-\127\194-\244][\128-\191]*") do kNotLast[c] = true end

-- A letter that stands for itself (Chinese, and the wide forms beside it: U+3000 on), before or after which a line may end.
local function Wide(c) return string.byte(c) >= 227 end

function WrapText(text, lineWidth, advanceFunction)
    if __language ~= 'cn' and __language ~= 'tw' then
        return GameWrapText(text, lineWidth, advanceFunction)
    end
    -- the pieces a line may end between: a Chinese letter with the marks that belong to it, a word, a blank, a line break
    local pieces, last = {}, nil
    for c in string.gfind(text, "[%z\1-\127\194-\244][\128-\191]*") do
        local n = table.getn(pieces)
        if c == "\n" then
            table.insert(pieces, "\n")
            last = nil
        elseif c == " " or c == "\t" then
            table.insert(pieces, " ")
            last = nil
        elseif last and (kNotFirst[c] or kNotLast[last] or not (Wide(c) or Wide(last) or kNotLast[c] or kNotFirst[last])) then
            pieces[n] = pieces[n] .. c
            last = c
        else
            table.insert(pieces, c)
            last = c
        end
    end
    local function Width(line)
        if type(lineWidth) == 'number' then return lineWidth end
        return lineWidth(line)
    end
    local result, line, used, at = {}, "", 0, 1
    local function Next()
        result[at] = line
        at, line, used = at + 1, "", 0
    end
    for _, piece in pieces do
        if piece == "\n" then
            Next()
        else
            local w = advanceFunction(piece)
            if line ~= "" and used + w > Width(at) then
                Next()
                if piece == " " then w = 0 piece = "" end  -- (the blank a line ended at)
            end
            if w > Width(at) then  -- (longer than a whole line: a file's path; broken after any character)
                for c in string.gfind(piece, "[%z\1-\127\194-\244][\128-\191]*") do
                    local cw = advanceFunction(c)
                    if line ~= "" and used + cw > Width(at) then Next() end
                    line, used = line .. c, used + cw
                end
            else
                line, used = line .. piece, used + w
            end
        end
    end
    if line ~= "" or at == 1 then result[at] = line end
    return result
end
