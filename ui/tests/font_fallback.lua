-- A character a face has not is drawn from a stand-in (ui/maui/font.cpp, FaceFor): a Cyrillic letter in one of
-- the game's decorative faces (they have Latin letters only) is drawn, and it is Arial's letter set on that
-- face's own baseline. On Windows GDI's font linking does that; where the font files are drawn by the program
-- itself it is the game's Arial.
-- Checked by width: in such a face two different Cyrillic letters have different advances (a missing letter alone
-- has one width for all, the .notdef glyph's), and the face still sets the Latin letters it has itself.
-- Checked by pixels: the letter is left on the root frame in the face and in Arial, and moho64ui_PixelAt, which
-- draws the head, reads both: the face's covers the pixels Arial's own does on the same baseline. Two faces,
-- a row each: Zeroes Three, the main menu's title face, whose ascent is Arial's at this size, and Wintermute,
-- whose ascent is smaller: there the stand-in's picture is moved from where Arial's rules put it to the face's
-- baseline.
--   moho64ui --init <init.lua> --stage setup --size 1920x1080 --lua ui/tests/font_fallback.lua --frames 8
--            --log out.log [-- /fontfiles /nochinese]
-- /fontfiles: the program draws the font files itself (a Mac, Linux, or Windows built with MOHO64UI_STB_FONTS). Only
-- then are the pixels compared: Windows takes its stand-in from another face of the system's and sets it a little
-- differently (2026-12-11: one pixel lower in Zeroes Three, a smaller letter in Wintermute).
-- Every check logs "TEST ok ..." or "TEST FAIL ..."; the last line is "TEST done: <n> failed".
local Text = import("/lua/maui/text.lua").Text

local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end

local root = GetFrame(0)
local fontFiles = HasCommandLineArg("/fontfiles")
local size = 22
local function text(str, face, left, top)
    local t = Text(root, "testtext")
    t:SetFont(face, size)
    t:SetText(str)
    t.Left:Set(left) t.Top:Set(top)
    return t
end
local function width(str, face)
    local t = text(str, face, 0, 0)
    local w = t:TextAdvance()
    t:Destroy()
    return w
end

-- "С" and "х" in UTF-8, as the game's strings are
local es, kha = "\208\161", "\209\133"
check("the face sets its Latin letters itself", width("W", "Zeroes Three") ~= width("W", "Arial"), true)
check("Cyrillic letters have their own widths in a face without them", width(es, "Zeroes Three") ~= width(kha, "Zeroes Three"), true)

-- The colours of a rectangle of the head: a pixel's eight characters each, a row ending in "/". Every call of
-- moho64ui_PixelAt draws the head. The ink's box in the rectangle comes with the picture (left, top, right,
-- bottom; top below bottom where there is no ink).
local function picture(left, top, w, h)
    local rows = {}
    local x0, y0, x1, y1 = w, h, -1, -1
    for y = 0, h - 1 do
        local row = {}
        for x = 0, w - 1 do
            local c = moho64ui_PixelAt(left + x, top + y)
            table.insert(row, c)
            if c ~= "00000000" then
                if x < x0 then x0 = x end
                if y < y0 then y0 = y end
                if x > x1 then x1 = x end
                if y > y1 then y1 = y end
            end
        end
        table.insert(rows, table.concat(row) .. "/")
    end
    return table.concat(rows), x0, y0, x1, y1
end
local function box(x0, y0, x1, y1)  -- the ink's box as "left,top right,bottom", "nothing" without ink
    if y1 < y0 then return "nothing" end
    return x0 .. "," .. y0 .. " " .. x1 .. "," .. y1
end

-- The same letter in a face and in Arial, both left on the root frame, a row each. The stand-in is set on the
-- face's baseline, so the Arial text is moved by what the faces differ in ascent to stand on that baseline too,
-- and the two pictures are read from the same rows: alike, the face's letter is where Arial's is.
local rises = {}
for i, face in { "Zeroes Three", "Wintermute" } do
    local top = 100 * (i + 1)
    local inFace = text(es, face, 100, top)
    local inArial = text(es, "Arial", 500, top)
    local rise = inFace:FontAscent() - inArial:FontAscent()
    rises[face] = rise
    inArial.Top:Set(top + rise)
    local w = math.ceil(inFace:TextAdvance()) + 8  -- (the letter's advance and 4 pixels free on either side)
    local h = math.max(inFace:Height(), inArial:Height()) + 4  -- (the line, and 2 pixels above and below)
    local facePic, fx0, fy0, fx1, fy1 = picture(96, top - 2, w, h)
    local arialPic, ax0, ay0, ax1, ay1 = picture(496, top - 2, w, h)
    check("a Cyrillic letter in " .. face .. ", a face without it, is drawn", fy1 >= fy0, true)
    if fontFiles then check("and it is Arial's own letter on the face's baseline: the same pixels", facePic == arialPic, true) end
    LOG("TEST note " .. face .. ": the face's ascent minus Arial's at " .. size .. " is " .. rise
        .. "; the letter's ink from 4 left and 2 above the face's text, in the face " .. box(fx0, fy0, fx1, fy1)
        .. ", in Arial " .. box(ax0, ay0, ax1, ay1))
end
-- (Zeroes Three's row would pass without that move: its ascent is Arial's. Wintermute's tells it apart only
-- because the two differ, which is not left to the font's files.)
if fontFiles then check("Wintermute's ascent is not Arial's at this size", rises["Wintermute"] ~= 0, true) end
-- A character no face of the game's has (Chinese) comes from a font of the system: two of them have ink and are not the
-- same picture (a missing character is an empty box, one for all). With /nochinese (a system without such a font): the box.
local wantChinese = not HasCommandLineArg("/nochinese")
-- (nine letters hardly a font has first, as in odd names: they must not use up the questions for the Chinese ones)
for _, odd in { "\225\172\128", "\225\175\128", "\225\176\128", "\234\166\132", "\234\175\128", "\225\168\160", "\234\164\138", "\234\164\176", "\225\179\169" } do
    width(odd, "Arial")
end
for i, face in { "Zeroes Three", "Arial", "Arial Bold" } do
    local top = 400 + 100 * i
    local zhong, guo = text("\228\184\173", face, 100, top), text("\229\155\189", face, 500, top)
    local w = math.ceil(math.max(zhong:TextAdvance(), guo:TextAdvance())) + 8
    local h = zhong:Height() + 4
    local pic1, x0, y0, x1, y1 = picture(96, top - 2, w, h)
    local pic2 = picture(496, top - 2, w, h)
    LOG("TEST note a Chinese character in " .. face .. ": advance " .. zhong:TextAdvance() .. ", ink " .. box(x0, y0, x1, y1) .. " of " .. w .. " x " .. h)
    if wantChinese then
        check("a Chinese character in " .. face .. " is drawn", y1 >= y0, true)
        check("and two of them differ: no empty boxes", pic1 ~= pic2, true)
        check("as wide as high, about: the size asked for", math.abs(zhong:TextAdvance() - size) <= 4, true)
    else
        check("without a font for it both are the face's box", pic1 == pic2, true)
        check("and the box is there to be seen, in " .. face, y1 >= y0, true)
    end
end
-- In a Chinese game a word's letters are of one font (ui/maui/font.h, SetTextLanguage): the tallest and the lowest of eight
-- full letters differ little in height. (Before, on a Windows in English, one of them was a third smaller than its neighbours.)
size = 15
if wantChinese and not fontFiles then
    for language, letters in { cn = { "跳", "转", "到", "类", "预", "设", "显", "能" }, tw = { "跳", "轉", "到", "類", "預", "設", "顯", "能" } } do
        moho64ui_Translation(language)
        for i, face in { "Arial", "Arial Bold", "Zeroes Three" } do
            local least, most = 99, 0
            for k, letter in letters do
                local t = text(letter, face, 1000 + 40 * k, 400 + 100 * i)
                local _, x0, y0, x1, y1 = picture(1000 + 40 * k - 4, 400 + 100 * i - 6, 36, t:Height() + 12)
                least, most = math.min(least, y1 - y0 + 1), math.max(most, y1 - y0 + 1)
                t:Destroy()
            end
            check(language .. ": letters of one size in " .. face .. " (" .. least .. " to " .. most .. " high)", least >= 0.8 * most, true)
        end
    end
    moho64ui_Translation('us')
end
LOG("TEST done: " .. failed .. " failed")
