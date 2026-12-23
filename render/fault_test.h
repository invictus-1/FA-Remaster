// [lightcheck] The viewer's --fault-test: the faults the light bug check of 2026-12-22 found that a still picture does not show, each
// brought about on purpose. A line for each, PASS or FAIL; needs --session (as --recover-test) for the first two.
#pragma once
#include "recover_test.h"

namespace render {

int FaultTest(const moho::Vfs& vfs, const RecoverTestSetup& setup);

}  // namespace render
