#pragma once
// What each version changed, newest first, as shown in the Recent Updates window.
// "**x**" alone on a line is a heading, "- " a point; **x** inside a line stands out.
// A new release gets its entry here, on top, before it is built.

namespace kaidan::ui {
struct ChangeEntry { const char* version; const char* date; const char* text; };
static const ChangeEntry kChangelog[] = {
    { "0.4.6", "Dec 30, 2026",
      "**Cut-In Alpha**\n"
      "- New Cut-Ins, and all of them now last about two and a half to three seconds.\n"
      "**Recent Updates**\n"
      "- Cards that got a new Cut-In are now listed under Cards, next to the new and changed ones, and the notice on the main menu shows them too.\n"
      "**Card updates**\n"
      "- A file that doesn't arrive, or arrives damaged, is now downloaded again right away. Before, it could stay missing until the next start.\n"
      "**Fixed**\n"
      "- Cards with ? as ATK or DEF now show ? in the Deck Editor's search list instead of a negative number.\n" },
    { "0.4.5", "Dec 28, 2026",
      "**Cut-In Alpha**\n"
      "- Cut-ins are shorter and snappier.\n" },
    { "0.4.4", "Dec 27, 2026",
      "**Kick button**\n"
      "- The host of a Multiplayer or LAN room can remove a player or spectator with the X next to their name.\n"
      "**Cut-In Alpha**\n"
      "- Cut-ins play a little faster.\n"
      "**Fixed**\n"
      "- A new room no longer shows the players from the room you hosted before.\n"
      "- A player who leaves a room and joins again keeps their name instead of showing as Guest.\n"
      "- Test Hand always puts you in the first seat, even right after an online duel where you went second.\n"
      "- Scrolling quickly in Settings no longer stops and starts when the mouse moves.\n" },
    { "0.4.3", "Dec 27, 2026",
      "**Cut-In Alpha**\n"
      "**Fixed**\n"
      "- When a card forces another card to activate, the text lit up in the card preview is now the effect that is really used. Before, it could be the wrong one.\n" },
    { "0.4.2", "Dec 26, 2026",
      "**Adding cards from the Deck**\n"
      "- A card added from the Deck now slides out of it toward its player, turns over and goes to the hand. Several go one after another. You can turn it off in Settings, under Card Animations (**Added from the Deck**).\n"
      "- Cards that turn over on their way to the hand or back to the Deck now do it in one smooth turn.\n"
      "**Battle log**\n"
      "- Cards added or returned to the hand are no longer logged as draws. The log says which card it was, unless your opponent added it without showing it.\n" },
    { "0.4.1", "Dec 25, 2026",
      "**Chain preview fixed**\n"
      "- When a card forces another card to activate, the forced card now shows in the chain preview at the side. Before, the preview stayed on the first card or showed nothing.\n"
      "- Forced cards also get their pop-up, glow, sound and battle log line, like any other activation.\n"
      "- A new chain that starts right after another can no longer show the old card's picture.\n" },
    { "0.4.0", "Dec 25, 2026",
      "**Recent Updates**\n"
      "- A new button on the main menu shows what each version changed, and which cards your repositories added or updated.\n"
      "- Pick an updated card to compare it before and after: stats, text, effect and artwork.\n"
      "- A notice in the bottom left corner tells you when an update is ready or new cards have arrived.\n"
      "**Saved boards** (test duels, in the SYS menu)\n"
      "- **Save Board** keeps the whole duel under a name, and **Load Board** brings it back exactly: how each card was Summoned, once per turn limits and lasting effects included.\n"
      "- **Reload Board** goes straight back to the last one, even after the duel has ended.\n"
      "- Buttons that can't be used while cards are resolving are now greyed out.\n"
      "**New card animations** (each can be turned off in Settings, under Card Animations)\n"
      "- **Summons from the Graveyard:** the pile opens and the card climbs out.\n"
      "- **Flip Summons** drop with a little dust, more for higher Levels.\n"
      "- **Tokens** go back to smoke when they leave.\n"
      "- **Counter Traps** slam down on the chain link they answer.\n"
      "- **Battle:** direct attacks lean the view toward the player hit, and two monsters that destroy each other break on one another.\n"
      "- **Returning to the hand or Deck:** cards are swept up and carried back, several at a time.\n"
      "- **Cards sent from the Deck** go faster the more there are.\n"
      "- **Field Spells** give the table a little of their colour.\n" },
    { "0.3.4", "Dec 24, 2026",
      "**Summons play out first**\n"
      "- Prompts now wait until a Summon has finished playing, so no window covers the animation. This goes for effect questions, effect choices, declaring, card picks and the Effect Window banner.\n"
      "- A right-click during a Summon can't pass on an effect you haven't been shown yet.\n"
      "**Smaller windows**\n"
      "- \"Use this effect?\" and \"Choose an effect\" are about 30% narrower and also shorter, so you can see more of the field. They only get wider for long effects.\n"
      "- The Attribute, Type and battle position windows are smaller too.\n" },
    { "0.3.3", "Dec 24, 2026",
      "**New windows in duels**\n"
      "- **Declaring an Attribute** shows each Attribute's symbol. Cards can now let you pick several at once.\n"
      "- **Declaring a card name** helps you find it, with suggestions from cards both players can already see.\n"
      "- The other prompts match the new look.\n"
      "**Easier selections**\n"
      "- The count goes up with every card you pick, and it is much easier to read.\n"
      "- The window stays open until you have picked everything.\n"
      "- Graveyard, Deck and other card lists are one row again, scrolling left to right.\n"
      "**Better looking**\n"
      "- Cards and piles have a proper edge instead of looking paper thin.\n"
      "- Excavated cards stay in place on top of the Deck.\n"
      "- Reveals and Set cards flipping up are faster.\n"
      "- Cards Summoned from the Graveyard rise out whole.\n"
      "**Fixed**\n"
      "- The screen no longer flashes black on the final attack, and the zone lines move with the field.\n"
      "- No more grey strip on the side of cards resolving in a chain.\n"
      "- Monsters unaffected by effects: the outline follows the floating card, and ATK/DEF no longer jitters.\n"
      "- Naming a new deck: you can start typing right away.\n" },
    { "0.3.2", "Dec 23, 2026",
      "**New animations** (each can be turned off in Settings, under Card Animations)\n"
      "- **Battle:** a much heavier winning blow, attacks that pierce through Defense, and a new look for the arrow attack style.\n"
      "- **Rank-Up:** the old Xyz Monster's materials rise and forge the new one.\n"
      "- **Co-Linked monsters:** a current runs between arrows that point at each other.\n"
      "- **Cards sent from the Deck** turn over and spill to where they go.\n"
      "- **Activations** light up on the field too: gold for monsters, teal for Spells, magenta for Traps.\n"
      "- **Field Spell art** spreads across the mat over the old one.\n"
      "- **Better looking:** flipping cards, excavating, and Astral Monsters swapping places.\n"
      "**Card backs**\n"
      "- Redrawn covers, plus a band around the edge that you choose separately. Find both in Settings, under Card Back.\n"
      "- Cards now have a little thickness.\n"
      "**Sharper pictures**\n"
      "- Card backs, cards, battle log icons, attributes, levels, buttons and numbers are crisp at every screen size, from 720p to 4K.\n"
      "**Fixed**\n"
      "- A crash when using Vulkan graphics.\n"
      "- The Astral Summon effect only plays when the monsters connect.\n" },
    { "0.3.1", "Dec 23, 2026",
      "**New card animations** (each can be turned off in Settings, under Card Animations)\n"
      "- **On the field:** Link Arrows light up the zones they point to, even if the arrows change. Barriers on cards that can't be destroyed, chains on cards that can't attack or use effects, a hover for unaffected cards, an aura on the strongest monster, and a light showing who owns a stolen card.\n"
      "- **Battle:** attacks hit in the attacker's Attribute, and harder the bigger the ATK difference. New looks for stopped attacks and changing battle position.\n"
      "- **Effects:** negating, targeting, ATK/DEF changes, taking control, equipping, discarding, gaining LP, and cards flipping face-up.\n"
      "- **Coming and going:** Summons from the Graveyard, returns from banishment, Astral monsters, detached Xyz Materials, setting cards, and many cards destroyed at once.\n"
      "- **Ambush and Manifest:** these aren't officially in the game yet, but their animations are.\n"
      "**Deck editor**\n"
      "- Click a dropdown (decks, categories, banlist and so on), then use the Up and Down arrow keys to step through it. Changing decks this way asks to save first.\n"
      "**Fixed**\n"
      "- Test duels: you can put cards on your opponent's field again.\n"
      "- A Link Summon prompt no longer shows up blank.\n"
      "- Replays: cards destroyed together count as one step.\n" },
    { "0.3.0", "Dec 22, 2026",
      "**New in duels**\n"
      "- Card animations: destroyed cards burn or break apart, banished cards vanish into a rift, materials travel as coloured orbs, and big monsters land harder. Turn any of them on or off in Settings, under Card Animations.\n"
      "- Cards in a chain line up beside the board, and RESOLVE appears when the chain starts to resolve.\n"
      "- Coins and dice are thrown over the board and show their results.\n"
      "- New counters, Pendulum Zone badges and turn glow. Field Spells can show their art on the field.\n"
      "- Card pictures in the battle log (optional).\n"
      "- New sounds for chains, coins, dice, and cards going to the Graveyard, banished pile or Deck. Turn on \"Master Duel Sound Effects\" in Settings, under Audio, to hear them all.\n"
      "- Test duels: roll dice or toss a coin from the SYS menu.\n"
      "**Fixed**\n"
      "- Setting a Trap from the Graveyard no longer plays the destruction sound.\n"
      "- Pendulum scale gems on the mat are smooth again.\n" },
    { "0.2.2", "Dec 21, 2026",
      "Long effect prompts now wrap onto new lines inside the Yes/No box. In the card editor, closing the crop window without Use Crop puts the crop back the way it was.\n" },
    { "0.2.1", "Dec 20, 2026",
      "Bot opponents are now included (earlier installs were missing them), and the bot no longer disconnects after an effect swaps an Xyz Monster with its material.\n" },
    { "0.2.0", "Dec 20, 2026",
      "Beta: Manifest and Ambush typings, animated foils, card editor fixes.\n" },
    { "0.1.0", "Dec 19, 2026",
      "First public release of Kaidan TCG.\n" },
};
} // namespace kaidan::ui
