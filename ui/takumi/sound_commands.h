// The tool's commands for sounds (sound_list, sound_set, ...): the work of the Sound page for a program or a language model, on the
// same desk (sound_desk.h), so each sees what the other does and they share the steps of undo.
#pragma once
#include <string>

namespace maptool {
class MapCommands;
}
namespace moho {
class Vfs;
}

namespace takumi {

// Adds them; the game's sounds are read when the first one runs.
void AddSoundCommands(maptool::MapCommands* commands, const moho::Vfs* vfs, const std::string& work);

}  // namespace takumi
