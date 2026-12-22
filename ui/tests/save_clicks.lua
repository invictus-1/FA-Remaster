-- save_clicks.lua: the save and load dialogs as a player uses them, by clicks on their list (the first save on a Linux laptop, 2026-12-22): a save, the same
-- written over, a second one after a click on the first, the first loaded, the second deleted. A game's own script (--game-lua), profile "Tester".
local failed = 0
local function check(what, got, want)
    if got == want then LOG("TEST ok   " .. what) else failed = failed + 1 LOG("TEST FAIL " .. what .. ": got " .. tostring(got) .. ", want " .. tostring(want)) end
end
if not rawget(_G, "SessionIsActive") or not SessionIsActive() then return end
local key = "linux_save_clicks"
local function WaitFor(what, seconds)
    local t = 0
    while not what() and t < seconds do WaitSeconds(0.25) t = t + 0.25 end
    return what() and true or false
end
local function Find(root, does)
    local found
    local function walk(c)
        if does(c) then found = c end
        if c.ApplyFunction then c:ApplyFunction(function(d) if d ~= c and does(d) then found = d end end) end
    end
    walk(root)
    return found
end
local function Button(text)
    return Find(GetFrame(0), function(c) return c.label and c.OnClick and c.label.GetText and c.label:GetText() == LOC(text) end)
end
local function Open(which)
    import('/lua/ui/dialogs/saveload.lua')[which](import('/lua/ui/uiutil.lua').CreateScreenGroup(GetFrame(0), 'save clicks'), nil, "SaveGame")
    WaitSeconds(0.5)
    return Find(GetFrame(0), function(c) return c.DoSelectBehavior and c.SetFilename end)
end
local function ClickLine(picker, name)
    for _, line in picker._filelistObjects do
        if line.name:GetText() == name then line:HandleEvent({ Type = 'ButtonPress', Modifiers = { Left = true } }) WaitSeconds(0.2) return true end
    end
    return false
end
local function Folders()
    local n, names = 0, ""
    for id, files in GetSpecialFiles("SaveGame").files do n = n + 1 table.sort(files) names = names .. id .. ": " .. table.concat(files, ",") .. "; " end
    return n, names
end
-- (the time counts whole seconds and a test run is faster than the clock: the size too)
local function Time(name) local i = GetSpecialFileInfo("Tester", name, "SaveGame") return i and i.TimeStamp .. " " .. i.SizeBytes or nil end
local function Finish() SetPreference(key, nil) LOG("TEST done: " .. failed .. " failed") ExitApplication() end

ForkThread(function()
    WaitSeconds(3)
    local was = GetPreference(key)
    if not was then
        local picker = Open("CreateSaveDialog")
        picker:SetFilename("Clicks") picker:DoSelectBehavior()
        check("a new save is written", WaitFor(function() return Time("Clicks") end, 20), true)
        WaitSeconds(2)
        local first = Time("Clicks")
        picker = Open("CreateSaveDialog")
        check("the save is in the list and clicked", ClickLine(picker, "Clicks"), true)
        picker:DoSelectBehavior() WaitSeconds(0.5)
        local yes = Button("<LOC _Yes>")
        check("the dialog asks before it writes over", yes ~= nil, true)
        if yes then yes:OnClick() end
        check("the same file is written again", WaitFor(function() return Time("Clicks") ~= first end, 20), true)
        WaitSeconds(2)
        picker = Open("CreateSaveDialog")
        ClickLine(picker, "Clicks")
        picker._filenameEdit:SetText("Clicks2") picker:DoSelectBehavior()
        check("a second one, named after a click on the first", WaitFor(function() return Time("Clicks2") end, 20), true)
        WaitSeconds(2)
        local n, names = Folders()
        LOG("TEST note the saves: " .. names)
        check("all in one folder", n, 1)
        SetPreference(key, { at = GetGameTimeSeconds() }) SavePreferences()
        picker = Open("CreateLoadDialog")
        check("the load dialog's line is clicked", ClickLine(picker, "Clicks"), true)
        picker:DoSelectBehavior()
        WaitSeconds(20)
        check("the running game was left for the saved one", false, true)
        return Finish()
    end
    check("the saved game runs", GetGameTimeSeconds() > 3 and GetGameTimeSeconds() < was.at + 5, true)
    LOG("TEST note game time " .. GetGameTimeSeconds() .. " s, left at " .. was.at .. " s")
    local picker = Open("CreateLoadDialog")
    check("the second save is clicked", ClickLine(picker, "Clicks2"), true)
    Button("<LOC PROFILE_0006>Delete"):OnClick() WaitSeconds(0.5)
    Button("<LOC _Yes>"):OnClick() WaitSeconds(1)
    check("it is deleted", Time("Clicks2"), nil)
    check("the first is still there", Time("Clicks") ~= nil, true)
    Finish()
end)
