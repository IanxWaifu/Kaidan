#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// profile.hpp  —  the local player's profile: a name, an avatar and a record.
//
// The NAME is not stored here. It is the one nickname the game already has
// (ui::host_dialog::SavedNickname / SaveNickname, configs/player.cfg), and this
// module only forwards to it — a second copy would be a second name, and the
// LAN and Multiplayer screens went through exactly that once already.
//
// The avatar index and the win / loss / draw record live in prefs
// (configs/settings.conf) under "profile_avatar", "profile_wins",
// "profile_losses" and "profile_draws".
//
// The RECORD is local. The AVATAR is shared with the other players of a room —
// the emblem index, or a small custom image — by the room screen's "XAV" lines
// (screen_lan.cpp, documented in kaidan-server/protocol.md). This module holds
// what arrived (the peer store below) and draws it; it never touches a socket.
// A peer whose avatar has not arrived, or whose build predates sharing, is
// drawn with DrawNeutralAvatar, which is derived from the name alone.
// ─────────────────────────────────────────────────────────────────────────────

#include <cstddef>
#include <cstdint>
#include <string>
#include "imgui.h"

namespace kaidan::profile {

constexpr int kAvatarCount = 8;

std::string Name();                    // the shared nickname; "Player" when unset
void        SetName(const std::string& name);

int         Avatar();                  // 0..kAvatarCount-1
void        SetAvatar(int avatar);     // wraps into range
void        CycleAvatar();             // next emblem, wrapping

int         Wins();
int         Losses();
int         Draws();
// > 0 a win, < 0 a loss, 0 a draw. Persists through prefs.
void        RecordResult(int result);

// "12W  3L  1D" — one spelling of the record for every screen that prints it.
void        FormatRecord(char* out, size_t cap);

// The avatar as vector art: a framed medallion carrying one of eight emblems,
// in the game's gold and crimson. No textures. `avatar` is wrapped into range.
void        DrawAvatar(ImDrawList* dl, ImVec2 centre, float radius, int avatar,
                       float alpha = 1.0f);

// The medallion for somebody ELSE: the same shape in a neutral tone, its emblem
// chosen by a hash of their name so the same player always gets the same one.
// It is not their avatar — this client has no way to know what that is.
void        DrawNeutralAvatar(ImDrawList* dl, ImVec2 centre, float radius,
                              const char* name, float alpha = 1.0f);

// ── A custom avatar IMAGE ────────────────────────────────────────────────────
//
// One picture, centre-cropped to a square, shrunk and written to
// configs/avatar.png; "profile_avatar_image" in prefs says it is in use. While
// it is, DrawAvatar paints it inside the medallion's rim instead of an emblem.
// CycleAvatar treats it as one more stop on the wheel, after the last emblem.
//
// The stored file is always a PNG of at most kAvatarMaxBytes and at most
// kAvatarMaxDim on a side, because that is exactly what a peer will accept —
// one set of limits, so what you see locally is what the room is sent.
constexpr size_t kAvatarMaxBytes = 24 * 1024;
constexpr int    kAvatarMaxDim   = 256;

bool        HasImage();                // a custom image is active AND usable
// Convert `path` (png/jpg/bmp/gif/webp) and make it the avatar. False with a
// sentence in `err` when the file will not load or cannot be made small enough.
bool        SetImageFromFile(const std::string& path, std::string& err);
void        ClearImage();              // back to the emblem; deletes the file
// The native "choose a picture" dialog. False on cancel, or where there is none.
bool        BrowseForImage(std::string& out_path);
// Changes whenever what DrawAvatar shows for the local player changes. The room
// screen compares it to decide when the avatar has to be sent again.
uint32_t    AvatarRevision();
// The active image as PNG file bytes, for sending. False when the emblem is in
// use, in which case the caller sends Avatar() instead.
bool        EncodedAvatar(std::string& png_out);

// The small "change" badge on the local player's medallion: a menu with the
// emblem step, "Image...", and "Remove image". Two calls because of how ImGui
// resolves overlapping items — AvatarBadge submits the hit item (and runs the
// menu) and must come BEFORE the medallion's own item; DrawAvatarBadge paints
// it and must come AFTER DrawAvatar. Same centre and radius as the medallion.
// Returns true while the badge is hovered.
bool        AvatarBadge(const char* id, ImVec2 centre, float radius);
void        DrawAvatarBadge(ImDrawList* dl, ImVec2 centre, float radius,
                            float alpha = 1.0f);

// ── Other players' avatars ───────────────────────────────────────────────────
//
// Keyed by a small id the room screen assigns (0 = the host, 1 + transport slot
// for a guest). Memory only: nothing a peer sends is ever written to disk.
// PeerSetImage is the ONE door for foreign bytes and checks everything — size,
// PNG signature, the dimensions in the header before any decode, then a
// PNG-only decode — and leaves the entry untouched when it says no.
constexpr int kMaxPeers = 8;
void        PeerClear(int id);
void        PeerClearAll();
void        PeerSetEmblem(int id, int emblem);
bool        PeerSetImage(int id, const std::string& png);
// 0 = nothing known, 1 = emblem, 2 = image.
int         PeerKind(int id);
int         PeerEmblem(int id);
const std::string& PeerImage(int id);  // the PNG bytes as received; empty unless kind 2
// Their avatar when one has arrived, the neutral medallion for `name` until then
// (and always for an id out of range).
void        DrawPeerAvatar(ImDrawList* dl, ImVec2 centre, float radius, int id,
                           const char* name, float alpha = 1.0f);

// Standard base64, for the avatar's trip through a text line. Decode is strict:
// any character outside the alphabet, or bad padding, fails.
std::string Base64Encode(const std::string& bytes);
bool        Base64Decode(const std::string& text, std::string& bytes_out);

} // namespace kaidan::profile
