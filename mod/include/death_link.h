#pragma once

#include <common.h>

/*
    Death Link: when Mario dies, everyone else playing with Death Link dies too, and the other way round.

    It's a setting in the Options window (OPTION_DEATH_LINK), so each file has it on or off and it can
    be changed in game. The YAML's death_link only sets where it starts: a file new to the seed turns it
    on when the seed has death_link on (onFileClaimed).

    The mod tells the client through the mailbox: deathLinkOn (the loaded save's setting, which the
    client turns into its DeathLink tag) and deathsSent (counted up on each game over with it on). The
    client counts deathsReceived up for each death from another player, and the mod hits Mario for 999
    damage (the game's own damage, so he plays his death and the game over follows). The hit waits until
    the player has control (no scene, menu or text box). The game over it causes isn't sent back out:
    a flag, not a timer, marks it until that game over or until Mario is revived (a Life Shroom).
*/

namespace mod::death_link {

// Each frame with a randomizer save loaded (and not one from another seed): applies deaths from other
// players and keeps the mailbox's deathLinkOn up to date.
void tick();

// Each frame of the game over screen, before the save is let go: counts Mario's death for the client.
void onGameOver();

// The title, file select and game over screens: deaths that arrive with no save loaded are dropped.
void onNoSaveLoaded();

// The loaded save was just claimed for this seed (save_lock): turns the setting on if the seed asks.
void onFileClaimed();

}
