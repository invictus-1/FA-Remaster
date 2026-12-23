// gui.h - the setup's window: one borderless, rounded, dark window drawn with Direct2D and DirectWrite, animated
// by time; and the same drawing offscreen into PNG files for the /shot mode.
#pragma once
#include "install.h"

namespace fas {

struct GuiArgs {
    FilesAsk ask;                  // the game files to propose: with FAF or without, and their folders
    bool ask_given = false;        // the command line named them: an install found by Browse does not change them
    std::wstring dir;              // the install folder to propose (empty: the default)
    std::wstring settings;         // the settings folder (uninstall's "also remove my settings")
    bool uninstall = false;        // show the uninstall confirm page instead of the install pages
    bool registry = true;          // false with /noregistry
    bool shortcuts = true;         // false with /noshortcuts
    std::wstring list;             // /list= (empty: a packs.json beside the setup, else the release's address)
    bool offline = false;          // /offline: no list read at all
    bool launcher = false;         // the installed launcher (launcher.h): `dir` is the install it lies in
    std::wstring said;             // (launcher) what the one before it had to say when it started this one
};

int RunGui(const GuiArgs& args);
// Whether the window's uninstall removed an install and its uninstall.exe is to go too (after RunGui returns).
bool GuiRemovedOwnInstall();
// Draws every page and state offscreen into `folder` (960x600 and 1920x1200 PNGs, plus a transition strip);
// returns kExitOk or kExitShotFailed. `films`: a folder with the menu film's still, behind the launcher's pages.
int RunShots(const std::wstring& folder, const std::wstring& films);

}  // namespace fas
