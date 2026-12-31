-- FA Remastered: a message on the main menu when the picture is not drawn by the player's graphics card (ours; Chris,
-- 2026-12-24, after a player on Linux whose card had no driver: the game ran on the graphics in the processor at 5 to 10
-- pictures a second, and nothing said so). The renderer says what it runs on (moho64ui_CardConcern: 1 the processor
-- itself, 2 the graphics in the processor although there is a card of its own, 3 an NVIDIA card on Linux's open driver).
-- Once in a run of the program; "Don't show again" keeps it away for good, until something else draws the picture.
-- Called by the main menu's hook (ui/data/hook/lua/ui/menus/main.lua) every two seconds while the menu is up.
local Advice = import("/moho64ui/lua/firstadvice.lua")

local kKey = 'remaster_card_told'  -- (all profiles: what was said when "Don't show again" was chosen)

-- For the tests: state 'off' (nothing to say yet), 'asking', 'before' (not to be shown again), 'told', 'never'; lines.
State = { state = 'off', lines = {}, waited = 0 }

-- Whether the Options' Graphics Card has another card to offer than the one that draws: one that can be used and is no
-- part of the processor (a card without its driver is not in that list, and then only the driver helps).
local function Another(taken)
    local list = rawget(_G, 'moho64ui_GraphicsCards') and moho64ui_GraphicsCards()
    for _, card in list or {} do
        if card.usable and card.kind == 1 and card.name ~= taken then return true end
    end
    return false
end

-- The title and the sentences for what the renderer says.
function Text(kind, taken, passed)
    local windows = rawget(_G, 'moho64ui_HasDirect3D12') and moho64ui_HasDirect3D12()
    local lines = {}
    if kind == 3 then
        table.insert(lines, string.format(LOC("The game is running on your %s with the open driver that came with the system (NVK). It can be much slower than NVIDIA's own driver."), taken))
    elseif passed ~= "" then
        table.insert(lines, string.format(LOC("The game is running on %s, not on your %s. Expect it to be slow."), taken, passed))
        if Another(taken) then
            table.insert(lines, LOC("You can choose the card yourself: Options, Remastered, Graphics Card. It applies from the next start."))
            return "Your graphics card is not being used", lines
        end
        table.insert(lines, LOC("Most likely the card's driver is missing or too old."))
    else
        table.insert(lines, string.format(LOC("No graphics card could be used: the processor itself draws the picture (%s). Expect it to be very slow."), taken))
        table.insert(lines, LOC("Most likely the graphics driver is missing or too old."))
    end
    if windows then table.insert(lines, LOC("Install the newest driver from the maker of your graphics card, then start the game again."))
    else table.insert(lines, LOC("The README that came with the game says which driver your system needs. Install it, then start the game again.")) end
    return kind == 3 and "Your graphics card's driver" or "Your graphics card is not being used", lines
end

function Try()
    if rawget(_G, 'moho64ui_GraphicsCards') then moho64ui_GraphicsCards() end  -- (the Options' Graphics Card finds its list ready)
    if State.state ~= 'off' then return State.state end
    if Advice.Controls.box and not IsDestroyed(Advice.Controls.box) then return State.state end
    if Advice.ProfileUnsure() then return State.state end  -- (never over the first start's dialog for the player's name)
    local ask = rawget(_G, 'moho64ui_CardConcern')
    if not ask then return State.state end  -- (an older program)
    local kind, taken, passed = ask()
    if not kind then return State.state end
    local what = kind .. "|" .. taken .. "|" .. passed
    if GetPreference(kKey) == what then
        State.state = 'before'
        return State.state
    end
    -- (the list of cards is a moment away: the message waits for it, ten looks at most, 20 s: with the card busy it once took over six, and
    -- the message then named the driver where the option would have helped)
    if rawget(_G, 'moho64ui_GraphicsCards') and not moho64ui_GraphicsCards() and State.waited < 10 then
        State.waited = State.waited + 1
        return State.state
    end
    local title, lines = Text(kind, taken, passed)
    State.state, State.lines = 'asking', lines
    ask(true)  -- (said: nothing more in this run, after a game either)
    LOG("FA Remastered: the graphics card's message: " .. table.concat(lines, " "))
    Advice.Box({
        title = title, lines = lines, white = 1, yes = "<LOC _Ok>", no = "Don't show again",
        answer = function(ok, never)
            State.state = never and 'never' or 'told'
            if never then
                SetPreference(kKey, what)
                SavePreferences()
            end
        end,
    })
    return State.state
end
