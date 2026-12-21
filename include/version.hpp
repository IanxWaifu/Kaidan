#pragma once
// ── The game's version: the ONE place it is written ─────────────────────────
// The window title, the main menu, the .exe's file properties (assets/kaidan.rc
// includes this), the installer (installer/build_installer.ps1 reads it) and the
// updater (which compares it with the newest release) all take it from here.
// Bump it for every release; an update can only ever move it forward.
#define KAIDAN_VER_MAJOR 0
#define KAIDAN_VER_MINOR 2
#define KAIDAN_VER_PATCH 2
#define KAIDAN_VER_STR   "0.2.2"
#define KAIDAN_STAGE     "BETA"
