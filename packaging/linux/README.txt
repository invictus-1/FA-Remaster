Linux test version, still young: you may find some bugs
=======================================================
I tested it on one laptop: with its NVIDIA card (GTX 1050 Ti), and with the Intel graphics in its processor (UHD 630) at the
preset Low. AMD cards have not been tried at all.
If you spot something, please report it: https://github.com/invictus-1/FA-Remaster/issues


FA Remastered for Linux
=======================

FA Remastered is a new, open-source 64-bit engine for Supreme Commander: Forged Alliance, with a rebuilt
renderer and interface. It runs the game's own data, scripts and mods: it is NOT the game.

What it needs
-------------
  * Supreme Commander: Forged Alliance, installed on this PC (on Steam, for example; Steam need not run).
  * With FAF (Forged Alliance Forever, faforever.com): FAF installed, and any game or replay opened in it once.
    Without FAF: nothing more. M28AI is there too, for a skirmish; FAF's mods need FAF.
  * A 64-bit Intel or AMD processor (2009 or newer), a graphics card with a Vulkan 1.3 driver, and a system as new as
    Ubuntu 24.04, Fedora 39 or Debian 13 (glibc 2.38).
FA Remastered READS the game's and FAF's files where they are, and never writes, moves or deletes any of them.
None of them is in this folder.

What to expect
--------------
This is a test version for Linux. It was tried on one laptop (Zorin OS 18, X11) with an NVIDIA GTX 1050 Ti and with the
Intel UHD 630 built into its processor.
  * Graphics built into the processor start at the preset Low. Big battles are slow there; the presets above Low are too much
    for such a chip, and High can fill 8 GB of memory.
  * AMD cards have not been tried yet, nor other systems. Wayland desktops have hardly been tried.
Something odd? Press Ctrl+F1 in the game ("Report a Problem"): it writes a zip onto your desktop and sends nothing. Put it with
a line on what you did into https://github.com/invictus-1/FA-Remaster/issues. The logs are in ~/.local/share/FA Remastered/logs.

The graphics driver (Vulkan)
----------------------------
FA Remastered draws with Vulkan 1.3. See what your PC has:
    vulkaninfo --summary
Your graphics card should stand there with apiVersion 1.3 or higher. If only "llvmpipe" is listed, the card's
driver is missing. The packages, with vulkaninfo:

  Ubuntu, Zorin, Mint
    AMD, Intel   sudo apt install mesa-vulkan-drivers vulkan-tools
    NVIDIA       sudo apt install vulkan-tools
                 sudo ubuntu-drivers install           then restart the PC
  Fedora
    AMD, Intel   sudo dnf install mesa-vulkan-drivers vulkan-tools
    NVIDIA       the driver comes from RPM Fusion, not from Fedora: follow https://rpmfusion.org/Howto/NVIDIA
                 (GTX 900 and 1000 series on Fedora 44: the older 580xx branch)
  Arch
    AMD          sudo pacman -S vulkan-icd-loader vulkan-radeon vulkan-tools
    Intel        sudo pacman -S vulkan-icd-loader vulkan-intel vulkan-tools
    NVIDIA       sudo pacman -S vulkan-icd-loader nvidia-open nvidia-utils vulkan-tools
                 (GTX 1650, 1660 and all RTX cards; another kernel than "linux": nvidia-open-dkms)
                 GTX 900 and 1000 series: not these, but nvidia-580xx-dkms from the AUR with its utils;
                 see Arch's news of 2025-12-20, "NVIDIA 590 driver drops Pascal and lower support"

With FAF: open any game or replay in FAF once, so that its files are on this PC.
Without FAF: Supreme Commander: Forged Alliance installed is enough (./install.sh --without-faf).

How to start
------------
  1. Unpack the whole download into a folder of yours. (Not into the game's folder.)
  2. Run ./fa-remastered, or run ./install.sh once: the game is in your applications menu then.
With FAF or without: ./install.sh --with-faf or ./install.sh --without-faf. If the game is not found by itself:
./install.sh --game <the folder with gamedata>. All of it: ./install.sh --help

My remastered maps and units
----------------------------
They are a download of their own, in packs; without them the game shows its own units, on its own maps.
Open a terminal in this folder and run:

  ./get-art.sh

It says what it would take, how much that is and from where, and asks. Every file is checked against its sum before it is
put here. Stopped half way, start it again: it goes on from there. It needs Python 3.8 or newer, which nearly every system has.
--list only shows what there is, --full takes the full textures too (and later versions keep them), --check looks whether every
file here is right, and says how to put a damaged one right.
They come from @LIST@
Packs you downloaded yourself: ./get-art.sh --from <the folder with packs.json and the .fapack files>.
What is not in that folder is downloaded.

A new version
-------------
Unpack it into a new folder and run ./install.sh there once. The menu then starts the new one, and your
choices (--without-faf, --game, --faf) are taken over. Take my maps and units along (moved, not copied: they are
large), from inside the old folder:
  mv maps units units-faf units-mods packs <the new folder>/     (those of them that are there)
Then ./get-art.sh in the new folder takes only the packs that have changed. Maps you added yourself lie in maps and come with it;
copy your own mods across. Then delete the old folder. (Not over the old one: files the new version no longer has would stay behind.)
Back to an older version: do not move a newer one's maps and units into it, get its own there with its ./get-art.sh.

To remove it: ./install.sh --remove, then delete this folder. Settings, replays, logs and saved games are in
~/.local/share/FA Remastered (or in $XDG_DATA_HOME, where that is set), and stay there.

What is in this folder
----------------------
  fa-remastered        the program
  install.sh           the applications menu, the choice with FAF or without
  get-art.sh           gets my remastered maps and units (with tools/fapack.py)
  libSDL3.so.0         SDL, which opens the window; licence: SDL3-LICENSE.txt
  libdxcompiler.so     Microsoft's DirectX Shader Compiler; licence: dxcompiler-LICENSE.txt
  data/                the program's own scripts
  mods/                mods that come with it (see Licences)
  shaders_shipped/     shaders compiled in advance, when they are there; without them the first start takes minutes
  maps/, units/, ...   my remastered maps and units, once get-art.sh has put them there
  manifest.json        every file of this folder with its size and checksum

Licences
--------
  The engine, renderer and interface (fa-remastered and data/) are under the MIT licence: LICENSE.txt.

  mods/m28-variant is a modified version of M28AI by maudlin27 (https://github.com/maudlin27/M28AI), bundled as a
  separate component. It is NOT under the MIT licence: M28AI and my changes to it are under CC BY-NC-SA 4.0
  (Attribution-NonCommercial-ShareAlike 4.0 International), non-commercial only. Its own licence is in
  mods/m28-variant/LICENSE and its README in mods/m28-variant/README.md. Some of its files hold other authors' code
  under their own terms, as their headers say.

  mods/ultra-shields-fix is my fix for FreyaGroup's Ultra Shields mod; it holds none of that mod's files.
  mods/blackops-unleashed-fix is my fix for the BlackOps FAF: Unleashed mod, in the same way.

  The game Supreme Commander: Forged Alliance and FAF's files belong to their owners and are not part of this.

This build
----------
  commit   @COMMIT@
  program  @STAMP@
  packaged @MADE@

FA Remastered is a for-fun project. It is not affiliated with the game's makers or publishers, or with FAF.
