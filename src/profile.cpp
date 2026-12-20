// ─────────────────────────────────────────────────────────────────────────────
// profile.cpp  —  see profile.hpp.
// ─────────────────────────────────────────────────────────────────────────────

#include "profile.hpp"
#include "prefs.hpp"
#include "ui/host_dialog.hpp"
#include "ui/theme.hpp"
#include "ui/skin.hpp"       // Toast — the picker's "could not use that image"
#include "ui/textures.hpp"   // DeferDeleteTexture
// This file never names a DeckData `.main`, so the SDL_main.h macro that makes
// screen_lan.cpp avoid SDL.h is harmless here.
#include <SDL.h>
#include <SDL_image.h>
#include <SDL_syswm.h>       // native window handle, to OWN the file dialog
#if defined(_WIN32)
// Before SDL_opengl.h, which includes <windows.h> itself — see textures.cpp.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <SDL_opengl.h>
#include "graphics.hpp"
#include "native_gpu.hpp"
#include <windows.h>
#include <commdlg.h>         // GetOpenFileNameA
#else
#include <GL/gl.h>
#endif
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace kaidan::profile {

namespace {

const char* const kKeyAvatar = "profile_avatar";
const char* const kKeyImage  = "profile_avatar_image";   // a custom image is in use
const char* const kKeyWins   = "profile_wins";
const char* const kKeyLosses = "profile_losses";
const char* const kKeyDraws  = "profile_draws";

int WrapAvatar(int a) {
    a %= kAvatarCount;
    if (a < 0) a += kAvatarCount;
    return a;
}

// A hand-edited settings.conf can hold anything; a negative count is not a count.
int Count(const char* key) {
    const int v = prefs::GetInt(key, 0);
    return v < 0 ? 0 : v;
}

// One of the eight emblems, centred on `c` and sized from `r` (the medallion's
// radius), so it scales with whatever the caller scaled the radius by.
void DrawGlyph(ImDrawList* dl, ImVec2 c, float r, int glyph, ImU32 ink, ImU32 cut) {
    float th = r * 0.10f;
    if (th < 1.0f) th = 1.0f;
    auto P = [&](float x, float y) { return ImVec2(c.x + x * r, c.y + y * r); };

    switch (glyph) {
    case 0:   // flame
        dl->AddCircleFilled(P(0.0f, 0.16f), r * 0.30f, ink, 20);
        dl->AddTriangleFilled(P(-0.28f, 0.08f), P(0.28f, 0.08f), P(0.05f, -0.56f), ink);
        dl->AddCircleFilled(P(0.0f, 0.22f), r * 0.12f, cut, 12);
        break;
    case 1:   // crescent moon — a disc with a bite taken out in the plate colour
        dl->AddCircleFilled(P(-0.04f, 0.0f), r * 0.44f, ink, 24);
        dl->AddCircleFilled(P(0.16f, -0.10f), r * 0.37f, cut, 24);
        break;
    case 2:   // four-point star: two thin diamonds
        dl->AddQuadFilled(P(0.0f, -0.58f), P(0.14f, 0.0f), P(0.0f, 0.58f), P(-0.14f, 0.0f), ink);
        dl->AddQuadFilled(P(-0.58f, 0.0f), P(0.0f, -0.14f), P(0.58f, 0.0f), P(0.0f, 0.14f), ink);
        break;
    case 3:   // lozenge with a pupil
        dl->AddQuad(P(0.0f, -0.52f), P(0.40f, 0.0f), P(0.0f, 0.52f), P(-0.40f, 0.0f), ink, th);
        dl->AddCircleFilled(c, r * 0.13f, ink, 12);
        break;
    case 4:   // torii gate
        dl->AddRectFilled(P(-0.54f, -0.44f), P(0.54f, -0.31f), ink);
        dl->AddRectFilled(P(-0.42f, -0.17f), P(0.42f, -0.08f), ink);
        dl->AddRectFilled(P(-0.34f, -0.31f), P(-0.23f, 0.50f), ink);
        dl->AddRectFilled(P(0.23f, -0.31f),  P(0.34f, 0.50f),  ink);
        break;
    case 5:   // blade
        dl->AddTriangleFilled(P(-0.09f, -0.38f), P(0.09f, -0.38f), P(0.0f, -0.60f), ink);
        dl->AddRectFilled(P(-0.09f, -0.38f), P(0.09f, 0.22f), ink);
        dl->AddRectFilled(P(-0.28f, 0.22f),  P(0.28f, 0.31f), ink);
        dl->AddRectFilled(P(-0.05f, 0.31f),  P(0.05f, 0.56f), ink);
        break;
    case 6: { // sun
        dl->AddCircleFilled(c, r * 0.22f, ink, 16);
        for (int i = 0; i < 8; ++i) {
            const float a  = (float)i * (6.2831853f / 8.0f);
            const float cs = std::cos(a), sn = std::sin(a);
            dl->AddLine(P(cs * 0.34f, sn * 0.34f), P(cs * 0.56f, sn * 0.56f), ink, th);
        }
        break; }
    default: { // three orbs
        for (int i = 0; i < 3; ++i) {
            const float a = -1.5707963f + (float)i * (6.2831853f / 3.0f);
            dl->AddCircleFilled(P(std::cos(a) * 0.32f, std::sin(a) * 0.32f), r * 0.17f, ink, 14);
        }
        break; }
    }
}

// The frame both avatars share: a dark well, a tinted plate, a rim and a hairline
// inside it. Only the three colours differ between the player's and the neutral.
void Medallion(ImDrawList* dl, ImVec2 c, float r, int glyph,
               uint32_t plate_hex, uint32_t rim_hex, uint32_t ink_hex, float alpha) {
    if (!dl || r <= 0.0f) return;
    if (alpha < 0.0f) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;
    float rim = r * 0.09f;
    if (rim < 1.0f) rim = 1.0f;

    const ImU32 well  = theme::U32(theme::HEX_DP_FIELD, alpha);
    const ImU32 plate = theme::U32(plate_hex, alpha);
    dl->AddCircleFilled(c, r, well, 32);
    dl->AddCircleFilled(c, r * 0.84f, plate, 32);
    // A darker foot under the plate, so a flat disc reads as lit from above.
    dl->AddCircleFilled(ImVec2(c.x, c.y + r * 0.10f), r * 0.70f,
                        theme::U32(theme::HEX_DP_FIELD, 0.22f * alpha), 28);
    dl->AddCircle(c, r - rim * 0.5f, theme::U32(rim_hex, alpha), 32, rim);
    dl->AddCircle(c, r * 0.80f, theme::U32(rim_hex, 0.35f * alpha), 32, 1.0f);

    DrawGlyph(dl, c, r, glyph, theme::U32(ink_hex, alpha), plate);
}

// ── Images ───────────────────────────────────────────────────────────────────
//
// One shape for the local picture and for every peer's: decoded pixels kept on
// the CPU, and a GL texture made from them the first time something DRAWS it.
// The split matters because a peer's bytes are decoded where they arrive, and
// that can be a frame nothing is rendered in (the duel screen pumps the link
// while minimised); only a draw call is certain to have the GL context.
struct Img {
    std::vector<unsigned char> rgba;   // w * h * 4, rows tight
    int          w = 0, h = 0;
    unsigned int tex = 0;
    bool         tex_failed = false;   // an upload was refused; do not retry every frame
};

void DropImg(Img& im) {
    // Deferred: this is reached from inside a frame, with the old texture
    // possibly already recorded in the draw list.
    if (im.tex) textures::DeferDeleteTexture(im.tex);
    im = Img{};
}

uint32_t Be32(const unsigned char* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

// The checks that need no decoder: size, signature, and the picture's
// dimensions as its own header states them. Done BEFORE the bytes are handed
// to libpng, so a few kilobytes claiming to be a 60000 x 60000 image are
// refused without anything being allocated for them.
bool PngHeaderOk(const std::string& png) {
    static const unsigned char sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    if (png.size() < 33 || png.size() > kAvatarMaxBytes) return false;
    const unsigned char* p = (const unsigned char*)png.data();
    if (std::memcmp(p, sig, 8) != 0) return false;
    // IHDR is always the first chunk and always 13 bytes long.
    if (Be32(p + 8) != 13u || std::memcmp(p + 12, "IHDR", 4) != 0) return false;
    const uint32_t w = Be32(p + 16), h = Be32(p + 20);
    return w >= 1 && h >= 1 && w <= (uint32_t)kAvatarMaxDim && h <= (uint32_t)kAvatarMaxDim;
}

// PNG bytes -> pixels. PNG ONLY (IMG_LoadTyped_RW with the type named), so a
// peer cannot reach any of SDL_image's other decoders by sending something
// else behind a PNG signature.
bool DecodePng(const std::string& png, Img& out) {
    if (!PngHeaderOk(png)) return false;
    SDL_RWops* rw = SDL_RWFromConstMem(png.data(), (int)png.size());
    if (!rw) return false;
    SDL_Surface* raw = IMG_LoadTyped_RW(rw, 1 /* frees rw */, "PNG");
    if (!raw) return false;
    if (raw->w < 1 || raw->h < 1 || raw->w > kAvatarMaxDim || raw->h > kAvatarMaxDim) {
        SDL_FreeSurface(raw);
        return false;
    }
    SDL_Surface* conv = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_RGBA32, 0);
    SDL_FreeSurface(raw);
    if (!conv) return false;
    Img im;
    im.w = conv->w;
    im.h = conv->h;
    im.rgba.resize((size_t)im.w * (size_t)im.h * 4);
    if (SDL_LockSurface(conv) != 0) { SDL_FreeSurface(conv); return false; }
    for (int row = 0; row < im.h; ++row)
        std::memcpy(&im.rgba[(size_t)row * (size_t)im.w * 4],
                    (const unsigned char*)conv->pixels + (size_t)row * (size_t)conv->pitch,
                    (size_t)im.w * 4);
    SDL_UnlockSurface(conv);
    SDL_FreeSurface(conv);
    out = std::move(im);
    return true;
}

// The texture for an image, made on first use. 0 when there is none to make.
unsigned int EnsureTex(Img& im) {
    if (im.tex) return im.tex;
    if (im.tex_failed || im.rgba.empty() || im.w <= 0 || im.h <= 0) return 0;
    if (gfx::Native()) {
        im.tex = gpu::TexCreate(im.w, im.h, im.rgba.data());
        if (!im.tex) im.tex_failed = true;
        return im.tex;
    }
    GLuint t = 0;
    gfx::glGenTextures(1, &t);
    if (t == 0) { im.tex_failed = true; return 0; }
    gfx::glBindTexture(GL_TEXTURE_2D, t);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gfx::glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gfx::glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    // Clear whatever error an earlier call left behind, so the test below is
    // about THIS upload. Bounded: a lost context reports errors forever.
    for (int i = 0; i < 16 && gfx::glGetError() != GL_NO_ERROR; ++i) {}
    gfx::glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, im.w, im.h, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 im.rgba.data());
    if (gfx::glGetError() != GL_NO_ERROR) {
        gfx::glDeleteTextures(1, &t);
        im.tex_failed = true;
        return 0;
    }
    im.tex = (unsigned int)t;
    return im.tex;
}

// The medallion with a picture in it: the same well and rim as the emblem
// version, with the square image rounded all the way to a disc inside the rim.
void MedallionImage(ImDrawList* dl, ImVec2 c, float r, unsigned int tex,
                    uint32_t rim_hex, float alpha) {
    if (!dl || r <= 0.0f || tex == 0) return;
    if (alpha < 0.0f) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;
    float rim = r * 0.09f;
    if (rim < 1.0f) rim = 1.0f;
    dl->AddCircleFilled(c, r, theme::U32(theme::HEX_DP_FIELD, alpha), 32);
    const float ir = r - rim * 0.5f;
    const ImTextureID id = gfx::Native() ? gpu::TexRef(tex) : (ImTextureID)tex;
    dl->AddImageRounded(ImTextureRef(id),
                        ImVec2(c.x - ir, c.y - ir), ImVec2(c.x + ir, c.y + ir),
                        ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
                        IM_COL32(255, 255, 255, (int)(alpha * 255.0f + 0.5f)), ir);
    dl->AddCircle(c, r - rim * 0.5f, theme::U32(rim_hex, alpha), 32, rim);
}

bool ReadFileBytes(const std::string& path, std::string& out, size_t cap) {
    out.clear();
    std::ifstream f(path, std::ios::in | std::ios::binary);
    if (!f.is_open()) return false;
    char buf[4096];
    while (f) {
        f.read(buf, sizeof(buf));
        const std::streamsize n = f.gcount();
        if (n <= 0) break;
        out.append(buf, (size_t)n);
        if (out.size() > cap) { out.clear(); return false; }
    }
    return !out.empty();
}

std::string AvatarFile() { return prefs::ConfigPath("avatar.png"); }

// ── The local picture ────────────────────────────────────────────────────────
Img         g_local;
std::string g_local_png;       // the file's bytes, exactly what a peer is sent
int         g_local_state = 0; // 0 = not looked at yet, 1 = loaded, -1 = unusable
uint32_t    g_rev = 1;         // see AvatarRevision

// Read configs/avatar.png once. The file goes through the same door a peer's
// bytes do, so a hand-placed file that a peer would refuse is refused here too
// and the emblem is used — rather than showing a picture nobody else can see.
void EnsureLocal() {
    if (g_local_state != 0) return;
    g_local_state = -1;
    std::string bytes;
    if (!ReadFileBytes(AvatarFile(), bytes, kAvatarMaxBytes)) return;
    Img im;
    if (!DecodePng(bytes, im)) return;
    DropImg(g_local);
    g_local       = std::move(im);
    g_local_png   = std::move(bytes);
    g_local_state = 1;
}

void ForgetLocal() {
    DropImg(g_local);
    g_local_png.clear();
    g_local_state = 0;
}

// Crop `src` (RGBA32) to a square and box-filter it to n x n. Colour is
// weighted by alpha, so a transparent edge does not drag a dark fringe into
// the pixels beside it. The square is (ox, oy, side) in source pixels — the
// area picked in the crop window — or, when side <= 0, the centred one.
void SquareResample(const SDL_Surface* src, int n, std::vector<unsigned char>& out,
                    int ox = 0, int oy = 0, int side = 0) {
    out.assign((size_t)n * (size_t)n * 4, 0);
    const int full = (src->w < src->h) ? src->w : src->h;
    if (side <= 0 || side > full) {
        side = full;
        ox = (src->w - side) / 2; oy = (src->h - side) / 2;
    }
    if (ox < 0) ox = 0;
    if (oy < 0) oy = 0;
    if (ox + side > src->w) ox = src->w - side;
    if (oy + side > src->h) oy = src->h - side;
    const unsigned char* base = (const unsigned char*)src->pixels;
    for (int dy = 0; dy < n; ++dy) {
        int y0 = oy + (int)((int64_t)dy * side / n);
        int y1 = oy + (int)((int64_t)(dy + 1) * side / n);
        if (y1 <= y0) y1 = y0 + 1;                 // enlarging: at least one row
        for (int dx = 0; dx < n; ++dx) {
            int x0 = ox + (int)((int64_t)dx * side / n);
            int x1 = ox + (int)((int64_t)(dx + 1) * side / n);
            if (x1 <= x0) x1 = x0 + 1;
            uint64_t r = 0, g = 0, b = 0, a = 0, cnt = 0;
            for (int y = y0; y < y1 && y < src->h; ++y) {
                const unsigned char* row = base + (size_t)y * (size_t)src->pitch;
                for (int x = x0; x < x1 && x < src->w; ++x) {
                    const unsigned char* px = row + (size_t)x * 4;
                    r += (uint64_t)px[0] * px[3];
                    g += (uint64_t)px[1] * px[3];
                    b += (uint64_t)px[2] * px[3];
                    a += px[3];
                    ++cnt;
                }
            }
            unsigned char* d = &out[((size_t)dy * (size_t)n + (size_t)dx) * 4];
            if (a > 0 && cnt > 0) {
                d[0] = (unsigned char)(r / a);
                d[1] = (unsigned char)(g / a);
                d[2] = (unsigned char)(b / a);
                d[3] = (unsigned char)(a / cnt);
            }
        }
    }
}

// ── Other players ────────────────────────────────────────────────────────────
struct Peer {
    int         kind   = 0;    // 0 nothing, 1 emblem, 2 image
    int         emblem = 0;
    Img         img;
    std::string png;           // kept as received: a host passes it on to the others
};
Peer g_peers[kMaxPeers];

bool PeerOk(int id) { return id >= 0 && id < kMaxPeers; }

const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

int B64Val(char ch) {
    if (ch >= 'A' && ch <= 'Z') return ch - 'A';
    if (ch >= 'a' && ch <= 'z') return ch - 'a' + 26;
    if (ch >= '0' && ch <= '9') return ch - '0' + 52;
    if (ch == '+') return 62;
    if (ch == '/') return 63;
    return -1;
}

} // namespace

std::string Name() {
    const char* n = ui::host_dialog::SavedNickname();
    return (n && *n) ? std::string(n) : std::string("Player");
}

void SetName(const std::string& name) {
    ui::host_dialog::SaveNickname(name.c_str());
}

int  Avatar()            { return WrapAvatar(prefs::GetInt(kKeyAvatar, 0)); }
void SetAvatar(int a)    { prefs::SetInt(kKeyAvatar, WrapAvatar(a)); ++g_rev; }

// The wheel: the eight emblems, then the custom image when there is one, then
// round again. The image is a stop on it rather than a separate mode so that a
// click on the medallion always changes what it shows.
void CycleAvatar() {
    if (HasImage()) {
        prefs::SetBool(kKeyImage, false);
        SetAvatar(0);
        return;
    }
    const int a = Avatar();
    if (a == kAvatarCount - 1) {
        EnsureLocal();
        if (g_local_state == 1) { prefs::SetBool(kKeyImage, true); ++g_rev; return; }
    }
    SetAvatar(a + 1);
}

bool HasImage() {
    if (!prefs::GetBool(kKeyImage, false)) return false;
    EnsureLocal();
    return g_local_state == 1;
}

uint32_t AvatarRevision() { return g_rev; }

bool EncodedAvatar(std::string& png_out) {
    png_out.clear();
    if (!HasImage()) return false;
    png_out = g_local_png;
    return !png_out.empty();
}

bool SetImageFromFileCrop(const std::string& path, float cu, float cv, float cs,
                          std::string& err);
bool SetImageFromFile(const std::string& path, std::string& err) {
    return SetImageFromFileCrop(path, 0.5f, 0.5f, 1.0f, err);
}

// The picture with the area chosen in the crop window: (cu, cv) the circle's
// centre as a fraction of the image's width and height, cs its diameter as a
// fraction of the image's shorter side.
bool SetImageFromFileCrop(const std::string& path, float cu, float cv, float cs,
                          std::string& err) {
    err.clear();
    SDL_Surface* raw = IMG_Load(path.c_str());
    if (!raw) { err = "That file could not be read as an image."; return false; }
    if (raw->w < 1 || raw->h < 1 || raw->w > 16384 || raw->h > 16384) {
        SDL_FreeSurface(raw);
        err = "That image is too large to use.";
        return false;
    }
    SDL_Surface* conv = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_RGBA32, 0);
    SDL_FreeSurface(raw);
    if (!conv) { err = "That image could not be converted."; return false; }
    if (SDL_LockSurface(conv) != 0) {
        SDL_FreeSurface(conv);
        err = "That image could not be converted.";
        return false;
    }

    // Written beside the real file and moved over it only once it has passed
    // the same checks a peer applies, so a failure leaves the old avatar alone.
    const std::string dst = AvatarFile();
    const std::string tmp = dst + ".tmp";
    // 96 is the size asked for. The smaller ones are the fallback for a picture
    // so noisy that its 96 x 96 PNG is over the sharing limit: a smaller avatar
    // everybody can see beats a sharper one only its owner can.
    static const int kSizes[] = { 96, 80, 64, 48, 32 };
    std::string bytes;
    Img         im;
    bool        ok = false;
    for (int n : kSizes) {
        std::vector<unsigned char> px;
        {
            const int full = (conv->w < conv->h) ? conv->w : conv->h;
            float csc = cs;
            if (csc > 1.0f) csc = 1.0f;
            if (csc < 0.02f) csc = 0.02f;
            int side = (int)std::lround(full * csc);
            if (side < 1) side = 1;
            const int ox = (int)std::lround(cu * conv->w - side * 0.5f);
            const int oy = (int)std::lround(cv * conv->h - side * 0.5f);
            SquareResample(conv, n, px, ox, oy, side);
        }
        SDL_Surface* outs = SDL_CreateRGBSurfaceWithFormatFrom(
            px.data(), n, n, 32, n * 4, SDL_PIXELFORMAT_RGBA32);
        if (!outs) continue;
        const int rc = IMG_SavePNG(outs, tmp.c_str());
        SDL_FreeSurface(outs);
        if (rc != 0) continue;
        // ReadFileBytes refuses a file over the limit, which is what sends an
        // oversized result round again at the next size down.
        if (ReadFileBytes(tmp, bytes, kAvatarMaxBytes) && DecodePng(bytes, im)) { ok = true; break; }
    }
    SDL_UnlockSurface(conv);
    SDL_FreeSurface(conv);

    std::error_code ec;
    if (!ok) {
        std::filesystem::remove(tmp, ec);
        err = "That image could not be saved as an avatar.";
        return false;
    }
    std::filesystem::remove(dst, ec);
    ec.clear();
    std::filesystem::rename(tmp, dst, ec);
    if (ec) {
        ec.clear();
        std::filesystem::remove(tmp, ec);
        err = "The avatar file could not be written.";
        return false;
    }
    DropImg(g_local);
    g_local       = std::move(im);
    g_local_png   = std::move(bytes);
    g_local_state = 1;
    prefs::SetBool(kKeyImage, true);
    ++g_rev;
    return true;
}

void ClearImage() {
    prefs::SetBool(kKeyImage, false);
    ForgetLocal();
    std::error_code ec;
    std::filesystem::remove(AvatarFile(), ec);
    ++g_rev;
}

// The card editor's BrowseForImageFile, restated here rather than shared: that
// one lives among the editor's internals, and this module must not include them.
bool BrowseForImage(std::string& out_path) {
#if defined(_WIN32)
    char file[1024] = { 0 };
    OPENFILENAMEA ofn;
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    // Owned by our window, so Windows keeps the dialog above the game and
    // disables the game underneath it for as long as it is open.
    ofn.hwndOwner = nullptr;
    {
        SDL_Window* win = gfx::GetCurrentWindow();
        if (win) {
            SDL_SysWMinfo wmi;
            SDL_VERSION(&wmi.version);
            if (SDL_GetWindowWMInfo(win, &wmi) && wmi.subsystem == SDL_SYSWM_WINDOWS)
                ofn.hwndOwner = wmi.info.win.window;
        }
    }
    ofn.lpstrFilter = "Images\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp\0All Files\0*.*\0";
    ofn.lpstrFile   = file;
    ofn.nMaxFile    = sizeof(file);
    ofn.lpstrTitle  = "Choose an avatar image";
    // OFN_NOCHANGEDIR: the dialog must not move our working directory, or every
    // relative asset path in the game breaks.
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    const bool got = (GetOpenFileNameA(&ofn) != 0);
    // The owner saw no input while the dialog ran. Drop what the OS queued, so
    // the click that dismissed the dialog cannot land on the screen behind it.
    SDL_PumpEvents();
    SDL_FlushEvent(SDL_MOUSEBUTTONDOWN);
    SDL_FlushEvent(SDL_MOUSEBUTTONUP);
    SDL_FlushEvent(SDL_WINDOWEVENT);
    if (got) { out_path = file; return true; }
    return false;
#else
    (void)out_path;
    return false;
#endif
}

// ── The crop window ──────────────────────────────────────────────────────────
// A picked image opens here first rather than being centre-cropped blind: the
// picture sits under a fixed circle, dragged to move it and the wheel (or the
// slider) to zoom, and Apply takes exactly the area inside the circle.
namespace {
struct CropState {
    bool        open = false;      // the window is up
    bool        want_open = false; // OpenPopup on the next AvatarBadge pass
    std::string path;
    std::string owner;             // the badge it was opened from (one may show twice)
    int         src_w = 0, src_h = 0;
    Img         preview;           // the picture, shrunk for display
    float       cu = 0.5f, cv = 0.5f;   // circle centre, fraction of w / h
    float       zoom = 1.0f;       // 1 = circle spans the shorter side
};
CropState g_crop;

void CropClamp() {
    if (g_crop.src_w <= 0 || g_crop.src_h <= 0) return;
    if (g_crop.zoom < 1.0f) g_crop.zoom = 1.0f;
    if (g_crop.zoom > 8.0f) g_crop.zoom = 8.0f;
    const float full = (float)std::min(g_crop.src_w, g_crop.src_h);
    const float side = full / g_crop.zoom;
    const float hu = side * 0.5f / (float)g_crop.src_w, hv = side * 0.5f / (float)g_crop.src_h;
    g_crop.cu = std::min(std::max(g_crop.cu, hu), 1.0f - hu);
    g_crop.cv = std::min(std::max(g_crop.cv, hv), 1.0f - hv);
}

bool CropBegin(const std::string& path, const char* owner, std::string& err) {
    SDL_Surface* raw = IMG_Load(path.c_str());
    if (!raw) { err = "That file could not be read as an image."; return false; }
    SDL_Surface* conv = (raw->w >= 1 && raw->h >= 1 && raw->w <= 16384 && raw->h <= 16384)
                        ? SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_RGBA32, 0) : nullptr;
    SDL_FreeSurface(raw);
    if (!conv) { err = "That image could not be converted."; return false; }
    if (SDL_LockSurface(conv) != 0) { SDL_FreeSurface(conv); err = "That image could not be converted."; return false; }
    // Display copy: at most 768 on its long side, box-filtered.
    const int maxd = 768;
    const float k = std::min(1.0f, (float)maxd / (float)std::max(conv->w, conv->h));
    Img im;
    im.w = std::max(1, (int)std::lround(conv->w * k));
    im.h = std::max(1, (int)std::lround(conv->h * k));
    im.rgba.assign((size_t)im.w * (size_t)im.h * 4, 0);
    const unsigned char* base = (const unsigned char*)conv->pixels;
    for (int y = 0; y < im.h; ++y) {
        const int y0 = (int)((int64_t)y * conv->h / im.h);
        int y1 = (int)((int64_t)(y + 1) * conv->h / im.h); if (y1 <= y0) y1 = y0 + 1;
        for (int x = 0; x < im.w; ++x) {
            const int x0 = (int)((int64_t)x * conv->w / im.w);
            int x1 = (int)((int64_t)(x + 1) * conv->w / im.w); if (x1 <= x0) x1 = x0 + 1;
            uint64_t s[4] = { 0, 0, 0, 0 }, cnt = 0;
            for (int yy = y0; yy < y1 && yy < conv->h; ++yy) {
                const unsigned char* row = base + (size_t)yy * (size_t)conv->pitch;
                for (int xx = x0; xx < x1 && xx < conv->w; ++xx) {
                    const unsigned char* px = row + (size_t)xx * 4;
                    for (int c = 0; c < 4; ++c) s[c] += px[c];
                    ++cnt;
                }
            }
            unsigned char* d = &im.rgba[((size_t)y * (size_t)im.w + (size_t)x) * 4];
            if (cnt) for (int c = 0; c < 4; ++c) d[c] = (unsigned char)(s[c] / cnt);
        }
    }
    g_crop.src_w = conv->w; g_crop.src_h = conv->h;
    SDL_UnlockSurface(conv);
    SDL_FreeSurface(conv);
    DropImg(g_crop.preview);
    g_crop.preview = std::move(im);
    g_crop.path = path;
    g_crop.owner = owner ? owner : "";
    g_crop.cu = g_crop.cv = 0.5f;
    g_crop.zoom = 1.0f;
    g_crop.want_open = true;
    return true;
}

void CropEnd() {
    DropImg(g_crop.preview);
    g_crop = CropState{};
}

// A filled square with a round hole: the dim around the crop circle. Each
// corner of the square is filled as a fan from that corner to its quarter arc.
void DimAroundCircle(ImDrawList* dl, ImVec2 a, ImVec2 b, ImVec2 c, float r, ImU32 col) {
    dl->AddRectFilled(a, ImVec2(b.x, c.y - r), col);                 // above
    dl->AddRectFilled(ImVec2(a.x, c.y + r), b, col);                 // below
    dl->AddRectFilled(ImVec2(a.x, c.y - r), ImVec2(c.x - r, c.y + r), col);   // left
    dl->AddRectFilled(ImVec2(c.x + r, c.y - r), ImVec2(b.x, c.y + r), col);   // right
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    const int seg = 16;
    const ImVec2 corner[4] = { ImVec2(c.x + r, c.y - r), ImVec2(c.x - r, c.y - r),
                               ImVec2(c.x - r, c.y + r), ImVec2(c.x + r, c.y + r) };
    for (int q = 0; q < 4; ++q) {
        dl->PrimReserve(seg * 3, seg + 2);
        const ImDrawIdx base = (ImDrawIdx)dl->_VtxCurrentIdx;
        dl->PrimWriteVtx(corner[q], uv, col);
        for (int i = 0; i <= seg; ++i) {
            const float ang = (q * 0.5f + 0.5f * (float)i / (float)seg) * 3.14159265f;
            dl->PrimWriteVtx(ImVec2(c.x + std::cos(ang) * r, c.y - std::sin(ang) * r), uv, col);
        }
        for (int i = 0; i < seg; ++i) {
            dl->PrimWriteIdx(base);
            dl->PrimWriteIdx((ImDrawIdx)(base + 1 + i));
            dl->PrimWriteIdx((ImDrawIdx)(base + 2 + i));
        }
    }
}

void CropWindow(const char* owner) {
    if (g_crop.owner != (owner ? owner : "")) return;
    if (g_crop.want_open) { ImGui::OpenPopup("##avatar_crop"); g_crop.want_open = false; g_crop.open = true; }
    if (!g_crop.open) return;
    const float S1 = theme::S(1.0f);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18 * S1, 16 * S1));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, S1);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10 * S1, 10 * S1));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, theme::Col(theme::HEX_DP_MENU, 0.98f));
    ImGui::PushStyleColor(ImGuiCol_Border,  theme::Col(theme::HEX_DP_GOLD, 0.60f));
    ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, ImVec4(0, 0, 0, 0.55f));
    bool keep = true;
    if (ImGui::BeginPopupModal("##avatar_crop", nullptr,
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImFont* f = ImGui::GetFont();
        dl->AddText(f, 15 * S1, ImGui::GetCursorScreenPos(),
                    theme::U32(theme::HEX_DP_GOLD_HI, 1.0f), "CROP AVATAR");
        ImGui::Dummy(ImVec2(0, 18 * S1));

        const float area = 340 * S1;
        const ImVec2 a = ImGui::GetCursorScreenPos();
        const ImVec2 b(a.x + area, a.y + area);
        const ImVec2 c(a.x + area * 0.5f, a.y + area * 0.5f);
        const float  R = area * 0.42f;
        ImGui::InvisibleButton("##crop_area", ImVec2(area, area));
        const bool hot = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
        if (hot || act) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);

        CropClamp();
        const float full = (float)std::min(g_crop.src_w, g_crop.src_h);
        const float side = full / g_crop.zoom;            // source px inside the circle
        const float s    = (2.0f * R) / side;              // screen px per source px
        if (act && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) {
            const ImVec2 d = ImGui::GetIO().MouseDelta;
            g_crop.cu -= d.x / s / (float)g_crop.src_w;
            g_crop.cv -= d.y / s / (float)g_crop.src_h;
        }
        if (hot && ImGui::GetIO().MouseWheel != 0.0f)
            g_crop.zoom *= std::pow(1.12f, ImGui::GetIO().MouseWheel);
        CropClamp();

        dl->AddRectFilled(a, b, theme::U32(theme::HEX_BLACK, 1.0f));
        dl->PushClipRect(a, b, true);
        if (const unsigned int tex = EnsureTex(g_crop.preview)) {
            const ImTextureID id = gfx::Native() ? gpu::TexRef(tex) : (ImTextureID)tex;
            const float iw = g_crop.src_w * s, ih = g_crop.src_h * s;
            const ImVec2 p0(c.x - g_crop.cu * iw, c.y - g_crop.cv * ih);
            dl->AddImage(ImTextureRef(id), p0, ImVec2(p0.x + iw, p0.y + ih));
        }
        DimAroundCircle(dl, a, b, c, R, IM_COL32(0, 0, 0, 165));
        dl->AddCircle(c, R, theme::U32(theme::HEX_DP_GOLD, 0.95f), 64, 1.5f * S1);
        dl->PopClipRect();
        dl->AddRect(a, b, theme::U32(theme::HEX_DP_GOLD, 0.35f), 0.0f, 0, S1);

        // Zoom slider, and the hint.
        ImGui::SetNextItemWidth(area);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, theme::Col(theme::HEX_DP_FIELD, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_SliderGrab, theme::Col(theme::HEX_DP_GOLD, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, theme::Col(theme::HEX_DP_GOLD_HI, 1.0f));
        ImGui::SliderFloat("##crop_zoom", &g_crop.zoom, 1.0f, 8.0f, "Zoom %.1fx", ImGuiSliderFlags_Logarithmic);
        ImGui::PopStyleColor(3);
        CropClamp();
        dl->AddText(f, 12 * S1, ImGui::GetCursorScreenPos(),
                    theme::U32(theme::HEX_DP_MUTED, 1.0f),
                    "Drag to move the picture. Scroll to zoom.");
        ImGui::Dummy(ImVec2(area, 14 * S1));

        // Small preview of the medallion, and the buttons.
        const float bw = 120 * S1, bh = 34 * S1;
        const ImVec2 row = ImGui::GetCursorScreenPos();
        bool apply = false;
        ImGui::SetCursorScreenPos(ImVec2(row.x + area - bw * 2.0f - 10 * S1, row.y));
        if (ui::skin::DpButton("##crop_cancel", "Cancel", bw, bh, false)) keep = false;
        ImGui::SameLine(0, 10 * S1);
        if (ui::skin::DpButton("##crop_apply", "Apply", bw, bh, true)) apply = true;
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) keep = false;
        if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))
            apply = true;
        if (apply) {
            std::string err;
            if (SetImageFromFileCrop(g_crop.path, g_crop.cu, g_crop.cv, 1.0f / g_crop.zoom, err))
                ui::skin::Toast("Avatar image set.");
            else
                ui::skin::Toast(err.c_str(), true);
            keep = false;
        }
        if (!keep) { ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    } else {
        keep = false;
    }
    ImGui::PopStyleColor(3);
    ImGui::PopStyleVar(3);
    if (!keep) CropEnd();
}
} // namespace

namespace {
void BadgeGeom(ImVec2 centre, float radius, ImVec2& bc, float& br) {
    br = radius * 0.40f;
    if (br < theme::S(6.0f)) br = theme::S(6.0f);
    bc = ImVec2(centre.x + radius * 0.74f, centre.y + radius * 0.74f);
}
} // namespace

bool AvatarBadge(const char* id, ImVec2 centre, float radius) {
    ImVec2 bc; float br;
    BadgeGeom(centre, radius, bc, br);
    ImGui::PushID(id ? id : "##avatar_badge");
    ImGui::SetCursorScreenPos(ImVec2(bc.x - br, bc.y - br));
    // Opened on the RELEASE (InvisibleButton's own return), and beside the
    // badge rather than under the pointer. It used to open on the press, at the
    // pointer, which put "Next emblem" right under the cursor: letting go of
    // the very click that opened the menu picked it, so the pencil seemed to
    // swap the emblem instead of opening anything.
    const bool open_menu = ImGui::InvisibleButton("##badge", ImVec2(br * 2.0f, br * 2.0f));
    const bool hot = ImGui::IsItemHovered();
    if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (open_menu) ImGui::OpenPopup("##avatar_menu");
    ImGui::SetNextWindowPos(ImVec2(bc.x + br + theme::S(4.0f), bc.y + br * 0.2f), ImGuiCond_Appearing);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::S(10.0f), theme::S(8.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,   ImVec2(theme::S(8.0f), theme::S(6.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, theme::S(1.0f));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, theme::Col(theme::HEX_DP_MENU, 0.98f));
    ImGui::PushStyleColor(ImGuiCol_Border,  theme::Col(theme::HEX_DP_GOLD, 0.60f));
    ImGui::PushStyleColor(ImGuiCol_Text,    theme::Col(theme::HEX_DP_INK, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, theme::Col(theme::HEX_DP_RED_B, 0.80f));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive,  theme::Col(theme::HEX_DP_RED_T, 0.80f));
    if (ImGui::BeginPopup("##avatar_menu")) {
        ImGui::PushFont(nullptr, theme::FS(theme::S(15.0f)));
        // Stays open, so the wheel can be stepped without reopening the menu.
        if (ImGui::Selectable("Next emblem", false, ImGuiSelectableFlags_NoAutoClosePopups))
            CycleAvatar();
        if (ImGui::Selectable("Image...")) {
            std::string chosen;
            if (BrowseForImage(chosen)) {
                // Into the crop window first, to pick the part that shows.
                std::string err;
                if (!CropBegin(chosen, id, err)) ui::skin::Toast(err.c_str(), true);
            }
        }
        // Offered whenever there is a stored picture, in use or not — it is the
        // only way to take the image off the wheel again.
        EnsureLocal();
        const bool have = (g_local_state == 1);
        if (!have) ImGui::BeginDisabled();
        if (ImGui::Selectable("Remove image") && have) ClearImage();
        if (!have) ImGui::EndDisabled();
        ImGui::PopFont();
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor(5);
    ImGui::PopStyleVar(3);
    CropWindow(id);
    ImGui::PopID();
    return hot;
}

void DrawAvatarBadge(ImDrawList* dl, ImVec2 centre, float radius, float alpha) {
    if (!dl || radius <= 0.0f) return;
    ImVec2 bc; float br;
    BadgeGeom(centre, radius, bc, br);
    const bool hot = ImGui::IsMouseHoveringRect(ImVec2(bc.x - br, bc.y - br),
                                                ImVec2(bc.x + br, bc.y + br), false);
    dl->AddCircleFilled(bc, br, theme::U32(theme::HEX_DP_FIELD, alpha), 20);
    dl->AddCircle(bc, br - 0.5f, theme::U32(hot ? theme::HEX_DP_GOLD_HI : theme::HEX_DP_GOLD, alpha),
                  20, 1.0f);
    // A pencil: a slanted shaft with a short nib at its lower end.
    const ImU32 ink = theme::U32(hot ? theme::HEX_DP_GOLD_HI : theme::HEX_DP_INK, alpha);
    float th = br * 0.30f;
    if (th < 1.0f) th = 1.0f;
    dl->AddLine(ImVec2(bc.x + br * 0.38f, bc.y - br * 0.38f),
                ImVec2(bc.x - br * 0.18f, bc.y + br * 0.18f), ink, th);
    dl->AddTriangleFilled(ImVec2(bc.x - br * 0.46f, bc.y + br * 0.46f),
                          ImVec2(bc.x - br * 0.38f, bc.y + br * 0.10f),
                          ImVec2(bc.x - br * 0.10f, bc.y + br * 0.38f), ink);
}

// ── Other players ────────────────────────────────────────────────────────────
void PeerClear(int id) {
    if (!PeerOk(id)) return;
    DropImg(g_peers[id].img);
    g_peers[id] = Peer{};
}

void PeerClearAll() { for (int i = 0; i < kMaxPeers; ++i) PeerClear(i); }

void PeerSetEmblem(int id, int emblem) {
    if (!PeerOk(id)) return;
    PeerClear(id);
    g_peers[id].kind   = 1;
    g_peers[id].emblem = WrapAvatar(emblem);
}

bool PeerSetImage(int id, const std::string& png) {
    if (!PeerOk(id)) return false;
    Img im;
    if (!DecodePng(png, im)) return false;      // every check is in there
    PeerClear(id);
    g_peers[id].kind = 2;
    g_peers[id].img  = std::move(im);
    g_peers[id].png  = png;
    return true;
}

int PeerKind(int id)   { return PeerOk(id) ? g_peers[id].kind : 0; }
int PeerEmblem(int id) { return PeerOk(id) ? g_peers[id].emblem : 0; }

const std::string& PeerImage(int id) {
    static const std::string none;
    return (PeerOk(id) && g_peers[id].kind == 2) ? g_peers[id].png : none;
}

void DrawPeerAvatar(ImDrawList* dl, ImVec2 centre, float radius, int id,
                    const char* name, float alpha) {
    if (PeerOk(id)) {
        Peer& p = g_peers[id];
        if (p.kind == 2) {
            if (const unsigned int tex = EnsureTex(p.img)) {
                MedallionImage(dl, centre, radius, tex, theme::HEX_DP_GOLD, alpha);
                return;
            }
        } else if (p.kind == 1) {
            // The colours a player's own medallion has: this IS their avatar,
            // not a stand-in for one.
            Medallion(dl, centre, radius, WrapAvatar(p.emblem),
                      theme::HEX_DP_RED_B, theme::HEX_DP_GOLD, theme::HEX_DP_GOLD_HI, alpha);
            return;
        }
    }
    DrawNeutralAvatar(dl, centre, radius, name, alpha);
}

std::string Base64Encode(const std::string& bytes) {
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    const unsigned char* p = (const unsigned char*)bytes.data();
    const size_t n = bytes.size();
    size_t i = 0;
    for (; i + 2 < n; i += 3) {
        const uint32_t v = ((uint32_t)p[i] << 16) | ((uint32_t)p[i + 1] << 8) | (uint32_t)p[i + 2];
        out.push_back(kB64[(v >> 18) & 63]);
        out.push_back(kB64[(v >> 12) & 63]);
        out.push_back(kB64[(v >> 6) & 63]);
        out.push_back(kB64[v & 63]);
    }
    if (i + 1 == n) {
        const uint32_t v = (uint32_t)p[i] << 16;
        out.push_back(kB64[(v >> 18) & 63]);
        out.push_back(kB64[(v >> 12) & 63]);
        out.push_back('=');
        out.push_back('=');
    } else if (i + 2 == n) {
        const uint32_t v = ((uint32_t)p[i] << 16) | ((uint32_t)p[i + 1] << 8);
        out.push_back(kB64[(v >> 18) & 63]);
        out.push_back(kB64[(v >> 12) & 63]);
        out.push_back(kB64[(v >> 6) & 63]);
        out.push_back('=');
    }
    return out;
}

bool Base64Decode(const std::string& text, std::string& bytes_out) {
    bytes_out.clear();
    const size_t n = text.size();
    if (n == 0 || (n % 4) != 0) return false;
    bytes_out.reserve(n / 4 * 3);
    for (size_t i = 0; i < n; i += 4) {
        const bool last = (i + 4 == n);
        const int a = B64Val(text[i]), b = B64Val(text[i + 1]);
        if (a < 0 || b < 0) { bytes_out.clear(); return false; }
        const char c3 = text[i + 2], c4 = text[i + 3];
        // Padding is legal only at the very end, and only as "x=" or "==".
        const bool pad3 = (c3 == '='), pad4 = (c4 == '=');
        if ((pad3 || pad4) && !last) { bytes_out.clear(); return false; }
        if (pad3 && !pad4)           { bytes_out.clear(); return false; }
        const int c = pad3 ? 0 : B64Val(c3);
        const int d = pad4 ? 0 : B64Val(c4);
        if (c < 0 || d < 0) { bytes_out.clear(); return false; }
        const uint32_t v = ((uint32_t)a << 18) | ((uint32_t)b << 12) | ((uint32_t)c << 6) | (uint32_t)d;
        bytes_out.push_back((char)((v >> 16) & 0xFF));
        if (!pad3) bytes_out.push_back((char)((v >> 8) & 0xFF));
        if (!pad4) bytes_out.push_back((char)(v & 0xFF));
    }
    return true;
}

int Wins()   { return Count(kKeyWins); }
int Losses() { return Count(kKeyLosses); }
int Draws()  { return Count(kKeyDraws); }

void RecordResult(int result) {
    if      (result > 0) prefs::SetInt(kKeyWins,   Wins()   + 1);
    else if (result < 0) prefs::SetInt(kKeyLosses, Losses() + 1);
    else                 prefs::SetInt(kKeyDraws,  Draws()  + 1);
}

void FormatRecord(char* out, size_t cap) {
    if (!out || cap == 0) return;
    std::snprintf(out, cap, "%dW  %dL  %dD", Wins(), Losses(), Draws());
}

void DrawAvatar(ImDrawList* dl, ImVec2 centre, float radius, int avatar, float alpha) {
    // The custom image, when one is in use. Falls through to the emblem if the
    // texture cannot be made, so the medallion is never empty.
    if (HasImage()) {
        if (const unsigned int tex = EnsureTex(g_local)) {
            MedallionImage(dl, centre, radius, tex, theme::HEX_DP_GOLD, alpha);
            return;
        }
    }
    Medallion(dl, centre, radius, WrapAvatar(avatar),
              theme::HEX_DP_RED_B, theme::HEX_DP_GOLD, theme::HEX_DP_GOLD_HI, alpha);
}

void DrawNeutralAvatar(ImDrawList* dl, ImVec2 centre, float radius,
                       const char* name, float alpha) {
    // FNV-1a. Stable across runs and machines, so a name always maps to the same
    // emblem — std::hash promises neither.
    uint32_t h = 2166136261u;
    if (name) for (const char* p = name; *p; ++p) { h ^= (unsigned char)*p; h *= 16777619u; }
    Medallion(dl, centre, radius, (int)(h % (uint32_t)kAvatarCount),
              theme::HEX_DP_PANEL_T, theme::HEX_DP_DIM, theme::HEX_DP_MUTED, alpha);
}

} // namespace kaidan::profile
