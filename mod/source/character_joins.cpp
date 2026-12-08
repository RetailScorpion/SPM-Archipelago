#include <common.h>
#include <evt_cmd.h>
#include <spm/evt_item.h>
#include <spm/evt_mario.h>
#include <spm/evt_npc.h>
#include <spm/evt_pouch.h>
#include <spm/evt_shop.h>
#include <spm/evt_sub.h>
#include <spm/evtmgr_cmd.h>
#include <spm/mario_pouch.h>
#include <spm/swdrv.h>
#include <wii/os.h>

#include "game_mode.h"
#include "starting_character.h"
#include "character_joins.h"
#include "cutscene_skips.h"
#include "game_addresses.h"
#include "mailbox.h"
#include "save_data.h"
#include "script_patching.h"
#include "story_gifts.h"
#include "story_progress.h"

namespace mod::character_joins {

using namespace mod::script_patching;

// Characters, as the game's evt_mario_set_character takes them; as items they're 216 + character
#define CHARACTER_PEACH 1
#define CHARACTER_BOWSER 2
#define CHARACTER_LUIGI 3
#define CHARACTER_ITEM_BASE 216

#define ITEM_SPICY_SOUP 165
#define ITEM_FIRE_BURST 65
#define NPC_PROPERTY_TALK 9  // evt_npc_set_property: the script that runs when Mario talks to the NPC

// A story value past every real one, for patches that should always pass
#define STORY_VALUE_NEVER 30000

// AP_GSW_PEACH_SCENE when Peach's join scene is due: past the hub's fixed value, so the patched
// "story value smaller than" case passes. 0 (never) otherwise
#define PEACH_SCENE_ON (STORY_HUB_VALUE + 1)

// ---- The patches ----

enum PatchKind
{
    CHAR_JOIN,   // the "switch to character a" call -> ap_char_join: collects gift location b, then
                 // switches only if Mario has the character
    GIFT_GATE,   // IF_LARGE_EQUAL(story value, a) -> IF_EQUAL(gift location b's flag, 0)
    ALWAYS,      // IF_SMALL(story value, a) -> IF_SMALL(story value, STORY_VALUE_NEVER): always true
    CASE_GSW,    // CASE_SMALL(a) -> CASE_SMALL(save byte b)
    SKIP,        // a call with a arguments to function b (SkippableCall) -> does nothing
    PEACH,       // command b on the story value (with value a, unless b is a SWITCH) -> the same
                 // command on Peach's chain value instead
    PEACH_JOIN,  // RUN_EVT(Peach's join scene, at relF offset a) -> RUN_EVT(ap_peach_join_evt)
    PEACH_TALK,  // Peach's talk script (at relF offset a) -> ap_peach_soup_evt
    REUNION,     // a reunion's "make character a selectable again" call (0x8010c27c(1, a)) -> ap_reunion:
                 // collects gift location b first
    SWITCH_HELD, // a scene's "switch to character a" call -> ap_switch_if_held (no location)
};

struct Patch
{
    PatchKind kind;
    u32 offset;  // bytes from the start of relF's script section, or of Saffron's script
    s32 a, b;
    const char * what;
};

// Each one was checked against the game's original words (see DESIGN.md)
static const Patch sPatches[] = {
    // Peach in Flipside (mac_01): unconscious with Merlon while the chain is 60-62
    {PEACH, 0x02f8c, 60, EVT_CMD(2, OP_IF_LARGE_EQUAL), "Peach: mac_01 Peach and Merlon (from)"},
    {PEACH, 0x02f98, 63, EVT_CMD(2, OP_IF_SMALL), "Peach: mac_01 Peach and Merlon (to)"},
    {PEACH, 0x0317c, 60, EVT_CMD(2, OP_IF_LARGE), "Peach: mac_01 Merlon's spot"},
    {PEACH, 0x036e4, 0, EVT_CMD(1, OP_SWITCH), "Peach: mac_01 unconscious scene trigger"},
    {PEACH, 0x02908, 61, EVT_CMD(2, OP_SET), "Peach: mac_01 unconscious scene end"},
    {PEACH_TALK, 0x03168, 0x00230, 0, "Peach: talk with the Spicy Soup"},
    // (Giving the soup at 61, before Saffron, walks a townsperson over who never arrives: that check
    // always takes the "after Saffron" branch, patched in hub_story_fixes)

    // Peach's join scene in Flipside Tower (mac_02), entered from Merlon's house
    {PEACH, 0x19c78, 61, EVT_CMD(2, OP_IF_LARGE_EQUAL), "Peach: mac_02 scene actors (from)"},
    {PEACH, 0x19c84, 63, EVT_CMD(2, OP_IF_SMALL), "Peach: mac_02 scene actors (to)"},
    {PEACH, 0x0d4ec, 63, EVT_CMD(2, OP_SET), "Peach: join scene end"},
    // The scene's SWITCHes whose other cases the hub value never reaches: who counts as inside
    // Merlon's house (61-62 adds the Mario NPC the scene waits for), its music and its sound
    {PEACH, 0x1aee0, 0, EVT_CMD(1, OP_SWITCH), "Peach: Merlon's house NPCs"},
    {PEACH, 0x1bab4, 0, EVT_CMD(1, OP_SWITCH), "Peach: scene music"},
    {PEACH, 0x1bb6c, 0, EVT_CMD(1, OP_SWITCH), "Peach: scene sound"},
    {PEACH_JOIN, 0x1bdf4, 0xca08, 0, "Peach: join scene without Peach"},
    // mac_02 runs the join scene for CASE_SMALL(63) of its story value SWITCH; the case now compares
    // with a save byte onMapChange sets once the chain reaches 61-62
    {CASE_GSW, 0x1bdd4, 63, AP_GSW_PEACH_SCENE, "Peach: join scene trigger"},
    {SKIP, 0xcaf8, 1, CALL_ADD_ITEM, "Peach: vanilla join"},
    {CHAR_JOIN, 0xcb04, CHARACTER_PEACH, story_gifts::GIFT_PEACH, "Peach join"},

    // Bowser: 3-1 (ta1_04), after his fight
    {SKIP, 0x74744, 1, CALL_ADD_ITEM, "Bowser: vanilla join"},
    {CHAR_JOIN, 0x74724, CHARACTER_BOWSER, story_gifts::GIFT_BOWSER, "Bowser join"},

    // Luigi: the Underwhere (an1_07) plays his scene for story values 295-296; now until collected
    {GIFT_GATE, 0xede0c, 295, story_gifts::GIFT_LUIGI, "Luigi: join scene"},
    {ALWAYS, 0xede18, 297, 0, "Luigi: join scene (upper bound)"},
    {SKIP, 0xeda4c, 1, CALL_ADD_ITEM, "Luigi: vanilla join"},
    {CHAR_JOIN, 0xeda20, CHARACTER_LUIGI, story_gifts::GIFT_LUIGI, "Luigi join"},

    // The reunions (user, 2026-11-05): Bowser in 7-2 (an2_04, the end of the scene after his fight,
    // relF file 0x1a30e4) and Peach in 7-3 (an3_06, her talk script, 0x1b29f4). Peach's scene also
    // switches Mario to her (0x1b28f4), which breaks his controls without her
    {REUNION, 0xf3de4, CHARACTER_BOWSER, story_gifts::GIFT_BOWSER_REUNION, "Bowser rejoins"},
    {REUNION, 0x1036f4, CHARACTER_PEACH, story_gifts::GIFT_PEACH_REUNION, "Peach rejoins"},
    {SWITCH_HELD, 0x1035f4, CHARACTER_PEACH, 0, "Peach rejoins: switch to Peach"},
};

// Saffron's cooking script (in the main program), offsets from saffronCookingScript: her Spicy
// Soup for Peach (story values 61-62) follows Peach's chain value
static const Patch sSaffronPatches[] = {
    {PEACH, 0x020, 61, EVT_CMD(2, OP_IF_EQUAL), "Saffron: first visit"},
    {PEACH, 0x150, 62, EVT_CMD(2, OP_SET), "Saffron: soup already held (first visit)"},
    {PEACH, 0x200, 62, EVT_CMD(2, OP_SET), "Saffron: soup already held"},
    {PEACH, 0x284, 62, EVT_CMD(2, OP_IF_EQUAL), "Saffron: soup cooked"},
    {PEACH, 0x40c, 62, EVT_CMD(2, OP_IF_EQUAL), "Saffron: menu cancelled"},
    {PEACH, 0x45c, 61, EVT_CMD(2, OP_IF_LARGE_EQUAL), "Saffron: only a Fire Burst (from)"},
    {PEACH, 0x468, 62, EVT_CMD(2, OP_IF_SMALL_EQUAL), "Saffron: only a Fire Burst (to)"},
    {PEACH, 0x54c, 0, EVT_CMD(1, OP_SWITCH), "Saffron: cooking declined"},
    {PEACH, 0x5a8, 0, EVT_CMD(1, OP_SWITCH), "Saffron: cooking line"},
    {PEACH, 0x858, 0, EVT_CMD(1, OP_SWITCH), "Saffron: cooking message"},
    {PEACH, 0xa1c, 61, EVT_CMD(2, OP_IF_EQUAL), "Saffron: soup result (61)"},
    {PEACH, 0xa5c, 62, EVT_CMD(2, OP_IF_EQUAL), "Saffron: soup result (62)"},
    {PEACH, 0xb88, 61, EVT_CMD(2, OP_IF_EQUAL), "Saffron: soup handed over (61)"},
    {PEACH, 0xbb8, 62, EVT_CMD(2, OP_SET), "Saffron: soup handed over (61) end"},
    {PEACH, 0xbd4, 62, EVT_CMD(2, OP_IF_EQUAL), "Saffron: soup handed over (62)"},
    {PEACH, 0xc04, 62, EVT_CMD(2, OP_SET), "Saffron: soup handed over (62) end"},
    {PEACH, 0xc20, 61, EVT_CMD(2, OP_IF_EQUAL), "Saffron: soup held (61)"},
    {PEACH, 0xc84, 62, EVT_CMD(2, OP_SET), "Saffron: soup held (61) end"},
    {PEACH, 0xca0, 62, EVT_CMD(2, OP_IF_EQUAL), "Saffron: soup held (62)"},
    {PEACH, 0xd04, 62, EVT_CMD(2, OP_SET), "Saffron: soup held (62) end"},
};

// ---- Script functions the patched scenes call ----
// (Each returns 2, which tells the script engine the function has finished.)

// Whether this character is in Mario's party.
static bool haveCharacter(s32 character)
{
    for (auto & info : spm::mario_pouch::pouchGetPtr()->characters)
    {
        if (info.itemType == CHARACTER_ITEM_BASE + character)
            return true;
    }
    return false;
}

// Which gift location each character's join scene collects (filled in from the CHAR_JOIN patches)
static story_gifts::Gift sCharacterGift[CHARACTER_LUIGI + 1];

// ap_char_join(character): a character's join scene. Collects its location (once), then switches
// to the character only if Mario has them.
static EVT_DEFINE_USER_FUNC(ap_char_join)
{
    s32 character = spm::evtmgr_cmd::evtGetValue(evt, evt->pCurData[0]);
    if (isFirstCall)
        story_gifts::collectGift(sCharacterGift[character]);
    if (!haveCharacter(character))
    {
        wii::os::OSReport("[spmap] joins: character %d not in the party, staying as is\n", character);
        return 2;
    }
    return spm::evt_mario::evt_mario_set_character(evt, isFirstCall);
}

// The game's "make a character selectable or not" script function (0x8010c27c(on, character item))
#define SET_CHARACTER_SELECTABLE 0x8010c27c
static s32 (*const sSetCharacterSelectable)(spm::evtmgr::EvtEntry *, bool) =
    reinterpret_cast<s32 (*)(spm::evtmgr::EvtEntry *, bool)>(SET_CHARACTER_SELECTABLE);

// Which gift location each reunion collects (filled in from the REUNION patches)
static story_gifts::Gift sReunionGift[CHARACTER_LUIGI + 1];

// ap_reunion(1, character item): a reunion's end. Collects its location (once), then does what the
// vanilla call did (the character selectable again; nothing if Mario hasn't got them).
static EVT_DEFINE_USER_FUNC(ap_reunion)
{
    s32 character = spm::evtmgr_cmd::evtGetValue(evt, evt->pCurData[1]) - CHARACTER_ITEM_BASE;
    if (isFirstCall && character >= CHARACTER_PEACH && character <= CHARACTER_LUIGI)
        story_gifts::collectGift(sReunionGift[character]);
    return sSetCharacterSelectable(evt, isFirstCall);
}

// ap_switch_if_held(character): a scene's switch to a character, only if Mario has them.
static EVT_DEFINE_USER_FUNC(ap_switch_if_held)
{
    s32 character = spm::evtmgr_cmd::evtGetValue(evt, evt->pCurData[0]);
    if (!haveCharacter(character))
    {
        wii::os::OSReport("[spmap] joins: character %d not in the party, staying as is\n", character);
        return 2;
    }
    return spm::evt_mario::evt_mario_set_character(evt, isFirstCall);
}

// Peach's vanilla join scene (found by the PEACH_JOIN patch)
static const EvtScriptCode * sPeachJoinScene;

// ap_peach_join(&scene): just before Peach's join scene. Collects her location first, so a Peach
// placed there can join. With Peach in the party, scene = the vanilla scene. Without her (it's
// played as Peach, with a Mario NPC beside her), scene = 0 and her chain simply ends.
static EVT_DEFINE_USER_FUNC(ap_peach_join)
{
    (void) isFirstCall;
    story_gifts::collectGift(story_gifts::GIFT_PEACH);
    const EvtScriptCode * scene = haveCharacter(CHARACTER_PEACH) ? sPeachJoinScene : nullptr;
    if (scene == nullptr)
    {
        save_data::setGswByte(AP_GSW_PEACH_CHAIN, PEACH_CHAIN_DONE);
        wii::os::OSReport("[spmap] joins: Peach not in the party, her join scene skipped\n");
    }
    spm::evtmgr_cmd::evtSetValue(evt, evt->pCurData[0], reinterpret_cast<s32>(scene));
    return 2;
}
static constexpr s32 ap_peach_join_parameter_count = 1;

// Runs instead of Peach's join scene: plays it only if ap_peach_join says so.
EVT_BEGIN(ap_peach_join_evt)
    USER_FUNC(ap_peach_join, LW(1))
    IF_NOT_EQUAL(LW(1), 0)
        RUN_CHILD_EVT(LW(1))
    END_IF()
    RETURN()
EVT_END()

// Vanilla's "give Peach the soup" talk script (found by the PEACH_TALK patch)
static const EvtScriptCode * sPeachSoupScene;

// ap_peach_soup(&scene): Mario talked to unconscious Peach in Flipside, which the map only allows
// while he has a Spicy Soup. With cutscenes on and Peach in the party, scene = vanilla's soup scene
// (played as Peach, like the join scene it leads to). Otherwise scene = 0: the soup is used up and
// her location collected; its item is given once Mario has control.
static EVT_DEFINE_USER_FUNC(ap_peach_soup)
{
    (void) isFirstCall;
    const EvtScriptCode * scene = nullptr;
    if (cutscene_skips::playCutscenes() && haveCharacter(CHARACTER_PEACH))
        scene = sPeachSoupScene;
    else if (spm::mario_pouch::pouchCheckHaveItem(ITEM_SPICY_SOUP))
    {
        spm::mario_pouch::pouchRemoveItem(ITEM_SPICY_SOUP);
        story_gifts::collectGift(story_gifts::GIFT_PEACH);
        save_data::setGswByte(AP_GSW_PEACH_CHAIN, PEACH_CHAIN_DONE);
    }
    spm::evtmgr_cmd::evtSetValue(evt, evt->pCurData[0], reinterpret_cast<s32>(scene));
    return 2;
}
static constexpr s32 ap_peach_soup_parameter_count = 1;

// Runs when Mario talks to unconscious Peach. Without the vanilla scene, she leaves by being moved
// far away rather than deleted, since the map keeps setting her talk script until the soup is gone.
EVT_BEGIN(ap_peach_soup_evt)
    USER_FUNC(ap_peach_soup, LW(1))
    IF_NOT_EQUAL(LW(1), 0)
        RUN_CHILD_EVT(LW(1))
        RETURN()
    END_IF()
    USER_FUNC(spm::evt_mario::evt_mario_key_off, 0)
    USER_FUNC(spm::evt_npc::evt_npc_set_position, PTR("peach"), 0, -1000, 0)
    USER_FUNC(spm::evt_mario::evt_mario_key_on)
    RETURN()
EVT_END()

// ---- Peach's soup as key items (character_joins.h) ----

// Whether Peach's chain is still waiting on her soup.
static bool chainOpen()
{
    return !spm::swdrv::swGet(AP_GSWF_GIFT(story_gifts::GIFT_PEACH))
        && save_data::getGswByte(AP_GSW_PEACH_CHAIN) < PEACH_CHAIN_DONE;
}

static bool hasKeyItem(s32 itemId)
{
    for (u16 held : spm::mario_pouch::pouchGetPtr()->keyItem)
        if (held == itemId)
            return true;
    return false;
}

// Puts an item in the first free key item slot. False if all are full.
static bool addKeyItem(s32 itemId)
{
    for (u16 & slot : spm::mario_pouch::pouchGetPtr()->keyItem)
    {
        if (slot == 0)
        {
            slot = static_cast<u16>(itemId);
            return true;
        }
    }
    return false;
}

// Takes an item out of key items, closing the gap. False if it isn't there.
static bool removeKeyItem(s32 itemId)
{
    u16 * slots = spm::mario_pouch::pouchGetPtr()->keyItem;
    for (s32 i = 0; i < POUCH_KEY_ITEM_MAX; i++)
    {
        if (slots[i] != itemId)
            continue;
        for (s32 j = i; j < POUCH_KEY_ITEM_MAX - 1; j++)
            slots[j] = slots[j + 1];
        slots[POUCH_KEY_ITEM_MAX - 1] = 0;
        return true;
    }
    return false;
}

/*
    Once Peach is awake, a Fire Burst or Spicy Soup still in key items moves to the item bag (user,
    2026-12-03: none should be left stuck there, e.g. her soup came from elsewhere and the key Fire Burst
    was never cooked). Only one of each is ever a key item (their save flags); with the bag full, it
    waits for the next map change.
*/
static void releaseKeyItems()
{
    if (chainOpen())
        return;
    static const s32 sItems[] = {ITEM_FIRE_BURST, ITEM_SPICY_SOUP};
    for (s32 itemId : sItems)
    {
        if (!hasKeyItem(itemId))
            continue;
        for (u16 & slot : spm::mario_pouch::pouchGetPtr()->useItem)
        {
            if (slot != 0)
                continue;
            slot = static_cast<u16>(itemId);
            removeKeyItem(itemId);
            wii::os::OSReport("[spmap] joins: Peach is awake, key item %d moved to the bag\n", itemId);
            break;
        }
    }
}

// Saffron is cooking the key Fire Burst: the soup she hands over goes to key items
static bool sCookingKeyBurst = false;

// The save flag for the one copy of this item that goes to key items now, or 0 if it goes to the bag.
static s32 keyItemFlag(s32 itemId)
{
    if (game_mode::vanilla())
        return 0;
    if (itemId == ITEM_FIRE_BURST && chainOpen())
        return AP_GSWF_KEY_FIRE_BURST_GIVEN;
    if (itemId == ITEM_SPICY_SOUP && sCookingKeyBurst)
        return AP_GSWF_KEY_SOUP_GIVEN;
    return 0;
}

static bool keyItemSlotFree()
{
    for (u16 slot : spm::mario_pouch::pouchGetPtr()->keyItem)
        if (slot == 0)
            return true;
    return false;
}

// Whether keepAsKeyItem would take this item now (changes nothing).
static bool wouldKeepAsKeyItem(s32 itemId)
{
    s32 flag = keyItemFlag(itemId);
    return flag != 0 && !spm::swdrv::swGet(flag) && keyItemSlotFree();
}

bool keepAsKeyItem(s32 itemId)
{
    s32 flag = keyItemFlag(itemId);
    if (flag == 0)
        return false;
    if (itemId == ITEM_SPICY_SOUP)
        sCookingKeyBurst = false;
    if (spm::swdrv::swGet(flag) || !addKeyItem(itemId))
        return false;
    spm::swdrv::swSet(flag);
    wii::os::OSReport("[spmap] joins: item %d kept as a key item for Peach\n", itemId);
    return true;
}

/*
    The item a script is about to give: the item argument of the first evt_pouch_add_item or
    evt_item_entry after its current instruction (0 if none within a short stretch). Shop scripts keep
    the item in different variables (LW(10) in the item shops, LW(0) or LW(3) in others), so it's read
    from the give itself.
*/
static s32 upcomingGivenItem(spm::evtmgr::EvtEntry * evt)
{
    const s32 * p = evt->pCurInstruction;
    for (s32 i = 0; i < 64; i++)
    {
        u32 header = static_cast<u32>(*p);
        u32 opcode = header & 0xffff;
        u32 length = header >> 16;
        if (opcode == 1)  // END_SCRIPT
            break;
        if (opcode == 0x5c && length >= 2)  // USER_FUNC
        {
            void * func = reinterpret_cast<void *>(p[1]);
            if (func == reinterpret_cast<void *>(spm::evt_pouch::evt_pouch_add_item))
                return spm::evtmgr_cmd::evtGetValue(evt, p[2]);
            if (func == reinterpret_cast<void *>(spm::evt_item::evt_item_entry) && length >= 3)
                return spm::evtmgr_cmd::evtGetValue(evt, p[3]);
        }
        p += 1 + length;
    }
    return 0;
}

/*
    Shops' "is there room in the bag?" check: an item bound for key items (the first Fire Burst during
    Peach's chain) can be bought with a full bag (user, 2026-12-04).
*/
static s32 (*checkFreeUseItemReal)(spm::evtmgr::EvtEntry * evt, bool isFirstCall);
static s32 checkFreeUseItemHook(spm::evtmgr::EvtEntry * evt, bool isFirstCall)
{
    s32 itemId = upcomingGivenItem(evt);  // before the result, which may overwrite the item's variable
    s32 ret = checkFreeUseItemReal(evt, isFirstCall);
    s32 out = evt->pCurData[0];
    if (spm::evtmgr_cmd::evtGetValue(evt, out) == 0 && itemId > 0 && wouldKeepAsKeyItem(itemId))
    {
        spm::evtmgr_cmd::evtSetValue(evt, out, 1);
        wii::os::OSReport("[spmap] joins: bag full, item %d allowed (goes to key items)\n", itemId);
    }
    return ret;
}

/*
    Saffron's "anything to cook?" check counts only the bag: during Peach's chain the key Fire Burst
    counts too, so she cooks it with an empty bag.
*/
static s32 (*countUseItemsReal)(spm::evtmgr::EvtEntry * evt, bool isFirstCall);
static s32 countUseItemsHook(spm::evtmgr::EvtEntry * evt, bool isFirstCall)
{
    s32 ret = countUseItemsReal(evt, isFirstCall);
    s32 out = evt->pCurData[0];
    if (evt->scriptStart == spm::evt_shop::saffronCookingScript && chainOpen()
        && hasKeyItem(ITEM_FIRE_BURST) && spm::evtmgr_cmd::evtGetValue(evt, out) == 0)
        spm::evtmgr_cmd::evtSetValue(evt, out, 1);
    return ret;
}

// The game's "has this item" test (Saffron's and Peach's scripts use it): a Fire Burst or Spicy Soup
// in key items counts
static bool (*pouchCheckHaveItemReal)(s32 itemId);
static bool pouchCheckHaveItemHook(s32 itemId)
{
    if (pouchCheckHaveItemReal(itemId))
        return true;
    return (itemId == ITEM_FIRE_BURST || itemId == ITEM_SPICY_SOUP) && hasKeyItem(itemId);
}

// Giving Peach her soup takes the key one first
static void (*pouchRemoveItemReal)(s32 itemId);
static void pouchRemoveItemHook(s32 itemId)
{
    if (itemId == ITEM_SPICY_SOUP && removeKeyItem(itemId))
        return;
    pouchRemoveItemReal(itemId);
}

#define KEY_SLOT -1  // the "slot" Saffron's menu hook picks: the key Fire Burst

// Saffron's item menu: during Peach's chain, with the key Fire Burst held, she takes it without asking
static s32 (*itemSelectMenuReal)(spm::evtmgr::EvtEntry * evt, bool isFirstCall);
static s32 itemSelectMenuHook(spm::evtmgr::EvtEntry * evt, bool isFirstCall)
{
    s32 chain = save_data::getGswByte(AP_GSW_PEACH_CHAIN);
    if (evt->scriptStart != spm::evt_shop::saffronCookingScript || chain < PEACH_CHAIN_START + 1
        || chain >= PEACH_CHAIN_DONE || !chainOpen() || !hasKeyItem(ITEM_FIRE_BURST))
        return itemSelectMenuReal(evt, isFirstCall);
    spm::evtmgr_cmd::evtSetValue(evt, evt->pCurData[2], ITEM_FIRE_BURST);
    spm::evtmgr_cmd::evtSetValue(evt, evt->pCurData[3], KEY_SLOT);
    return 2;
}

// Saffron taking the chosen item: the key Fire Burst comes out of key items
static void (*pouchRemoveItemIdxReal)(s32 itemId, s32 idx);
static void pouchRemoveItemIdxHook(s32 itemId, s32 idx)
{
    if (itemId == ITEM_FIRE_BURST && idx == KEY_SLOT)
    {
        removeKeyItem(ITEM_FIRE_BURST);
        sCookingKeyBurst = true;
        wii::os::OSReport("[spmap] joins: Saffron cooks the key Fire Burst\n");
        return;
    }
    pouchRemoveItemIdxReal(itemId, idx);
}

// ---- Applying the patches ----

// The vanilla script at relF offset `offset`, as a script command would refer to it.
static s32 relfScriptReference(u32 offset)
{
    return reinterpret_cast<s32>(relfScript(offset));
}

// Applies one patch at `at` (after checking the words it changes are what's expected).
static void applyPatch(const Patch & p, EvtScriptCode * at)
{
    switch (p.kind)
    {
        case CHAR_JOIN:
        {
            const s32 expected[] = {EVT_CMD(2, OP_USER_FUNC), reinterpret_cast<s32>(spm::evt_mario::evt_mario_set_character), p.a};
            if (matches(at, expected, 3, p.what))
            {
                sCharacterGift[p.a] = static_cast<story_gifts::Gift>(p.b);
                game_mode::set<s32>(&at[1], reinterpret_cast<s32>(ap_char_join));
            }
            break;
        }
        case GIFT_GATE:
        {
            const s32 expected[] = {EVT_CMD(2, OP_IF_LARGE_EQUAL), GSW_VAR(0), p.a};
            if (matches(at, expected, 3, p.what))
            {
                game_mode::set<s32>(&at[0], EVT_CMD(2, OP_IF_EQUAL));
                game_mode::set<s32>(&at[1], GSWF_VAR(AP_GSWF_GIFT(p.b)));
                game_mode::set<s32>(&at[2], 0);
            }
            break;
        }
        case ALWAYS:
        {
            const s32 expected[] = {EVT_CMD(2, OP_IF_SMALL), GSW_VAR(0), p.a};
            if (matches(at, expected, 3, p.what))
                game_mode::set<s32>(&at[2], STORY_VALUE_NEVER);
            break;
        }
        case CASE_GSW:
            caseComparesWithSaveByte(at, p.a, p.b, p.what);
            break;
        case SKIP:
            skipCall(at, p.a, static_cast<SkippableCall>(p.b), p.what);
            break;
        case PEACH:
        {
            // A SWITCH has no value word to check, only the command and the story value
            const s32 expected[] = {p.b, GSW_VAR(0), p.a};
            if (matches(at, expected, p.b == EVT_CMD(1, OP_SWITCH) ? 2 : 3, p.what))
                game_mode::set<s32>(&at[1], GSW_VAR(AP_GSW_PEACH_CHAIN));
            break;
        }
        case PEACH_JOIN:
        {
            const s32 expected[] = {EVT_CMD(1, OP_RUN_EVT), relfScriptReference(p.a)};
            if (matches(at, expected, 2, p.what))
            {
                sPeachJoinScene = reinterpret_cast<const EvtScriptCode *>(at[1]);
                game_mode::set<s32>(&at[1], reinterpret_cast<s32>(ap_peach_join_evt));
            }
            break;
        }
        case REUNION:
        {
            const s32 expected[] = {EVT_CMD(3, OP_USER_FUNC), static_cast<s32>(SET_CHARACTER_SELECTABLE), 1, CHARACTER_ITEM_BASE + p.a};
            if (matches(at, expected, 4, p.what))
            {
                sReunionGift[p.a] = static_cast<story_gifts::Gift>(p.b);
                game_mode::set<s32>(&at[1], reinterpret_cast<s32>(ap_reunion));
            }
            break;
        }
        case SWITCH_HELD:
        {
            const s32 expected[] = {EVT_CMD(2, OP_USER_FUNC), reinterpret_cast<s32>(spm::evt_mario::evt_mario_set_character), p.a};
            if (matches(at, expected, 3, p.what))
                game_mode::set<s32>(&at[1], reinterpret_cast<s32>(ap_switch_if_held));
            break;
        }
        case PEACH_TALK:
        {
            // evt_npc_set_property(npc, talk, script); the NPC (word 2) can be anything
            const s32 expected[] = {
                EVT_CMD(4, OP_USER_FUNC), reinterpret_cast<s32>(spm::evt_npc::evt_npc_set_property), at[2], NPC_PROPERTY_TALK,
                relfScriptReference(p.a),
            };
            if (matches(at, expected, 5, p.what))
            {
                sPeachSoupScene = reinterpret_cast<const EvtScriptCode *>(at[4]);
                game_mode::set<s32>(&at[4], reinterpret_cast<s32>(ap_peach_soup_evt));
            }
            break;
        }
    }
}

// ---- The pause menu's Characters list ----

// The list the pause menu draws: rows of {selectable, item ID, index}
struct PauseListRow
{
    u8 selectable;
    s32 itemId;
    s32 index;
};
struct PauseList
{
    PauseListRow * rows;
    s32 count;
};

// How far a row of the pause menu's lists is lowered. Vanilla lowers Luigi's row 3 units, to leave
// room under Bowser's tall icon, which is always just above him there. Characters come in the order
// they're received here, so every row after Bowser's is lowered instead, whoever's in it (user,
// 2026-12-06: Luigi before Peach left too little room under Luigi).
static f32 pauseListRowOffset(const PauseList * list, s32 row)
{
    for (s32 i = 0; i < row && i < list->count; i++)
        if (list->rows[i].itemId == CHARACTER_ITEM_BASE + CHARACTER_BOWSER)
            return -3.0f;
    return 0.0f;
}

static void patchPauseListRows()
{
    u32 * at = game_addresses::pause_list_row_offset;
    if (at[0] != 0x80190000 || at[3] != 0x2C0000DB)  // "lwz r0, 0(r25)" ... "cmpwi r0, 0xdb"
        return;
    game_mode::writeInstruction(&at[0], 0x7F23CB78);  // mr r3, r25 (the list)
    game_mode::writeInstruction(&at[1], 0x7F84E378);  // mr r4, r28 (the row)
    game_mode::writeBranch(&at[2], reinterpret_cast<void *>(pauseListRowOffset), true);
    game_mode::writeInstruction(&at[3], 0xFEE00890);  // fmr f23, f1 (the row's offset)
    game_mode::writeInstruction(&at[4], 0x80790000);  // lwz r3, 0(r25)
    game_mode::writeInstruction(&at[5], 0x7C63EA14);  // add r3, r3, r29 (the row, as before)
}

void init()
{
    patchPauseListRows();
    pouchCheckHaveItemReal = game_mode::hook(spm::mario_pouch::pouchCheckHaveItem, pouchCheckHaveItemHook);
    pouchRemoveItemReal = game_mode::hook(spm::mario_pouch::pouchRemoveItem, pouchRemoveItemHook);
    pouchRemoveItemIdxReal = game_mode::hook(spm::mario_pouch::pouchRemoveItemIdx, pouchRemoveItemIdxHook);
    itemSelectMenuReal = game_mode::hook(spm::evt_sub::evt_sub_item_select_menu, itemSelectMenuHook);
    checkFreeUseItemReal = game_mode::hook(spm::evt_pouch::evt_pouch_check_free_use_item, checkFreeUseItemHook);
    countUseItemsReal = game_mode::hook(spm::evt_pouch::evt_pouch_count_use_items, countUseItemsHook);
    for (auto & p : sPatches)
        applyPatch(p, relfScript(p.offset));
    EvtScriptCode * saffron = const_cast<EvtScriptCode *>(spm::evt_shop::saffronCookingScript);
    for (auto & p : sSaffronPatches)
        applyPatch(p, saffron + p.offset / sizeof(EvtScriptCode));
    wii::os::OSReport("[spmap] joins: character joins patched\n");
}

// ---- Every map change ----

void onMapChange()
{
    // Every character Mario has is selectable again. The story turns characters off in scenes
    // (Castle Bleck: Bowser after 8-1's O'Chunks, Peach after Mimi, Luigi with Dimentio; the
    // Underwhere: Peach and Bowser until 7-2 and 7-3), which in vanilla lasts until the story gives
    // them back. Here characters are items, so that would lock them away for good (user, 2026-11-05).
    // The room's own scripts still run after this, so a scene in the room being entered still turns
    // its characters off while it plays
    for (auto & info : spm::mario_pouch::pouchGetPtr()->characters)
    {
        if (info.itemType >= CHARACTER_ITEM_BASE && info.itemType <= CHARACTER_ITEM_BASE + CHARACTER_LUIGI
            && !info.selectable && (info.itemType != CHARACTER_ITEM_BASE || starting_character::marioHeld()))
        {
            info.selectable = true;
            wii::os::OSReport("[spmap] joins: character %d selectable again\n", info.itemType - CHARACTER_ITEM_BASE);
        }
    }

    // Peach's chain value: done once her location is collected; otherwise back to the start if it
    // holds anything outside 60-62 (a save from before the chain had its own value)
    s32 chain = save_data::getGswByte(AP_GSW_PEACH_CHAIN);
    if (spm::swdrv::swGet(AP_GSWF_GIFT(story_gifts::GIFT_PEACH)))
        chain = PEACH_CHAIN_DONE;
    else if (chain < PEACH_CHAIN_START || chain >= PEACH_CHAIN_DONE)
        chain = PEACH_CHAIN_START;
    save_data::setGswByte(AP_GSW_PEACH_CHAIN, chain);

    // The join scene is due once she can be given the soup, as in vanilla (61-62). A Spicy Soup
    // from anywhere works
    bool sceneDue = chain > PEACH_CHAIN_START && chain < PEACH_CHAIN_DONE;
    save_data::setGswByte(AP_GSW_PEACH_SCENE, sceneDue ? PEACH_SCENE_ON : 0);

    releaseKeyItems();
}

}
