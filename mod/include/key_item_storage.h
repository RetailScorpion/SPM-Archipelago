#pragma once

#include <common.h>

/*
    Key item storage: extra room for key items.

    Mario can carry 32 key items, but the game has 48. Vanilla never needs room for them all at
    once, since story keys get used up along the way; a randomizer can hand them out in any order.
    So when a key item arrives while all 32 slots are full, it goes into storage instead (32 more
    slots, kept in the save file), and a red notice says so on screen.

    Stored items don't count as carried. SPM Archipelago Tools (client/ap_tools.py) swaps them with
    carried ones.
*/

namespace mod::key_item_storage {

#define KEY_STORAGE_SLOTS 32

// Whether all 32 key item slots are taken.
bool keyItemsFull();

// Puts a key item in storage and shows the notice. Returns false if storage is full too.
bool store(s32 itemId);

// Puts the Return Pipe, the Save Block and Farore's Wind first in the key items, in that order, and
// the rest after them in the order they came (user, 2026-12-06). Call after a key item is added.
void orderKeyItems();

// Shows a red notice on screen for a few seconds (also used for other messages, like the final
// battle's requirement).
void showNotice(const char * text);

// Draws the notice while it lasts. Call every frame in game.
void tick();

}
