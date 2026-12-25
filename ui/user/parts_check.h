// parts_check.h - are the remastered parts of an installed copy (maps, units, ground) still whole? (ours). The setup and
// get-art.sh leave a record of every part they put in: packs/<name>.json with its files. A part whose files were deleted or
// taken away by a clean-up program left the original's units standing there, and nothing said so.
#pragma once
#include <string>
#include <vector>

namespace moho::ui {

struct PartsFault {
  int kind = 0;                    // 0 nothing to say (or not looked yet), 1 no part is installed at all, 2 files of parts are gone
  std::vector<std::string> parts;  // 2: the parts' titles, those with the most files gone first
  int files = 0;                   // 2: how many files are gone (or empty that were not)
};

// Looks at the records below `folder` (an installed copy's own) and at whether each file they name is there. Sizes are not
// compared: a texture's full and its smaller form have different ones. A record that cannot be read is passed over.
PartsFault LookAtParts(const std::string& folder);

// The same on a thread of its own (the start does not wait for it); CheckedParts: what it found, kind 0 until then. End waits for it.
void StartPartsCheck(const std::string& folder);
PartsFault CheckedParts();
void EndPartsCheck();

}  // namespace moho::ui
