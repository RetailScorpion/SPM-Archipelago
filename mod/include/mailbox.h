#pragma once

#include <common.h>

/*
    The mailbox: a block of memory the mod and the Archipelago client share.

    The client runs on the PC and can read and write the game's memory through Dolphin. It finds the
    mailbox by searching memory for MAILBOX_MAGIC, then:
      - writes items from the server into it, for the mod to give to Mario
      - reads which locations the mod has seen checked
      - writes the seed's settings (cutscenes, starting Pure Hearts, what each special location holds)

    The layout below is copied in apworld/spm/game_link.py. Every field must stay at the same place
    (the numbers in the left margin are byte offsets); changing one means changing both sides and
    MAILBOX_VERSION.

    Item and location lists are "ring buffers": a fixed-size list used in a circle. The writer puts
    entry number N at position N % size and then adds 1 to its count; the reader keeps its own count
    of entries it has dealt with, and anything between the two counts is waiting.
*/

namespace mod::mailbox {

#define MAILBOX_MAGIC "SPMAP_MAILBOX_v1"
#define MAILBOX_VERSION 25

#define MAILBOX_RECV_SIZE 16  // items from the server waiting to be given
#define MAILBOX_SENT_SIZE 32  // locations waiting to be read by the client
#define MAILBOX_HINT_SIZE 8   // hint requests waiting to be read by the client

// recvItems: this bit marks an item that was already given in the game (one of this world's items
// found here); the mod only counts it as handled
#define RECV_ALREADY_GIVEN 0x8000

// debugFlags bits, for testing without a seed
#define DEBUG_JOINS_GIVE_NOTHING 0x1      // Pixl joins mark their location but give nothing
#define DEBUG_JOINS_GIVE_PLACEHOLDER 0x2  // Pixl joins give placeholderItem instead of the Pixl

// What the mod is doing right now (modState)
enum ModState : u32
{
    STATE_BOOT = 0,     // mod loaded, no save loaded yet
    STATE_TITLE = 1,    // no save loaded: title screen, game over or file select
    STATE_IN_GAME = 2,  // playing in a map: items can be given
    STATE_IN_GAME_VANILLA = 3,  // playing a vanilla file (game_mode): the client leaves it alone
};

struct Mailbox
{
/* 0x00 */ char magic[16];        // filled in at startup, so the mod file itself doesn't match a search
/* 0x10 */ u32 version;
/* 0x14 */ u32 modState;          // ModState, written by the mod

    // Client -> game: items from the server to give
/* 0x18 */ u32 recvCount;         // written by the client
/* 0x1C */ u32 recvHandled;       // written by the mod
/* 0x20 */ u16 recvItems[MAILBOX_RECV_SIZE]; // game item ids

    // Game -> client: locations (only the developer tools read these now)
/* 0x40 */ u32 sentCount;         // written by the mod
/* 0x44 */ u32 sentAcked;         // written by the client
/* 0x48 */ u32 sentLocations[MAILBOX_SENT_SIZE];

    // Developer tools
/* 0xC8 */ void * storyState;     // story_progress::StoryState, for the tools to display
/* 0xCC */ u32 warpRequest;       // a tool sets 1 after filling warpMap/warpDoor; the mod clears it
/* 0xD0 */ char warpMap[16];      // map to warp to
/* 0xE0 */ char warpDoor[32];     // door to arrive by; empty = the map's default spot
/* 0x100 */ u32 debugFlags;       // DEBUG_* bits
/* 0x104 */ u32 placeholderItem;  // item for DEBUG_JOINS_GIVE_PLACEHOLDER; 0 = Gold Bar
/* 0x108 */ u16 joinItems[12];    // what each Pixl's join gives (index = item id - 220); 0 = no
                                  // override, JOIN_ITEM_OTHER_WORLD = another world's item

    // Archipelago: the mod fills these in, the client writes into what they point at
/* 0x120 */ u32 relfBase;         // where the game's relF.rel file starts in memory (item placements
                                  // are written at offsets into that file)
/* 0x124 */ u32 savedRecvCount;   // items from the server the loaded save has handled; 0xFFFFFFFF = no save
/* 0x128 */ void * locNames;      // archipelago_item::LocName[locNamesMax]: item and player names for
                                  // locations holding other worlds' items
/* 0x12C */ u32 locNamesMax;

    // Seed settings, written by the client
/* 0x130 */ u32 playCutscenes;    // unused since 2026-11-05: skipping is an in-game setting now (options_menu)

    // What each story gift location holds (story_gifts order), written by the client:
    // 0 = its vanilla item, JOIN_ITEM_OTHER_WORLD = another world's item
/* 0x134 */ u16 giftItems[8];

    // The Pure Hearts the seed starts with (bit N - 1 = heart N), written by the client.
    // STARTING_HEARTS_NO_CLIENT until then, which opens every door without giving any heart
/* 0x144 */ u32 startingHearts;

    // Counts up every frame while a save is loaded. The client only reads checks while it moves:
    // Dolphin's "reset" keeps memory, so the old mailbox still says "in game" while the game reboots
/* 0x148 */ u32 gameFrames;

    // The Sammer Guy gates that play (the sammer_duels option), written by the client: one bitmask per
    // group (the story's 20, then the post-game's four groups of 25), bit 0 = the group's first gate.
    // 0 (no client) = every gate
/* 0x14C */ u32 sammerGates[5];

    // The client's connection, written by the client on every check (twice a second): 1 while it's
    // connected to the Archipelago server, and the gameFrames it last read. If the client closes,
    // that stops moving, so the mod knows it's gone too (connection_status)
/* 0x160 */ u32 serverConnected;
/* 0x164 */ u32 clientFrame;

    // What each chapter's Pure Heart location holds (index = chapter - 1, chapters 1-7), written by
    // the client: 0 = its vanilla heart, JOIN_ITEM_OTHER_WORLD = an Archipelago item (another world's,
    // or one of this world's Pure Hearts), else a game item
/* 0x168 */ u16 heartLocItems[8];

    // What opens Chapter 8's door and what the final battle needs (endgame_requirements), written by
    // the client: a kind (ENDGAME_*) and a count each. Kind 0 (no client): the door needs Chapters 1-7
    // finished, and the battle nothing
/* 0x178 */ u32 castleRequirement[2];
/* 0x180 */ u32 finalRequirement[2];

    // 1 when the starting doors' Pure Hearts are items to find (a requirement counts Pure Hearts):
    // those doors still start open, but their hearts aren't given. Written by the client
/* 0x188 */ u32 startingHeartsInPool;

    // 1 once the client has put the seed's items in the game for the loaded save; the mod sets 0
    // whenever no save is loaded (loading one reloads the vanilla items). While 0, locations give
    // nothing and are logged as collected offline (offline_checks)
/* 0x18C */ u32 seedPlaced;

    // The seed's yes/no settings (SEED_FLAG_* bits). Written by the client; 0 without one
/* 0x190 */ u32 seedFlags;

    // Game -> client: locations to hint (item_tattles: Tippi tattled their Archipelago item), as save
    // flags. A ring buffer like sentLocations; the client sends each one as a hint
/* 0x194 */ u32 hintCount;        // written by the mod
/* 0x198 */ u32 hintAcked;        // written by the client
/* 0x19C */ u16 hintFlags[MAILBOX_HINT_SIZE];

    // The seed and slot the client is connected to, as a number (never 0), written by the client while
    // it's in a slot; 0 = none. A file keeps the first one it sees, and won't play with another (save_lock)
/* 0x1AC */ u32 seedId;

    // Death Link (death_link): whether the loaded save has it on (its Options setting), how many times
    // Mario has died with it on, and how many deaths the client has received from other players
/* 0x1B0 */ u32 deathLinkOn;      // written by the mod
/* 0x1B4 */ u32 deathsSent;       // written by the mod
/* 0x1B8 */ u32 deathsReceived;   // written by the client

    // What each later story gift location holds (story_gifts GIFT_WHACKA on, index = gift - 8), like
    // giftItems, which is full. Written by the client
/* 0x1BC */ u16 lateGiftItems[8];
};
static_assert(sizeof(Mailbox) == 0x1CC);

// seedFlags: 7-3's big cloud is there from the start (big_cloud_requires_peach_reunion off)
#define SEED_FLAG_BIG_CLOUD_EARLY 0x1
// seedFlags: the starting character, 0 Mario, 1 Peach, 2 Bowser, 3 Luigi (starting_character.h)
// seedFlags: tattle checks are on (tattle_checks.h)
#define SEED_FLAG_TATTLE_CHECKS 0x2
// seedFlags: the YAML's death_link is on: a file new to the seed starts with Death Link on (death_link.h)
#define SEED_FLAG_DEATH_LINK 0x4
#define SEED_START_CHARACTER_SHIFT 8
#define SEED_START_CHARACTER_MASK 0x3
// seedFlags: progressive wallets (wallet.h): 0 off, 1 four wallets (99 to 999), 2 a fifth with no limit
#define SEED_WALLET_SHIFT 12
#define SEED_WALLET_MASK 0x3
#define SEED_WALLET_OFF 0
#define SEED_WALLET_ON 1
#define SEED_WALLET_INFINITE 2

#define STARTING_HEARTS_NO_CLIENT 0xFFFFFFFF

// joinItems / giftItems value: the location holds another world's item
#define JOIN_ITEM_OTHER_WORLD 0xFFFF

extern Mailbox gMailbox;

// Clears the mailbox and writes its magic, version and starting values. Call once at startup.
void init();

// Looks at the next item from the server without taking it. Returns false if none is waiting.
bool peekReceived(s32 * itemId);

// Takes the item peekReceived returned off the list (it has been given).
void commitReceived();

// Puts a location on the list for the client. Returns false if the list is full.
bool sendLocation(u32 locationId);

// Asks the client to hint the location with this save flag. Returns false if the list is full.
bool requestHint(u16 flag);

}
