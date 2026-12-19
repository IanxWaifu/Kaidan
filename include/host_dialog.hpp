#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// include/host_dialog.hpp  —  DEAD. Delete this file.
//
// The real header is include/ui/host_dialog.hpp and every include in the tree
// already names it that way. This one is a leftover from before the module
// moved into ui/, and for a while it was a second, silently diverging copy of
// the same declarations — the worst kind of duplicate, because a translation
// unit that picked it up compiled against an interface that no longer existed
// anywhere else.
//
// It cannot be deleted from here (the tools that write this project can create
// and replace files but not remove them), so it is emptied out instead: it now
// forwards, which means it can never disagree with the real header again, and
// anything still reaching for it gets the right declarations.
//
// Safe to delete by hand at any time. Nothing includes it.
// ─────────────────────────────────────────────────────────────────────────────

#include "ui/host_dialog.hpp"
