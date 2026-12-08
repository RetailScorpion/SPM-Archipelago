#pragma once

#include <common.h>

/*
    Farore's Wind (user, 2026-12-06): a key item that works as in Ocarina of Time, anywhere in the game,
    paid for with coins instead of magic.

    Using it from the Key Items menu with no warp point asks to set one where Mario stands (free; user,
    2026-12-06: set or cancel). Mario holds it up first, as with any item. With a point
    set, it asks: return to the warp point (25 coins), dispel it, or exit. The point is kept in the save
    (AP_GSW_FARORE) until it's dispelled; returning keeps it. It can't be used where the Return Pipe
    can't (the pause menu's own "not here / not now" flags and Mario's motion, as the Return Pipe's menu
    script checks them).

    It's the game's unused item 232 (ITEM_ID_SPECIAL_ICON: nameless, never given), renamed and given
    its own icon (411, assets/icons/farores_wind.png). It goes straight into the key items, as the key
    Fire Burst does, and the pause menu never takes it away after use (it only removes items 65-215).
    From the server it's item FARORE_ITEM_ID, which plays as the Archipelago item's item-get with its
    icon, like the Progressive Wallet.

    The menu: pluswinKeyItemMain's "bl pouchGetPtr" after A is pressed (game_addresses
    key_item_use_get_pouch) goes to the mod, which starts the menu script for Farore's Wind as the game
    starts the Return Pipe's (PluswinWork keyItemEvt). Choosing to set or return sets the menu's
    selectedItemId to 232, so the menu closes and the game runs getItemUseEvt(232), hooked to return
    the mod's use script. Returning changes map to the point's map, and Mario is put at the point once
    the new map is playing.
*/

namespace mod::farores_wind {

// Farore's Wind from the server (not a game item; the APworld's items.py FARORE_GAME_ID)
constexpr s32 FARORE_ITEM_ID = 1300;
// The game item it is in the key items
constexpr s32 FARORE_KEY_ITEM = 232;

// Renames item 232 and hooks the Key Items menu. Call once at startup.
void init();

// Puts Farore's Wind in the key items, unless it's already there.
void give();

// Its name, description and menu text, or nullptr for other text (game_messages).
const char * message(const char * msgName);

// After each frame: puts Mario at the warp point once the map he returned to is playing.
void tick();

// Each map change: a return under way has now left for the point's map.
void onMapChange();

}
