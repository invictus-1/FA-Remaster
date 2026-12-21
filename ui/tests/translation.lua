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
