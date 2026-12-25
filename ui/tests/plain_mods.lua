-- The original game's own mods window by clicks (without FAF), with the small mods suite/plain_mods_window.sh plants, and then a game
-- in which the mods chosen there are on: /phase window, /phase game (after "--").
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what) return end
    failed = failed + 1
    LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want))
end
local function Finish() LOG("TEST done: " .. failed .. " failed") ExitApplication() end
local Mods = import("/lua/mods.lua")
local function Chosen()
    local names = {}
    for uid in Mods.GetSelectedMods() do table.insert(names, string.sub(uid, -3)) end
    table.sort(names)
    return table.concat(names, " ")
end

if (GetCommandLineArg("/phase", 1) or {})[1] == "game" then
    ForkThread(function()
        WaitFrames(20)
        local on = {}
        for _, mod in __active_mods or {} do on[mod.uid] = true end
        check("the interface mod chosen in the window is on in the game", on["test-mod-uim"], true)
        check("and its hook ran", rawget(import("/lua/ui/game/gamemain.lua"), "TestModWasHere"), true)
        check("an interface mod switched on and off again is not", on["test-mod-ui2"] or false, false)
        Finish()
    end)
    return
end

ForkThread(function()
    WaitSeconds(0.5)
    local UIUtil = import("/lua/ui/uiutil.lua")
    local rows, question, buttons
    local real = {bar = UIUtil.CreateVertScrollbarFor, ask = UIUtil.QuickDialog, button = UIUtil.CreateButtonStd}
    UIUtil.CreateVertScrollbarFor = function(group, a, b, c, d) rows = rows or group return real.bar(group, a, b, c, d) end
    UIUtil.QuickDialog = function(parent, text, t1, f1, t2, f2, t3, f3, destroy, info)
        question = {text = LOC(text), yes = f1, no = f2}
        question.box = real.ask(parent, text, t1, f1, t2, f2, t3, f3, destroy, info)
        return question.box
    end
    UIUtil.CreateButtonStd = function(parent, file, label, a, b, c, d, e)
        local button = real.button(parent, file, label, a, b, c, d, e)
        buttons[LOC(label or "")] = button
        return button
    end
    local function Row(uid) for _, row in rows.controlList do if row.modInfo.uid == "test-mod-" .. uid then return row end end end
    local function On()
        local on = {}
        for _, row in rows.controlList do
            if row.active and string.find(row.modInfo.uid, "test-mod-", 1, true) then table.insert(on, string.sub(row.modInfo.uid, -3)) end
        end
        table.sort(on)
        return table.concat(on, " ")
    end
    local function Click(uid) question = nil Row(uid):HandleEvent({Type = "ButtonPress", Modifiers = {Left = true}}) WaitFrames(2) end
    local function Answer(yes)
        if question.box then question.box:Destroy() end
        if yes and question.yes then question.yes() end
        WaitFrames(2)
    end
    local function Press(label) buttons[LOC(label)].OnClick(buttons[LOC(label)], {}) WaitFrames(3) end
    local closed
    local function Open()
        buttons, closed, rows = {}, nil, nil
        import("/lua/ui/dialogs/modmanager.lua").CreateDialog(GetFrame(0), false, function(chosen) closed = chosen or "cancel" Mods.SetSelectedMods(chosen) end)
        WaitFrames(3)
    end

    Mods.SetSelectedMods({})
    Open()
    check("every mod that can be read is listed", (Row("aaa") and Row("rn2") and Row("ui2") and Row("xne") and Row("req") and Row("con") and Row("exc") and Row("mis") and Row("rnd") and Row("bar") and Row("uim")) ~= nil, true)
    check("(the files of the broken and the hidden one are there)", table.getn(DiskFindFiles("/mods/brk", "mod_info.lua")) + table.getn(DiskFindFiles("/mods/hid", "mod_info.lua")), 2)
    check("one whose file is broken is left out", Row("brk"), nil)
    check("a hidden one too", Row("hid"), nil)
    local offered = 0  -- (our M28AI, and our fix for BlackOps FAF: Unleashed)
    for _, uid in {'0d29f3a8-74a8-4458-ad1e-a1609bca6973', 'e32a0838-5cd0-416a-8b73-bf22e9b8fb1f'} do
        local mod = import("/lua/mods.lua").AllMods()[uid]
        if mod and mod.selectable then offered = offered + 1 end
    end
    check("what needs FAF is not offered", offered, 0)
    check("one without a description says so", LOC(Row("bar").modInfo.description), LOC("<LOC uimod_0006>(No description)"))
    Click("aaa") Click("uim")
    check("two by a click each", On(), "aaa uim")
    Press("<LOC _Ok>")
    check("OK keeps them", Chosen(), "aaa uim")

    Open()
    check("and the window shows them the next time", On(), "aaa uim")
    Click("aaa")
    Press("<LOC _Cancel>")
    check("Cancel hands nothing back", closed, "cancel")
    check("and changes nothing", Chosen(), "aaa uim")

    Open()
    Click("aaa") Click("uim")
    check("both off", On(), "")
    Click("req")
    check("one that needs another asks first", On(), "")
    Press("<LOC _Yes>")
    check("Yes switches both on", On(), "aaa req")
    Click("con")
    Press("<LOC _Yes>")
    check("one that does not go with it: Yes switches that off", On(), "con req")
    Click("con") Click("req")
    Click("mis")
    check("one whose needed mod is not here is refused", On(), "")
    check("and the box names it", question ~= nil and string.find(question.text, "The Missing One", 1, true) ~= nil, true)
    Answer(false)
    buttons[LOC("<LOC _Yes>")] = nil
    Click("rnd")  -- (the game's own GetDependencies: "stack overflow")
    check("of two that need each other the one asks for the other", buttons[LOC("<LOC _Yes>")] ~= nil, true)
    if buttons[LOC("<LOC _Yes>")] then Press("<LOC _Yes>") end
    check("and go on together", On(), "rn2 rnd")
    Press("<LOC _Cancel>")

    Mods.SetSelectedMods({["test-mod-aaa"] = true})
    Open()
    Click("exc")
    check("an exclusive mod asks", question ~= nil, true)
    Answer(true)
    check("and is then the only one", On(), "exc")
    Click("exc")
    check("a click on it asks", question ~= nil, true)
    Answer(false)
    check("No leaves it on", On(), "exc")
    Click("exc")
    Answer(true)
    check("Yes switches it off", On(), "")
    Click("aaa")
    check("the next mod goes on without a question", On() .. tostring(question), "aaanil")
    Click("exc") Answer(true)
    Click("aaa") Answer(true)
    check("another mod in its place", On(), "aaa")
    Click("exc") Answer(true)
    Press("<LOC _Ok>")
    Open()
    check("an exclusive one kept is on the next time", On(), "exc")
    Click("exc") Answer(true)
    check("and can be switched off there", On(), "")
    -- an exclusive one that another needs: neither the pointer passing over it nor a "No" may cost it the next switch
    for _, how in {"the pointer passes", "a No"} do
        Click("exc") Answer(true)
        if how == "a No" then Click("exc") Answer(false) else Row("exc"):HandleEvent({Type = "MouseMotion", Modifiers = {}}) end
        buttons[LOC("<LOC _Yes>")] = nil
        Click("xne")
        Answer(true)
        if buttons[LOC("<LOC _Yes>")] then Press("<LOC _Yes>") end
        check("both on after " .. how, On(), "exc xne")
        Click("xne")
        if question then Answer(true) end
        for _, uid in {"xne", "exc"} do if Row(uid).active then Click(uid) if question then Answer(true) end end end
        check("and both off", On(), "")
    end
    Click("uim") Click("ui2") Click("ui2")
    Press("<LOC _Ok>")
    check("the choice for the game", Chosen(), "uim")
    Finish()
end)
