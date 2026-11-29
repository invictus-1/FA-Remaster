// sysdll.h - the Windows DLLs the setup uses that Windows does not protect by its KnownDLLs list (d2d1, dwrite,
// dwmapi, bcrypt, winhttp) are not imported: a setup run from a Downloads folder would otherwise load a same-named
// DLL lying beside it. Their functions are taken from System32 only, by LoadSystemDlls, the first thing the program
// does (zig's linker takes no /DEPENDENTLOADFLAG, and the exe has no load-config directory to carry it).
#pragma once
#include <string>

namespace fas {

// Restricts every later DLL search to System32 and resolves the functions above. Empty when all is well, else the
// missing DLL or function.
std::string LoadSystemDlls();

}  // namespace fas
