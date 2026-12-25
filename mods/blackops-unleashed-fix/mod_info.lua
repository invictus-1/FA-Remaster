-- A fix for the "BlackOps FAF: Unleashed" mod (version 26), made for FA Remastered. It holds none of the mod's files: it
-- only adds to a few of its units after the mod's own script has run. README.md says what and why.
name = "BlackOps Unleashed fix (FA Remastered)"
uid = "e32a0838-5cd0-416a-8b73-bf22e9b8fb1f"
version = 1
copyright = "MIT, as FA Remastered's engine. BlackOps FAF: Unleashed itself is its authors' and is not included."
description = "For BlackOps FAF: Unleashed 26: a Tempest and a Seraphim drone that are killed no longer stay for good, and four Aeon and UEF towers mind the energy. Needs BlackOps FAF: Unleashed."
author = "FA Remastered"
url = ""
selectable = true
enabled = true
exclusive = false
ui_only = false
requires = { "9e8ea941-c306-aaaf-b367-u00000026000" }
requiresNames = { ["9e8ea941-c306-aaaf-b367-u00000026000"] = "BlackOps FAF: Unleashed" }
conflicts = { }
before = { }
after = { "9e8ea941-c306-aaaf-b367-u00000026000" }
