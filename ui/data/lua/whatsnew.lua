-- FA Remastered: "What's new" (ours, not the game's; Chris, 2026-11-27, the ideas' number 4: "a line on the main menu
-- with our build's date and what's new"). The main menu's hook (ui/data/hook/lua/ui/menus/main.lua) shows one small
-- line in the bottom right corner: the date of the build that runs (the host's moho64ui_Build: the date of the commit
-- it was built from) and "What's new"; a click opens the box made here, with the newest entries of the list below.
-- While the list's newest entry is newer than the one the profile has seen, the line says "(new)".
-- The list is kept by hand: an entry a day that changed what a player sees or feels, newest first, in a player's
-- words (what it is and where to find it; no file names, no numbers of commits). Three entries are shown.
local UIUtil = import("/lua/ui/uiutil.lua")

Entries = {
    { date = "2027-01-02", lines = {
        -- (the first line of the newest entry: the launcher shows it beside its Update button)
        "Games saved with an earlier version do not open in this one, so finish a saved match before you update. Your replays still play.",
        "New: Retreat to Repair (Options > Gameplay, off at first). Your damaged units go back by themselves: aircraft to an air staging platform, the others to a repair spot you set with Ctrl-Alt-H, or to your nearest engineering station or factory. A unit you give another order obeys you. Asked for by NukemD, and the repair spot is Rikitik's idea. Thank you both!",
        "Matches against M28 with two teams run faster: its teams now think at the same time, each on a core of its own. About 15 % faster in my tests.",
        "Graphics built into the processor: Low draws units and buildings much faster there.",
        "The game's own AI leaves fewer groups standing around: they no longer stop for good on the way or while retreating.",
        "The first remastered Seton's Clutch is back as a map of its own, beside the new one. It's a small extra part: the launcher shows it under Parts.",
        "Aeon and Seraphim buildings now stand on new ground plates of their own.",
        "Map's Own Light is less green on three maps (Concord Lake, Sludge and The Ditch), closer to the original.",
        "Replays recorded with another version of FAF now say so when they start, and ones from a newer FA Remastered tell you to update. Replays you make with 1.3 need 1.3 or newer.",
    } },
    { date = "2027-01-01", lines = {
        -- (the first line of the newest entry: the launcher shows it beside its Update button)
        "Games saved with an earlier version do not open in this one, so finish a saved match before you update. Your replays still play.",
        "The original game's own skirmish maps are remade: new ground, cliffs, plants, water and light. They play as before.",
        "New: show those maps as they were. Options > Remastered > Legacy Map Look: open the whole Ground & Weather section with the button beside its name. It counts from the next map you start.",
        "M28AI plays without FAF too: pick AI: M28 Adaptive or AI: M28 Easy for a place in a skirmish. Nothing to download or switch on, and the game's own AIs stay as they are. M28AI is by maudlin27, and this is my faster version of it.",
        "Changing graphics settings in a match no longer freezes the game for so long on weaker PCs: the picture stands still while the new settings are prepared, a small line says so, and the match goes on.",
        "The setup works without internet too: download the files listed for it on my GitHub page on another PC, put them all in one folder and start the setup there. It names any file that is missing.",
    } },
    { date = "2026-12-31", lines = {
        "Games saved with an earlier version do not open in this one, so finish a saved match before you update. Your replays still play.",
        "50 units and buildings got another pass: 30 UEF, 11 Cybran and 9 Aeon, closer to the original and with finer details.",
        "I went through the original again, point by point: what it shows over the battlefield, what a click finds and what you hear. The changes below bring this game closer to it. Several were asked for on GitHub, thank you!",
        "The bars over units have the original's height, colours and order, and aircraft show their fuel.",
        "Units that are still being built and aircraft aboard a carrier have no icon, and the icon under the mouse stands above all others.",
        "Radar contacts you have never seen are grey.",
        "An enemy jammer's false contacts can be pointed at and attacked like real ones until you see through them.",
        "Wrecks and trees are much easier to click: the mouse finds their whole body, not only the middle.",
        "While you hold the right mouse button to place a formation, its see-through units stand out clearly: pale on dark ground, dark on snow and pale sand.",
        "Drawing a selection box marks the units it will take while you draw, and it takes every unit it touches. Ctrl-Z selects units of the same kind on the whole map.",
        "With Shift held, the sites of all your build orders are outlined in blue. Range circles show on the minimap too.",
        "The panel tells you only the name, life and owner of another army's unit, as the original does.",
        "New in the lobby: Fog of War has the choice Black until Seen. Ground your army has never seen is black until it does, on the minimap too. Asked for by NukemD, thank you!",
        "Lakes no longer turn flat white when the sun or the moon shines on them: you see the water and a soft sheen. On the open sea and in bays the sun and moon keep their bright path, and from high up the hard white dots of sunlight have become a soft shimmer.",
        "Sound: when many units fire at the same moment, the same shot plays once and not many times over. A large base hums more quietly, and the sound stops while the game is minimised.",
        "Updates are much smaller from now on: the launcher downloads only the files that changed.",
        "Fixed: without FAF, buildings made no working sound. In a replay with FAF, buildings of an army you no longer looked through could still be heard.",
        "Fixed: in rare cases the game crashed when you left a match loaded from a saved game.",
        "Fixed: with Map Edge on the original's machinery, some of the trees on the map lay bent to the ground.",
    } },
    { date = "2026-12-30", lines = {
        "New: switch between the remastered units and the original game's whenever you like, during a match too. Options > Remastered > Unit Models.",
        "New: choose what lies round the map at any time: my own land, the map mirrored, or the original's machinery. Options > Remastered > Map Edge. As in the Lobby leaves it as the match was set up.",
        "The unit cap goes up to 10,000 in the lobby. High values need a strong PC. And walls and storage can be left out of the cap: Walls and Storage in the Unit Cap. Both asked for by NukemD, thank you!",
        "With cheats on, more of the original's console commands work, such as SallyShears, NoDamage and ai_InstaBuild.",
        "With FAF, new players find M28AI ready to play against: its computer players stand first in the list. You can switch it off under Mods.",
    } },
    { date = "2026-12-29", lines = {
        "You can choose the weather yourself during a game: open the console and type weather rain, or storm, snow, fog or clear. Weather auto brings the match's own back. Only you see it, and nothing in the game changes.",
        "You can choose the time of day during a game too: open the console and type timeofday dusk, or dawn, day, night, or an hour such as 18.5. Timeofday auto brings the match's own back. It works together with the weather, and only you see it.",
        "The range circles of moving units, such as fast spy planes, now follow their unit smoothly instead of jumping after it.",
        "FSR 3 now starts with Render Scale Balanced instead of Quality: a clearly higher frame rate for almost the same picture. If your graphics card is too slow for your settings, this is the first thing the game offers, on 1080p screens too.",
        "Aeon and Cybran units light the ground ahead of them at night, Cybran gun turrets too, and the commanders' lamps are softer. New option for how bright: Options > Remastered > Head Lamp Brightness.",
        "Shields are softer at the edge and a little easier to see through. A hit on a Seraphim shield runs through its own glowing veins, and a big shot makes a bigger wave.",
        "On Seton's Clutch Remastered, the small streams freeze over when snow lies for a while. The first mission of the campaign has new ground up close.",
        "Fixed: no more rings in the mist over the sea when you zoom.",
        "Playing without FAF, the skirmish setup shows the teams on the map. Click a place to change its team, or set all teams with one button. It counts the players in each team and tells you when they are uneven.",
        "Playing without FAF, the skirmish setup fills up with one click: choose a computer player next to Fill Slots, and it takes every open place. Clear Slots takes them all out again.",
    } },
    { date = "2026-12-28", lines = {
        "When a battle is more than your PC can keep up with, units keep moving smoothly, only slower, instead of stopping and jumping.",
        "Matches against M28 Adaptive run faster when it plays three or more teams, or everyone plays for themselves. Its players then think at the same time, on several cores of your processor. This works for games you start from now on, on a PC with at least 16 GB of memory (24 GB for maps of 80 km).",
        "Replays and games you speed up can run a good deal faster in their first quarter of an hour. How much depends on your screen and its frame rate.",
        "Fixed: with FAF, the hotkey that picks a build template by the ground under the pointer offers your land templates on land. Until now it took nearly all ground for water. FAF's depth marks under the pointer work over water too.",
        "If a map was changed after you recorded a replay on it, the replay tells you when it starts, because it may play out differently. This works for games you play from now on.",
    } },
    { date = "2026-12-27", lines = {
        "New option: Reload Bars (Options, Interface). Always shows on all your heavy artillery, battleships and the like when their next shot is ready, as the original does. On Hover, as before, only on units selected or under the mouse. Asked for by NukemD, thank you!",
        "Fixed: the orange bars over the small Cybran builder drones no longer stay on the screen when you zoom far out, as in the original. Reported by NukemD.",
        "Fixed: when you only watch a game and load it from a save, the Observer row is in the score list again. And a right click takes an order's pointer away there too. Reported by Rikitik, thank you!",
    } },
    { date = "2026-12-26", lines = {
        "The Remastered tab in the Options is shorter: each section shows its most important settings first, and a button beside its name brings the rest.",
        "On a 4K screen, FSR 3 is on by default: almost the same picture at a much higher frame rate. If you already have settings, the main menu asks you once. Options > Remastered > Temporal Upscaling (FSR 3).",
        "On a screen of about 1080 lines or more, the main menu offers FSR 3 once if your graphics card is too slow for the settings you have. Nothing changes without your click.",
        "If the graphics card fails for good during a game, the game is saved before the program closes. You find it as \"Rescued Game\" in the Load window.",
        "Your units hidden from radar wear a new veil: on Cybran units, light crawls slowly along violet threads. Options > Remastered > Stealth Veil also has Calm, a faint and steady edge, and Off.",
        "Seen from high up, the clouds drift at a pace you can follow now, about four times faster than before.",
        "Calmer to look at: shields have a soft sheen instead of a white ball of light, the bright threads in them are dimmer until something hits, and ships throw up less spray at the bow.",
        "Fixed: without FAF, computer players took over an ally's units and buildings, yours too. They leave them alone now. Reported by NukemD, thank you!",
        "The mouse wheel scrolls every list that has a scroll bar. Without FAF that is new in the Options, the mods window and the unit restrictions. Reported by NukemD.",
        "Fixed: the outline of a building you place on water sank to the sea floor. Now it lies on the water, whole. Reported by NukemD.",
        "Fixed: without FAF, the Scathis did not fire from some places, and heavy mobile artillery not from some slopes. The Scathis' barrels also stay together when it breaks off a shot. Reported by NukemD.",
        "With the original look, shields that overlap hide each other again. The mark on a switched-off unit is smooth and no longer grows huge, and a missile submarine always shows its bar while it makes a missile. All reported by NukemD.",
        "Patrolling units turn back to their route instead of chasing an enemy across the map, and no longer get stuck on one they cannot reach. Reported by NukemD.",
        "Fixed: with a window such as the Options open, hotkeys still reached the game behind it. Now the window keeps the keys, and Escape closes only that window.",
        "Fixed: in new games, a unit stuck beside a building gets free by itself. Most often it was a commander, next to the generator it had just built.",
        "Without FAF, computer players' engineers no longer stand about after an order that came to nothing, and their new bases follow the right plan.",
        "Without FAF, the start no longer looks for the game on your other drives once it has found it, so a sleeping drive stays asleep.",
    } },
    { date = "2026-12-24", lines = {
        "Fixed: the key left of the 1 opens the console again, and Enter opens the chat, as in the original. Reported by NukemD, thank you!",
        "Fixed: when a factory was told to upgrade and then to build, most of the units behind the upgrade were never built. Reported by NukemD too.",
        "Fixed: after a saved game was loaded, taking units off one factory's queue could take them off another's.",
        "Fixed: without FAF, a campaign mission did not start from its briefing.",
        "Fixed: without FAF, the Stop key (S) did nothing, and the Key Bindings window did not open.",
        "Without FAF, about twenty-five old faults of the original's screens are mended too. A few: a click on an order's button takes the order back, Shift and a group's number adds a Fatboy or a carrier, the minimap keeps showing the mass points, and announcements that come close together are all shown.",
        "Fixed: a campaign mission you had won and then lost counted as lost, and the next one was locked again. And Cancel in the Options takes the volumes back on every tab.",
        "Escape skips the campaign's films.",
        "Closing the window during a game asks first, as in the original, and the end of a game is announced again.",
        "New: Options, Remastered, Graphics Card: on a PC with more than one graphics card you can now say which one draws the game.",
        "New: without FAF, Options, Interface, Interface Size draws menus, panels and texts larger on large screens.",
        "Fixed: without FAF, the replay of a campaign mission went another way than the mission you had played. Replays you already have are right now too.",
        "Without FAF, computer players upgrade their commander, and the Aeon can build the Paragon.",
        "Fixed: Restart Replay and Load Replay in the menu of a replay did nothing.",
        "If files of the game or of FAF are missing, FA Remastered now names them at the start and says how to get them back.",
        "Fixed: several quick clicks on a unit in a build queue, or clicks while the game is paused, counted only once.",
        "Fixed: after a right click on an enemy that was destroyed at that moment, your units walked to where it had stood.",
        "Fixed: without FAF, a computer player in a skirmish had the first player's colour. Now it has the colour its lobby shows. Reported by SimonSchick, thank you!",
        "Fixed: without FAF, the cheats' window that creates units closed without making one. Reported by SimonSchick too.",
        "Fixed: without FAF, sub-commanders told to guard a building did nothing. Now they help with its upgrade, repair it, and build it again when it is destroyed. Found by SimonSchick.",
        "Fixed: while the no-rush time runs, a waypoint could be dragged outside your circle. This fix is SimonSchick's own.",
        "Fixed: neutral civilians' buildings had the first player's colour. Now they have their own, as in the original.",
        "Fixed: the lobby's option \"Prebuilt Units\" did nothing. Switched on, every army starts with its small base again.",
        "Transports fly your army: select them together with land units, press Unload and click the ground. They pick up the units they get there sooner than the units can walk, and come back for more.",
        "What the Seraphim build is now drawn in light first, then its armour comes in plate by plate. The earlier look: Options > Remastered > Seraphim Construction.",
        "Fixed: without FAF, some engineers began to build without turning to the building first.",
        "Fixed: when a transport is shot down, a commander on board that is protected from dying stays with it and takes the damage, as in the original.",
        "Fixed: with the Remastered Preset off, the remastered units were far too bright, boulders were white, and trees showed only their shadows.",
        "A custom map with a mistake in its start script starts now, as in the original, where it was refused before.",
        "Fixed: the idle engineers' list and its key held your commander too, and an engineer on board a transport. And a drag no longer lays a whole row of buildings the original places one by one, such as radars.",
        "The battle music plays again: it starts when your units come under fire for a while, and the quiet music returns when it is over.",
        "Hold the right button for an order and you see where each unit will stand. Click the left one meanwhile: your group takes its other formation, for this order and the next ones, until you do it again.",
        "When the game does not run on your graphics card, usually because its driver is missing, the main menu now says so and says what to do.",
    } },
    { date = "2026-12-23", lines = {
        "The open sea looks alive: gusts of wind run over it, smooth streaks lie between them, and light comes through the wave crests. The earlier sea: Options > Remastered > Open Sea, Off.",
        "On Windows, an installed FA Remastered now starts from a launcher of its own: Play, updates (it looks for them, and downloads only when you say so), the parts you want, a check that mends damaged files, and a way back to the version before.",
        "On a PC whose picture comes from the processor's own graphics, the very first start now begins at the Low preset, which is about four times as fast there. Options > Remastered has more, if your PC can do it.",
        "An order for a very large group is given at once: the click no longer holds the picture up.",
        "A replay or a saved game whose map or mods are not installed, or only in another version, is no longer started into a different game: a message says which one is missing.",
        "The film behind the main menu runs more evenly.",
        "Options: on graphics built into the processor, a line now says that a Remastered Preset above Low can become very slow there.",
        "Without FAF, the lobby shows a help text for each of FA Remastered's game options.",
        "Fixed: when a mistake in a mod kept a game's screen from starting at all, it stayed empty with no way out. Now the main menu comes back and says so.",
    } },
    { date = "2026-12-22", lines = {
        "FA Remastered now plays without FAF too: the Steam game alone is enough. On Windows, the installer asks which you want. M28AI and FAF's mods need FAF, and replays and saved games open only the way they were played.",
        "Sound that fits the place: shots and explosions echo off the hills around them, long in a valley and short on open land, and what sounds under water is dull. To have it as in the original: Options > Sound > Echo of the Place, Off.",
        "New looks: clouds with real shape and depth, fires and shots that light what stands around them, and light on a shallow sea floor that follows the waves. Each has a row under Options > Remastered.",
        "What the Aeon build now takes shape from bright liquid that climbs its outline and hardens into plates: in blue, or in gold, under Options > Remastered > Aeon Construction.",
        "With the game in German or Chinese, the main menu's lines about something that went wrong are in that language too.",
    } },
    { date = "2026-12-21", lines = {
        "Chinese: with the game in Chinese, FA Remastered's own options, windows and messages are Chinese too. Simplified by HaoJun0823, thank you! Traditional is made from it, and a native speaker has not checked it yet. Chinese letters are now of one size and weight.",
        "German: with the game in German, FA Remastered's own options, windows and messages are German too. A native speaker has not checked the wording yet.",
        "Fixed: characters typed with AltGr (@ and the euro sign on a German keyboard, many Polish letters) did not go into text fields, and Chinese not into the command palette.",
        "Fixed: if another program held your settings file just as the game started, your settings could be replaced by the defaults.",
        "Fixed: the Language row in Options > Interface could show CN whatever the language was.",
        "Fixed: in the radial ping menu the names sat on their fields' corners, and the two lower fields lay over one another.",
        "Fixed: a frame rate set in Options > Remastered > Frame Rate gave fewer frames than it said: 60 gave about 56, 120 about 106. Now it gives the number you choose.",
        "Fixed: in other languages the names of the Options' tabs and buttons could run over one another. A long name is now drawn a little smaller.",
    } },
    { date = "2026-12-20", lines = {
        "Big groups set off together in new games: a thousand units ordered to move are all on their way after about four seconds instead of twelve (less of a gain with many armies on the move at once). For the original's way choose Original under Big Groups in the skirmish lobby, and for missions in Options > Gameplay > Big Groups in New Games.",
        "The lobby's Mods button and Launch Game answer a little quicker.",
    } },
    { date = "2026-12-18", lines = {
        "New option, Snow Bake (Options > Remastered, under Ground & Weather; on): snow maps draw their ground a little faster, with the same picture. Turn it off to compare.",
        "The main menu now plays the battle over Seton's Clutch as a film: it shows at once and is light on the graphics card. The live flight is still there: Options > Interface > Menu Background.",
        "A loaded game comes back as you left it: the same units selected, the panels open or closed as they were, and the chat with its messages.",
        "Fixed: after loading a saved game in full screen, a mouse resting at the screen's edge could move the view away before the game was shown.",
    } },
    { date = "2026-12-17", lines = {
        "Ships move with the sea: they swing after the waves, lean in their turns and answer guns and hits, and draw waves and foam behind them. Streams are clear down to the gravel. Each has its own switch: Options > Remastered, under Water.",
        "Fixed: the first game after an update could stand still for a minute or more as it opened. What it has to prepare is now made while the loading screen shows.",
        "The main menu's flight over the map now fills windows wider than 16:9, with no black bars at the sides.",
    } },
    { date = "2026-12-16", lines = {
        "Clearer water: shallows you can see through, with the waves' net of light on the bed. The earlier water is still there: Options > Remastered > Clear Water, Off.",
        "Fixed: in full screen, a new game's view could slide to the top left until the mouse was first moved.",
    } },
    { date = "2026-12-14", lines = {
        "Fixed: the game could crash in the second match played without closing the program in between.",
        "Selecting something else puts away an order's button or a building in your hand, as in the original. Before, clicks could go on giving orders and select nothing.",
        "A selected building that finishes its upgrade stays selected as the new building and keeps its control groups, as in the original.",
    } },
    { date = "2026-12-13", lines = {
        "A replay opened before shows the moments on its time bar at once: they are kept. A game of your own has them ready for its score screen and its replay without playing it through a second time.",
        "The first time a replay is opened, its moments are looked for only while the replay itself keeps up; they can take a little longer to appear.",
    } },
    { date = "2026-12-11", lines = {
        "An order chosen by its button goes where the original's does: on a unit, on a place, or nowhere. Repair or Capture over empty ground does nothing, and a transport sets down only the cargo you picked.",
        "More of the game's own keys work: rename a unit, screenshot, switch the interface's layout and skin, strategic icons on or off.",
        "A unit keeps the name you give it, and the unit panel shows what a unit is shooting at.",
        "Strategic icons appear at the same zoom as in the original.",
    } },
    { date = "2026-12-09", lines = {
        "Fine grain and small scratches on units' bare metal, seen close up (Options > Remastered > Fine Metal Detail).",
    } },
    { date = "2026-12-08", lines = {
        "Remastered sounds for many units, weapons and explosions, made on your PC from your own game files (Options > Sound > Sounds). Off unless you choose them.",
        "With Savers Unitspack on, the game's own Fatboy, Atlantis and Megalith are used; the mods manager says so on the mod's row.",
    } },
    { date = "2026-12-07", lines = {
        "Saved games: save and load a skirmish or a mission from the game's menu. The windows show each file's size and say why when a game cannot be saved.",
        "The campaign can have day, night and weather: choose them on a mission's briefing.",
        "A storm's lightning is finer and branches.",
    } },
    { date = "2026-12-05", lines = {
        "The loading screens are animated: while a game loads, each faction's remastered loading screen plays its own film, looping, as the original's did (Options > Interface > Loading Screens: Remastered or Original).",
    } },
    { date = "2026-12-04", lines = {
        "New loading screens: each faction's loading picture remade at 4K, filling any screen shape without stretching (Options > Interface > Loading Screens: Remastered or Original).",
        "The unit spawner (Alt + F2) searches without stutter: typing in its search box is about thirty times quicker with many mods' units.",
        "Your allies' pause marks are off by default (Options > Remastered > Units & Readability > Allies' Pause Marks). An option kept from before stays as it was.",
        "Switching FSR 3 or Frame Generation in a game that needs the anti-aliasing changed now says \"from the next game\" on the option itself.",
        "Report a Problem leaves your profile's name out of the report (the replay inside still holds the players' names, as the game wrote them).",
    } },
    { date = "2026-11-30", lines = {
        "Adding an AI to a Skirmish slot works on older FAF versions too (on a FAF of 2024 it failed for every AI).",
    } },
    { date = "2026-11-28", lines = {
        "Report a Problem now lists the game's warnings and errors by kind, with how often and when each first and last happened (warnings.txt in the report).",
        "Replay Proof: every game writes a small file beside its replay, and a replay's time bar then says whether it plays back exactly as the game went (\"Proof: identical so far\"). Reports carry it too. Its switch: Options > Interface > Replay Proof.",
        "Open a Report, on the main menu beside Report a Problem: pick a report from your Desktop and its game plays back to 30 seconds before the problem, paused there.",
        "In a paused replay, Ctrl + ] moves the game on by one step and Ctrl + Shift + ] by ten (one second).",
        "A second screen (Options > Video > Secondary Adapter) now also works when the game runs in a window. The range rings on it are thin lines, as on the main screen.",
    } },
    { date = "2026-11-27", lines = {
        "Report a Problem now puts a picture of the game's screen into its report, as the screen was when you asked.",
        "The loading screen names the step of the load that is running, and says when graphics are being prepared: the first game after an install or an update takes longer.",
        "The main menu shows the date of your build and this list. On a PC whose graphics card is too small for the highest settings, the first start recommends lower ones; nothing changes unless you say so.",
        "If the game stutters, its log now says what the stutter was made of, so a report shows it.",
        "Your settings can be saved as a small file on your Desktop and loaded again, on this PC or another: Options > Interface, at the end of the list.",
        "Where two of your mods bring the same unit, the mods manager now says whose version is used (hover over the mod).",
        "Seraphim units' own glow dims at night, as the other factions' lights do.",
        "A unit guarding something that vanishes now stays where it is (in new games).",
        "Exhausts and trails sit on the craft that makes them, and some mod units that were invisible are drawn.",
    } },
    { date = "2026-11-21", lines = {
        "The trees outside the map cast real shadows. Its switch: Options > Remastered > Sky & Light > Shadows of Trees Outside the Map.",
        "The AI rebuilds a lost mass extractor near its base.",
        "A big explosion at night looks as it does by day, with a softer fireball.",
    } },
    { date = "2026-11-20", lines = {
        "Report a Problem: in the game's menu, on the main menu, or by its key. It writes one file onto your Desktop with the log, the game so far, your settings and a description of your PC. Nothing is sent anywhere.",
        "If the game ever freezes, it records where it stood, and the next start puts that onto your Desktop as a report.",
        "Ready-made shaders come with the game, so a first start no longer stands for minutes.",
        "Ships leave wakes behind them, a shield lights up where it was hit, and sunk wrecks lie on the sea bed.",
    } },
}

-- How things stand, for the tests: the box (false when none), shown (how many entries it shows).
Controls = { box = false }
State = { shown = 0 }

local kMonths = --[[ [texts] ]] { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" }
local kSeenKey = 'remaster_whatsnew_seen'

-- "2026-11-27" as "27 November 2026"; any other text as it is.
function DateText(date)
    local _, _, y, m, d = string.find(date or "", "^(%d%d%d%d)%-(%d%d)%-(%d%d)")
    if not y or not kMonths[tonumber(m)] then return tostring(date or "") end
    local parts = { day = tostring(tonumber(d)), month = LOC(kMonths[tonumber(m)]), year = y }
    -- (a language puts the three in its own order: "9. Dezember 2026")
    return (string.gsub(LOC("{day} {month} {year}"), "{(%a+)}", function(part) return parts[part] or "" end))
end

-- The build that runs: { commit, date } from the host; nil without the host's function (another program).
function Build()
    return rawget(_G, 'moho64ui_Build') and moho64ui_Build() or nil
end

-- Whether the list's newest entry is newer than `seen` (a date as the entries write it; nil: nothing seen yet).
function IsNew(seen)
    local newest = Entries[1] and Entries[1].date
    return newest ~= nil and (seen == nil or seen < newest)
end

function Seen()
    return (import("/lua/user/prefs.lua").GetFromCurrentProfile('options') or {})[kSeenKey]
end

local function MarkSeen()
    local Prefs = import("/lua/user/prefs.lua")
    local options = Prefs.GetFromCurrentProfile('options') or {}
    if not Entries[1] or options[kSeenKey] == Entries[1].date then return end
    options[kSeenKey] = Entries[1].date
    Prefs.SetToCurrentProfile('options', options)
    SavePreferences()
end

-- The main menu's line: "FA Remastered, build of 27 November 2026  -  What's new" and "(new)" while there is news;
-- without a date from the host, "What's new" alone.
function LineText()
    local build = Build()
    local date = build and build.date and build.date ~= "" and DateText(build.date) or nil
    return (date and (string.format(LOC("FA Remastered, build of %s"), date) .. "  -  ") or "") .. LOC("What's new") .. (IsNew(Seen()) and "  " .. LOC("(new)") or "")
end

-- The box: the three newest entries, each its date and its lines, wrapped; a newest one too long for the screen ends with
-- "and 4 more" (its lines stand with what matters most to a player first). Enter, Escape, Ok or a click beside it
-- closes it. Of the game's own parts (its Popup, its text, its button), as the report's box.
function Show()
    if Controls.box and not IsDestroyed(Controls.box) then return Controls.box end
    local Popup = import("/lua/ui/controls/popups/popup.lua").Popup
    local Group = import("/lua/maui/group.lua").Group
    local LayoutHelpers = import("/lua/maui/layouthelpers.lua")
    local WrapText = import("/lua/maui/text.lua").WrapText
    local parent = GetFrame(0)
    local content = Group(parent)
    local probe = UIUtil.CreateText(content, "", 14, UIUtil.bodyFont)
    probe:Hide()
    -- (as wide as the screen allows, up to 900: a day's list may be long)
    local width = math.min(900, math.max(640, parent.Width() / LayoutHelpers.ScaleNumber(1) - 160))
    local rows = { { text = LOC("What's new in FA Remastered"), size = 18, colour = UIUtil.fontColor, centre = true }, { text = "", size = 6 } }
    -- (three entries at most, and only as many as the screen's height takes: the newest always, an older one while
    -- the box with it stays 120 clear of the screen's height, in the layout's own units)
    local room = parent.Height() / LayoutHelpers.ScaleNumber(1) - 120
    local height = 14
    for _, row in rows do height = height + (row.size + 6) end
    local shown = 0
    for i, entry in Entries do
        if i > 3 then break end
        local more = { { text = DateText(entry.date), size = 14, colour = 'FFFFFFFF' } }
        local tall = height + 20 + 12 + 56
        for at, line in entry.lines do
            local wrapped = WrapText(line, LayoutHelpers.ScaleNumber(width - 24), function(t) return probe:GetStringAdvance(t) end)
            local left = table.getn(entry.lines) - at + 1
            tall = tall + 20 * table.getn(wrapped)
            if shown == 0 and at > 1 and tall + (left > 1 and 20 or 0) > room then
                table.insert(more, { text = string.format(LOC("and %d more"), left), size = 14, colour = 'FFA0A8B0', indent = 12 })
                break
            end
            for n, part in wrapped do
                table.insert(more, { text = part, size = 14, colour = 'FFA0A8B0', indent = 12, bullet = n == 1 })
            end
        end
        table.insert(more, { text = "", size = 6 })
        local taller = 0
        for _, row in more do taller = taller + (row.size + 6) end
        if shown > 0 and height + taller + 56 > room then break end
        for _, row in more do table.insert(rows, row) end
        height = height + taller
        shown = shown + 1
    end
    LayoutHelpers.SetDimensions(content, width + 40, height + 56)
    local above, texts, top = false, {}, 14
    for _, row in rows do
        local t = UIUtil.CreateText(content, row.text, row.size, UIUtil.bodyFont)
        if row.colour then t:SetColor(row.colour) end
        LayoutHelpers.AtTopIn(t, content, top)
        if row.centre then
            LayoutHelpers.AtHorizontalCenterIn(t, content)
        else
            LayoutHelpers.AtLeftIn(t, content, 20 + (row.indent or 0))
        end
        if row.bullet then
            local dot = UIUtil.CreateText(content, "-", row.size, UIUtil.bodyFont)
            dot:SetColor(row.colour)
            LayoutHelpers.AtTopIn(dot, content, top)
            LayoutHelpers.AtLeftIn(dot, content, 20)
        end
        top = top + row.size + 6
        table.insert(texts, t)
    end
    local ok = UIUtil.CreateButtonWithDropshadow(content, '/BUTTON/medium/', "<LOC _Ok>Ok")
    LayoutHelpers.AtHorizontalCenterIn(ok, content)
    LayoutHelpers.AtBottomIn(ok, content, 10)
    local box = Popup(parent, content)
    box.texts, box.content = texts, content
    -- (the game's popup takes its escape handler off the stack twice when Escape closes it by that handler: once here)
    local escaped = false
    box.OnEscapePressed = function(self)
        escaped = true
        self:Close()
    end
    -- (and on the main menu Escape goes past that handler to the menu's own: named here while the box is up,
    -- ui/data/hook/lua/ui/uimain.lua)
    local uimain = import("/lua/ui/uimain.lua")
    local function OnEscape() box:Close() end
    uimain.RemasterEscapePush(OnEscape)
    box.OnClosed = function(self)
        uimain.RemasterEscapeDrop(OnEscape)
        if not escaped then import("/lua/ui/dialogs/eschandler.lua").PopEscapeHandler() end
        Controls.box = false
    end
    ok.OnClick = function() box:Close() end
    UIUtil.MakeInputModal(box, function() box:Close() end, function() box:Close() end)
    Controls.box, State.shown = box, shown
    MarkSeen()
    return box
end
