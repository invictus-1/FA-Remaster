-- Our own texts in another language (ui/user/translation.h, the hook ui/data/hook/lua/system/Localization.lua): what a
-- translation file may hold and what is refused, and LOC with our texts.
--   moho64ui --own ui/data --init <init.lua> --prefs <a copy> --stage frontend --no-world --lua ui/tests/translation.lua --frames 60
local failed = 0
local function check(what, got, want)
    if got == want then
        LOG("TEST ok   " .. what)
    else
        failed = failed + 1
        LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
    end
end
local function Read(text) return moho64ui_TranslationOfText(text) end
local function One(en, tr)
    local t, n = Read("en: " .. en .. "\ntr: " .. tr .. "\n")
    return n == 1
end

ForkThread(function()
    WaitSeconds(0.5)
    local t, n, refused = Read("\239\187\191# a note\r\n\r\nen: Frame Rate\r\ntr: \229\184\167\231\142\135\r\nen: Off\ntr:\nen: One\\nTwo \\\\ three\ntr: Eins\\nZwei \\\\ drei\n")
    check("a file with a mark, notes and both line ends", n .. " " .. refused, "2 0")
    check("a translated text", t["Frame Rate"], "\229\184\167\231\142\135")
    check("one not translated yet is left out", t["Off"], nil)
    check("a line break and a backslash", t["One\nTwo \\ three"], "Eins\nZwei \\ drei")
    -- lines of a Chinese game (the hook of /lua/maui/text.lua): every character 10 wide, a Latin one 5
    do
        local Text = import("/lua/maui/text.lua")
        local was = __language
        local function width(t)
            local w = 0
            for c in string.gfind(t, "[%z\1-\127\194-\244][\128-\191]*") do w = w + (string.byte(c) >= 227 and 10 or 5) end
            return w
        end
        local function lines(t, w) return table.concat(Text.WrapText(t, w, width), "|") end
        local english = lines("The quick brown fox jumps", 60)
        __language = 'cn'
        check("Chinese: broken between letters, the last one kept", lines("报告写入桌面吧", 30), "报告写|入桌面|吧")
        check("no line starts with a full stop", lines("报告写入桌。面", 50), "报告写入|桌。面")
        check("none ends with an opening bracket", lines("报告写（桌）面", 40), "报告写|（桌）面")
        check("an English word stays whole, a blank at a line's end goes", lines("使用 Temporal 开启 FSR", 60), "使用 |Temporal 开|启 FSR")
        check("line breaks are followed", lines("一\n\n二", 60), "一||二")
        check("a word longer than a line is broken", lines("abcdefghij", 30), "abcdef|ghij")
        check("an empty text is one empty line", table.getn(Text.WrapText("", 60, width)), 1)
        __language = was
        check("every other language as the game does it", lines("The quick brown fox jumps", 60), english)
    end
    -- what may stand and what not
    check("the same places", One("%d of %s", "%d von %s"), true)
    check("another place: refused", One("%d of %s", "%d von %d"), false)
    check("places in another order: refused", One("%d of %s", "%s: %d"), false)
    check("one place too many: refused", One("Loading", "Laden %s"), false)
    check("a per cent sign as the English has one", One("Full at 100%", "Voll bei 100 %"), true)
    check("one of its own, in a text without places: refused (the lobby formats those too)", One("Always Clear", "100 % Klar"), false)
    check("the same at the end: refused", One("Noon", "Mittag 100%"), false)
    check("and as a place with a blank: refused", One("Noon", "100 % sonnig"), false)
    check("the wide per cent sign", One("Noon", "\239\188\133"), true)
    check("blanks alone: refused", One("Hello", "   "), false)
    check("many line breaks: refused", One("Ok", "O\\n\\n\\nk"), false)
    check("a very long text for a word: refused", One("Ok", string.rep("a", 400)), false)
    check("a per cent sign on its own beside a place: refused", One("%d used", "%d % belegt"), false)
    check("the game's {words} kept", One("Hello {g PlayerName}", "Hallo {g PlayerName}"), true)
    check("others: refused", One("Hello", "Hallo {k quit}"), false)
    check("a <LOC tag: refused", One("Hello", "<LOC _Quit>x"), false)
    check("bytes that are no UTF-8: refused", One("Hello", "Hall\246"), false)
    check("a form too long: refused", One("Hello", "\192\175"), false)
    check("a cut character at the end: refused", One("Hello", "Hall\229\184"), false)
    check("a control character: refused", One("Hello", "Hal\7lo"), false)
    check("a turned writing direction: refused", One("Hello", "\226\128\174olleH"), false)
    -- (the engine's read of 2026-12-21)
    check("a blank after the per cent sign is a flag: the same place", One("50 % of it", "50 % of alles"), true)
    check("and another: refused", One("50 % of it", "50 % der Zeit"), false)
    check("and one where the English has none that counts: refused", One("Up to 100 %", "Bis 100 % da"), false)
    for _, c in { "\226\128\139", "\226\128\143", "\226\128\168", "\226\128\169", "\226\129\160", "\226\129\164", "\239\187\191", "\243\160\128\128", "\243\160\129\191" } do
        check(string.format("a hidden character (%d bytes, last %d): refused", string.len(c), string.byte(c, -1)), One("Hello", "Ha" .. c .. "llo"), false)
    end
    check("the marks beside them (a dash, three dots): not hidden", One("Hello", "Ha \226\128\144 \226\128\166"), true)
    check("a web address: refused", One("Hello", "Hallo https://example.com"), false)
    -- (2026-12-21, a fresh read: these came through though the notes said that such are refused)
    local function U(c)
        local function part(n) return 128 + math.mod(math.floor(c / n), 64) end
        if c < 2048 then return string.char(192 + math.floor(c / 64), part(1)) end
        if c < 65536 then return string.char(224 + math.floor(c / 4096), part(64), part(1)) end
        return string.char(240 + math.floor(c / 262144), part(4096), part(64), part(1))
    end
    -- (the whole class, each character of it: Unicode's Default_Ignorable_Code_Point, the separators, Braille's empty cell, the anchors)
    local taken, tried = "", 0
    for _, r in { { 0xAD }, { 0x34F }, { 0x61C }, { 0x115F, 0x1160 }, { 0x17B4, 0x17B5 }, { 0x180B, 0x180F }, { 0x200B, 0x200F }, { 0x2028, 0x202E }, { 0x2060, 0x206F },
        { 0x2800 }, { 0x3164 }, { 0xFE00, 0xFE0F }, { 0xFEFF }, { 0xFFA0 }, { 0xFFF0, 0xFFFB }, { 0x1BCA0, 0x1BCA3 }, { 0x1D173, 0x1D17A }, { 0xE0000, 0xE0FFF } } do
        for c = r[1], r[2] or r[1] do
            tried = tried + 1
            if One("Hello", "Ha" .. U(c) .. "llo") and string.len(taken) < 200 then taken = taken .. string.format(" U+%04X", c) end
        end
    end
    check("every character that shows nothing (" .. tried .. " of them): refused", taken, "")
    local refused = ""
    for _, c in { 0xAE, 0x34E, 0x61B, 0x1161, 0x180A, 0x2010, 0x2027, 0x2030, 0x205E, 0x2070, 0x2801, 0x3131, 0x4E2D, 0xFE10, 0xFFA1, 0xFFFD, 0x1F600 } do
        if not One("Hello", "Ha" .. U(c) .. "llo") then refused = refused .. string.format(" U+%04X", c) end
    end
    check("their neighbours, which one sees: taken", refused, "")
    check("wide blanks alone: refused", One("Hello", U(0x3000) .. U(0x3000) .. U(0xA0)), false)
    check("a wide blank between words: taken", One("Hello", "Ha" .. U(0x3000) .. "llo"), true)
    for _, address in { "discord.gg/abc", "evil.com", "Evil.Com/x", U(0xFF57) .. U(0xFF57) .. U(0xFF57) .. U(0xFF0E) .. "evil", "evil" .. U(0xFF0E) .. "com", "ab@cd", "@ab" } do
        check("an address without www (" .. address .. "): refused", One("Hello", "Hallo " .. address), false)
    end
    check("a file the English names too: taken", One("See FA.prefs", "Siehe FA.prefs"), true)
    check("short forms, numbers and three dots: taken", One("Hello", "z.B. 1.5 GB, 16.7 ... ca.5 usw."), true)
    check("one without the front, in any case: refused", One("Hello", "Hallo wWw.example.com"), false)
    check("a w and a stop: no address", One("Hello", "Hallo ww. www"), true)
    local _, tagged, taggedBad = Read("en: <LOC _Yes>Yes\ntr: Nein\nen: Off\ntr: Aus\n")
    check("an English text with the game's tag: refused, the next one read", tagged .. " " .. taggedBad, "1 2")
    check("a backslash before another letter: refused", One("Hello", "Hal\\lo"), false)
    check("a very long text: refused", One("Hello", string.rep("a", 9000)), false)
    local _, twice, badTwice = Read("en: A b\ntr: 1\nen: A b\ntr: 2\n")
    check("a text given twice: the first", twice .. " " .. badTwice, "1 1")
    local _, none, orphan = Read("tr: x\nhello\n")
    check("lines that belong to nothing", none .. " " .. orphan, "0 2")
    local _, code, codeBad = Read("Entries = { os.exit() }\n")
    check("a script in the file is no text", code .. " " .. codeBad, "0 1")
    local empty, zero = Read("")
    check("an empty file", zero, 0)
    -- the files that come with the program: nothing in them is refused, and one not filled in yet changes no text
    for _, language in { 'cn', 'tw', 'de', 'DE' } do
        local own, count, bad = moho64ui_Translation(language)
        check("the file " .. language .. ".txt is there and nothing in it is refused", bad, 0)
        if own and count == 0 then
            local before, changed = {}, 0
            local function Titles()
                local all = {}
                for _, tab in import('/lua/options/optionslogic.lua').GetOptionsData() do
                    for _, item in tab.items do table.insert(all, tostring(LOC(item.title)) .. "|" .. tostring(LOC(item.tip))) end
                end
                return all
            end
            RemasterTextsForTests({})
            before = Titles()
            RemasterTextsForTests(own)
            for i, text in Titles() do if text ~= before[i] then changed = changed + 1 end end
            RemasterTextsForTests(nil)
            check("and not filled in it changes none of the " .. table.getn(before) .. " options' texts", changed, 0)
        end
    end
    for _, language in { 'de', 'cn', 'tw' } do
        local texts, all, done = moho64ui_Translation(language), 0, 0
        for en, tr in texts do
            all = all + 1
            if tr ~= "" then done = done + 1 end
        end
        check("the language " .. language .. " is there in full: " .. all .. " texts", all > 500 and all == done, true)
    end
    -- the Language row shows the language that runs, however the settings spell it
    local shown = 0
    for _, tab in import('/lua/options/optionslogic.lua').GetOptionsData() do
        for _, item in tab.items do
            if item.key == 'selectedlanguage' then
                for _, state in item.custom.states do
                    if state.key == __language then shown = shown + 1 end
                end
            end
        end
    end
    check("the Language row knows the language that runs (" .. tostring(__language) .. ")", shown, 1)
    -- "Exit to Windows" on another system
    do
        RemasterSystemForTests(true)
        local here = LOC("<LOC _Exit_to_Windows>")
        RemasterSystemForTests(false)
        local other = LOC("<LOC _Exit_to_Windows>")
        check("the game's menu names no Windows on another system: " .. other, string.find(other, "Windows", 1, true), nil)
        if __language == 'us' then check("in English", other, "Exit to Desktop") end
        RemasterSystemForTests(true)
        check("and the game's own text on Windows", LOC("<LOC _Exit_to_Windows>"), here)
        RemasterSystemForTests(moho64ui_HasDirect3D12())
    end
    -- LOC with our texts
    local game = LOC("<LOC _Ok>")
    RemasterTextsForTests({ ["Frame Rate"] = "Bildrate", ["%d matches"] = "%d Treffer", ["Hi {g LBrace}"] = "Na {g LBrace}" })
    check("our text", LOC("Frame Rate"), "Bildrate")
    check("a text of ours without a translation", LOC("Graphics API"), "Graphics API")
    check("the game's own by its key", LOC("<LOC _Ok>"), game)
    check("nothing", LOC(nil), nil)
    check("with a place", LOCF("%d matches", 3), "3 Treffer")
    check("the game's words filled in", LOC("Hi {g LBrace}"), "Na {")
    local text = import("/lua/ui/uiutil.lua").CreateText(GetFrame(0), "Frame Rate", 14)
    check("a text made by the game's helper", text:GetText(), "Bildrate")
    text:Destroy()
    RemasterTextsForTests(nil)
    check("English again", LOC("Frame Rate"), "Frame Rate")
    LOG("TEST done: " .. failed .. " failed")
    ExitApplication()
end)
