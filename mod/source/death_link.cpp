#include <common.h>
#include <spm/mario.h>
#include <spm/mario_pouch.h>
#include <wii/os.h>

#include "death_link.h"
#include "game_mode.h"
#include "mailbox.h"
#include "options_menu.h"
#include "save_lock.h"

namespace mod::death_link {

#define LINK_DAMAGE 999

static bool sOn;           // the loaded save's setting, as of the last frame in game
static u32 sHandled;       // deathsReceived already dealt with
// Mario was knocked out by another player's death: the game over that follows is that death, so it
// isn't sent back out. No timer: it lasts until that game over, or until he's back on his feet (a Life
// Shroom), however long a pause or the death animation takes
static bool sLinkDeath;
static bool sGameOverSeen;  // this game over has been looked at already

static bool playerHasControl()
{
    return !spm::mario::marioCtrlOffChk() && !spm::mario::marioKeyOffChk();
}

void tick()
{
    mailbox::Mailbox & mb = mailbox::gMailbox;
    sGameOverSeen = false;
    spm::mario_pouch::MarioPouchWork * pouch = spm::mario_pouch::pouchGetPtr();
    if (sLinkDeath && pouch->hp > 0)
    {
        sLinkDeath = false;  // revived: a later death is his own
        wii::os::OSReport("[spmap] deathlink: Mario was revived\n");
    }
    sOn = !game_mode::vanilla() && options_menu::get(options_menu::OPTION_DEATH_LINK);
    mb.deathLinkOn = sOn ? 1 : 0;
    u32 received = mb.deathsReceived;
    if (received == sHandled)
        return;
    if (!sOn)
    {
        sHandled = received;  // off: other players' deaths pass by
        return;
    }
    // Wait for a moment Mario could be hit: not in a scene, a menu or a text box
    if (!playerHasControl() || sLinkDeath || pouch->hp <= 0)
        return;
    spm::mario::MarioWork * mario = spm::mario::marioGetPtr();
    s32 damage = pouch->hp > LINK_DAMAGE ? pouch->hp : LINK_DAMAGE;
    spm::mario::marioTakeDamage(&mario->position, 0, damage);
    // Hit while he can't be (just hurt, or a star): tried again next frame
    if (pouch->hp > 0)
        return;
    sHandled = received;
    sLinkDeath = true;
    wii::os::OSReport("[spmap] deathlink: Mario hit for %d by another player's death\n", damage);
}

void onGameOver()
{
    if (sGameOverSeen)
        return;
    sGameOverSeen = true;
    if (!sOn || save_lock::kicking())
        return;  // off, or the save lock's way back to the title
    if (sLinkDeath)
    {
        wii::os::OSReport("[spmap] deathlink: game over from another player's death, not sent\n");
        return;
    }
    mailbox::gMailbox.deathsSent++;
    wii::os::OSReport("[spmap] deathlink: Mario died, death %u sent\n", mailbox::gMailbox.deathsSent);
}

void onNoSaveLoaded()
{
    sHandled = mailbox::gMailbox.deathsReceived;
    sLinkDeath = false;
}

void onFileClaimed()
{
    if (mailbox::gMailbox.seedFlags & SEED_FLAG_DEATH_LINK)
    {
        options_menu::set(options_menu::OPTION_DEATH_LINK, true);
        wii::os::OSReport("[spmap] deathlink: on for this file (the seed's death_link)\n");
    }
}

}
