#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// dev_net.hpp — DEV ONLY: drive a LAN room and its duel without a person.
//
// Off unless KAIDAN_DEV_NET is set, and only honoured together with
// KAIDAN_DEV_SHOT (the dev-shot run, silent audio, its own quit timer). Used to
// run several clients on one machine against each other — a 2v2 tag duel with
// four game windows — and check from their logs that every seat got the right
// deck, the right partner and opponents, the same life points, and the right
// result screen.
//
//   KAIDAN_DEV_NET="host;port=7921;seat=0;deck=Zefra;mode=tag;lp=16000;nick=P0"
//   KAIDAN_DEV_NET="join;ip=127.0.0.1;port=7921;seat=2;deck=Kegai;nick=P2"
//
// Optional keys: nocheck=1, ban=<forbidden_idx>, bo=<0|1>, tl=<seconds>, pace=<seconds
// between this client's answers>.
// ─────────────────────────────────────────────────────────────────────────────
#include <cstdint>
#include <string>
#include <vector>

namespace kaidan::devnet {

struct Config {
    bool        on    = false;
    bool        host  = false;
    std::string ip    = "127.0.0.1";
    int         port  = 7921;
    int         seat  = 0;
    std::string deck;
    std::string nick  = "Dev";
    int         mode  = 1;       // 0 single, 1 tag
    int         lp    = 0;       // 0 = the room's default
    int         ban   = -1;      // forbidden_idx; -1 = leave as is
    int         bo    = 0;
    int         tl    = 0;       // 0 = leave as is
    float       pace  = 0.25f;
    bool        nocheck = false; // the room's "Don't check deck" (size and contents)
    float       chain_always = 0; // chain=always:<s>: Always Pause for the duel's first <s>
                                  // seconds, then back to the default mode
};
const Config& Get();
bool On();

// FNV-1a over a deck's main then extra ids, for comparing what one client sent
// with what another one received.
uint64_t DeckHash(const std::vector<uint32_t>& main, const std::vector<uint32_t>& extra);

// Every frame from App: answers this client's own prompts in a running net
// duel, watches life points, the link and frame times, and logs the result.
void Tick(bool on_duel_screen);

// True once this client's duel has ended and its result has been logged.
bool Finished();

// Called by the duel screen when its result notice settles on an outcome.
void NoteResultScreen(int outcome, const char* title);

} // namespace kaidan::devnet
