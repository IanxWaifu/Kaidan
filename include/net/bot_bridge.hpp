#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// net/bot_bridge.hpp  —  A WindBot opponent in a LAN room.
//
// WindBot (third_party/windbot, AGPL-3.0, its own program) is EdoPro's duel AI.
// It joins a game as a client over EdoPro's network protocol, reads the core's
// messages and answers its prompts. Kaidan's host already runs that same core
// and already relays every core message to its guest, so a bot is simply a
// guest that lives on the host's own machine:
//
//   • Launch() opens a listener on 127.0.0.1, starts WindBot.exe pointed at it,
//     and answers its join handshake the way an EdoPro room would.
//   • During the duel the host's relay callback hands every core buffer to
//     OnHostFrame(); the bridge forwards what that seat may see (its own prompts,
//     public moves, the opponent's hidden cards blanked) and refreshes the board
//     data WindBot reads before each of its prompts.
//   • WindBot's answers come back through Pump(), which feeds them to the core
//     as the guest seat's relayed response — the exact path a human guest's
//     answer takes, prompt-tagged so a stale one can never land on a later prompt.
//
// Everything runs on the main thread: non-blocking sockets pumped once a frame.
// ─────────────────────────────────────────────────────────────────────────────
#include <string>
#include <vector>
#include <cstdint>

namespace kaidan::net::bot {

// Start a bot that will play the deck in `ydk_path` (a full path). `name` is
// what the room shows. Returns false if WindBot.exe could not be found or
// started; LastError() says why.
bool Launch(const std::string& ydk_path, const std::string& name);

// Remove the bot: close the link and end the WindBot process.
void Stop();

bool Active();        // a bot has been launched and not stopped
bool Ready();         // it has joined, sent its deck and readied up
bool Connected();     // its link is up (the duel's "is the opponent still here")
const std::string& Name();
const std::string& DeckPath();
const std::string& LastError();

// The host is about to StartDuel. `bot_seat` is the CORE seat the bot plays
// (0 = it takes turn 1). Sends the game-start message WindBot builds its board
// from. Call after the relay callbacks are wired and before StartDuel.
void BeginDuel(int bot_seat, int start_lp,
               int main0, int extra0, int main1, int extra1);

// One relayed host frame, as the engine's send-message callback produces it:
// hex of [prompt serial u16][core message buffer].
void OnHostFrame(const std::string& hex);

// Once a frame: accept/read the socket, run the handshake, and feed any answer
// WindBot sent into the engine.
void Pump();

} // namespace kaidan::net::bot
