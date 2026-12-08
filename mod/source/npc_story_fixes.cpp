#include <common.h>
#include <evt_cmd.h>
#include <spm/evt_item.h>
#include <spm/evtmgr_cmd.h>
#include <spm/mario_pouch.h>
#include <spm/spmario.h>
#include <spm/swdrv.h>
#include <wii/os.h>

#include "game_mode.h"
#include "key_groups.h"
#include "mailbox.h"
#include "npc_story_fixes.h"
#include "pixl_joins.h"
#include "save_data.h"
#include "script_patching.h"
#include "story_gifts.h"
#include "story_progress.h"

namespace mod::npc_story_fixes {

using namespace mod::script_patching;

#define PIXL_THOREAU 221

// ---- Watchitt ----

// His "go get help" case now reads save byte AP_GSW_WATCHITT, which tick sets:
#define WATCHITT_WAIT 26  // past 25: "go get help"
#define WATCHITT_SEND 0   // below every Chapter 1 value: he sends for the builder

// CASE_SMALL(25) in his script (relF offset) -> compares with AP_GSW_WATCHITT
#define WATCHITT_CASE 0x40f1c

void tick()
{
    save_data::setGswByte(AP_GSW_WATCHITT, pixl_joins::havePixl(PIXL_THOREAU) ? WATCHITT_SEND : WATCHITT_WAIT);
}

// ---- Bestovius ----

// His talk script now compares with save byte AP_GSW_LESSON instead of Chapter 1's value:
// 0 = offer the lesson; LESSON_DONE (past the lesson, below his later chats) = only chat
#define LESSON_DONE 17

// The IFs in his talk script that compare Chapter 1's value with a number (relF offset, the
// number, and which IF it is). Each now compares AP_GSW_LESSON instead.
static const struct
{
    u32 offset;
    s32 value;
    s32 opcode;
    const char * what;
} sLessonChecks[] = {
    {0x1645f8, 421, OP_IF_LARGE_EQUAL, "Bestovius: chat 421"},
    {0x164628, 354, OP_IF_LARGE_EQUAL, "Bestovius: chat 354"},
    {0x164658, 287, OP_IF_LARGE_EQUAL, "Bestovius: chat 287"},
    {0x164688, 221, OP_IF_LARGE_EQUAL, "Bestovius: chat 221"},
    {0x1646b8, 174, OP_IF_LARGE_EQUAL, "Bestovius: chat 174"},
    {0x1646e8, 126, OP_IF_LARGE_EQUAL, "Bestovius: chat 126"},
    {0x164718, 96, OP_IF_LARGE_EQUAL, "Bestovius: chat 96"},
    {0x164748, 17, OP_IF_LARGE_EQUAL, "Bestovius: chat 17"},
    {0x164778, 16, OP_IF_LARGE_EQUAL, "Bestovius: chat 16"},
    {0x1647a8, 15, OP_IF_SMALL, "Bestovius: first offer"},
};

// The end of his lesson, where vanilla sets Chapter 1's value to 16: SET(story value, 16) at this
// relF offset becomes a call to ap_lesson(16)
#define LESSON_END 0x164df0
#define LESSON_END_VALUE 16

// ap_lesson(value): the lesson is over. Collects its location, marks it done for his talk script,
// and moves Chapter 1 on to value as in vanilla. (Returns 2: finished.)
static EVT_DEFINE_USER_FUNC(ap_lesson)
{
    (void) isFirstCall;
    s32 value = spm::evtmgr_cmd::evtGetValue(evt, evt->pCurData[0]);
    story_gifts::collectGift(story_gifts::GIFT_BESTOVIUS);
    save_data::setGswByte(AP_GSW_LESSON, LESSON_DONE);
    story_progress::advanceChapter(1, value);
    return 2;
}

// ---- The Whacka (5-1, gn1_01) ----

/*
    The Whacka only appears in gn1_01 (its setup runs main.dol's script that puts him there), and each
    hit drops a Whacka Bump, seven or eight in all before he leaves for good (GSW 22 counts them). The
    first hit is a gift location (user, 2026-12-08): his hit script's evt_item_entry for the bump calls
    ap_whacka_bump instead, which collects the location the first time and spawns the vanilla bump on
    every later hit.
*/
// USER_FUNC(evt_item_entry, "tankobu__", 106, 0, LW(0), LW(1), LW(2), 1, 0, 0, 0) in main.dol
#define WHACKA_BUMP_ENTRY 0x803cb5c0
#define WHACKA_BUMP_ITEM 106

// Same arguments as evt_item_entry: the first time, collects the Whacka Bump location; after that,
// spawns the vanilla bump.
static EVT_DEFINE_USER_FUNC(ap_whacka_bump)
{
    if (!spm::swdrv::swGet(AP_GSWF_GIFT(story_gifts::GIFT_WHACKA)))
    {
        story_gifts::collectGift(story_gifts::GIFT_WHACKA);
        return 2;
    }
    return spm::evt_item::evt_item_entry(evt, isFirstCall);
}

static void patchWhacka()
{
    EvtScriptCode * at = reinterpret_cast<EvtScriptCode *>(WHACKA_BUMP_ENTRY);
    // The command, the function and the item (the name before the item is a string pointer)
    if (at[0] == EVT_CMD(11, OP_USER_FUNC) && at[1] == reinterpret_cast<s32>(spm::evt_item::evt_item_entry) &&
        at[3] == WHACKA_BUMP_ITEM)
        game_mode::set<s32>(&at[1], reinterpret_cast<s32>(ap_whacka_bump));
    else
        wii::os::OSReport("[spmap] patch skipped: Whacka Bump (script not as expected)\n");
}

// ---- 7-3's big cloud (an3_15) ----

/*
    an3_15's setup puts the big bouncy cloud there by Chapter 7's story value: below 331 (before the
    Peach reunion) nothing, below 333 the cloud character who wants a Red Apple (its talk scene makes
    the bouncy cloud and sets 333), from 333 the bouncy cloud. With big_cloud_requires_peach_reunion
    off (mailbox SEED_FLAG_BIG_CLOUD_EARLY; user, 2026-11-05), both CASE_SMALLs compare with 0 instead,
    which the story value never is below: the bouncy cloud is there from the start, and the cloud
    character stays off screen, where the setup first puts it.
*/
#define CLOUD_CASE_REUNION 0x1094dc     // CASE_SMALL(331) (relF file 0x1b87dc)
#define CLOUD_CASE_APPLE 0x1094e4       // CASE_SMALL(333)
#define CLOUD_STORY_REUNION 331
#define CLOUD_STORY_APPLE 333
#define CASE_NEVER 0

static EvtScriptCode * sCloudCases[2];
static const s32 sCloudVanilla[2] = {CLOUD_STORY_REUNION, CLOUD_STORY_APPLE};

static void findCloudCases()
{
    const u32 offsets[2] = {CLOUD_CASE_REUNION, CLOUD_CASE_APPLE};
    for (s32 i = 0; i < 2; i++)
    {
        EvtScriptCode * at = relfScript(offsets[i]);
        const s32 expected[] = {EVT_CMD(1, OP_CASE_SMALL), sCloudVanilla[i]};
        if (!matches(at, expected, 2, "7-3 big cloud"))
        {
            sCloudCases[0] = sCloudCases[1] = nullptr;
            return;
        }
        sCloudCases[i] = at;
    }
}

// The cloud's two story checks, vanilla or never true, following the seed's setting.
static void setCloudCases()
{
    if (sCloudCases[0] == nullptr)
        return;
    bool early = mailbox::gMailbox.seedFlags & SEED_FLAG_BIG_CLOUD_EARLY;
    for (s32 i = 0; i < 2; i++)
        game_mode::set<s32>(&sCloudCases[i][1], early ? CASE_NEVER : sCloudVanilla[i]);
}

// ---- Locks: opened or not, whatever the story value ----

/*
    In vanilla each lock is only there below a story value (its map's init: IF_SMALL(GSW(0), value)
    around the lock), and opening it sets that value (its open script: SET(GSW(0), value)). With the
    keys and chapters shuffled that breaks both ways: a later scene in the chapter can set a higher value
    first and the lock is gone without being opened (5-4's Card Key in gn4_10 sets 211, past gn4_02's
    lock at 208: user, 2026-11-26), and opening a lock early set a value past scenes still to come (7-2's
    lock2 skipped Bowser's reunion and the D-Men, 2026-11-08; 5-3's skipped Flint Cragley, 2026-11-10).
    So every lock follows a flag of its own (user, 2026-11-26):
      - it's there while its flag is clear (the IF tests the flag instead)
      - opening it sets the flag instead of the story value
      - on a map change, once the flag is set and the chapter has reached the value just before the
        lock's, the chapter moves on to the lock's value, as opening it then would have
    A save from before this is converted once: a lock whose chapter is already past its value counts as
    opened, unless its key is still held. Not here: Flipside's Old Key gate (hub_story_fixes keeps it
    open) and 7-1's lock to Luigi (below). Offsets: relF section (tools/lock_gates.py's "mod" ones).
*/
static const struct
{
    u32 openSet;      // the lock's open script: SET(GSW(0), lockValue)
    u32 appearsTest;  // the map's init: IF_SMALL(GSW(0), lockValue) around the lock
    s32 lockValue;
    s32 chapter;
    s32 key;
    s32 flag;
    const char * what;
} sStoryLocks[] = {
    {0x4a5c0, 0x4a87c, 41, 1, 16, AP_GSWF_LOCK(0), "1-4 lock (he4_03)"},
    {0x4ac00, 0x4b0d4, 44, 1, 16, AP_GSWF_LOCK(1), "1-4 lock (he4_05)"},
    {0x4b840, 0x4b98c, 47, 1, 16, AP_GSWF_LOCK(2), "1-4 lock (he4_07)"},
    {0x51d70, 0x52310, 69, 2, 17, AP_GSWF_LOCK(3), "2-1 lock (mi1_01)"},
    {0x58e0c, 0x592a4, 80, 2, 18, AP_GSWF_LOCK(4), "2-2 lock (mi2_03)"},
    {0x881b0, 0x88848, 122, 3, 19, AP_GSWF_LOCK(5), "3-4 lock (ta4_01)"},
    {0x9b1c8, 0x9da28, 147, 4, 26, AP_GSWF_LOCK(6), "4-2 lock (sp2_01)"},
    {0xa6d78, 0xa6ea0, 164, 4, 27, AP_GSWF_LOCK(7), "4-4 lock (sp4_03)"},
    {0xa7680, 0xa7854, 166, 4, 28, AP_GSWF_LOCK(8), "4-4 lock (sp4_07)"},
    {0xa8210, 0xa8360, 169, 4, 29, AP_GSWF_LOCK(9), "4-4 lock (sp4_11)"},
    {0xc0270, 0xc0b10, 201, 5, 33, AP_GSWF_CRAG_LOCK, "5-3 lock (gn3_03)"},
    {0xc5280, 0xc5dac, 208, 5, 34, AP_GSWF_LOCK(10), "5-4 lock (gn4_02)"},
    {0xf18e0, 0xf2d3c, 316, 7, 37, AP_GSWF_UNDERWHERE_LOCK, "7-2 lock (an2_03)"},
    {0xf6a90, 0xf6edc, 323, 7, 38, AP_GSWF_LOCK(11), "7-2 lock (an2_06)"},
    {0x10a110, 0x10a414, 345, 7, 40, AP_GSWF_LOCK(12), "7-4 lock (an4_01)"},
    {0x10aba8, 0x10bd54, 349, 7, 40, AP_GSWF_LOCK(13), "7-4 lock (an4_02)"},
    {0x11ca0c, 0x11d890, 362, 8, 46, AP_GSWF_LOCK(14), "8-1 lock (ls1_05)"},
    {0x126e44, 0x127920, 376, 8, 46, AP_GSWF_LOCK(15), "8-2 lock (ls2_02)"},
    {0x12b3e4, 0x12babc, 378, 8, 46, AP_GSWF_LOCK(16), "8-2 lock (ls2_09)"},
    {0x1323f0, 0x132b94, 390, 8, 46, AP_GSWF_LOCK(17), "8-3 lock (ls3_03)"},
    {0x132e38, 0x132f8c, 396, 8, 46, AP_GSWF_LOCK(18), "8-3 lock (ls3_04)"},
    {0x134658, 0x1348d8, 399, 8, 46, AP_GSWF_LOCK(19), "8-3 lock (ls3_11)"},
    {0x138cb0, 0x13912c, 409, 8, 46, AP_GSWF_LOCK(20), "8-4 lock (ls4_04)"},
};

/*
    Other tests in the locks' maps that wait for the lock's value, so they read its flag too:
    IF_LARGE_EQUAL(GSW(0), lockValue) -> IF_NOT_EQUAL(flag, 0), IF_SMALL(GSW(0), lockValue) -> IF_EQUAL(flag, 0).
    2-2's open scene ends in a loop with Mario's controls off until the story reaches 80, which froze the
    game once its SET became the flag's (user, 2026-11-30). From tools/lock_gates.py's maps, scanned for
    every IF on GSW(0) at a lock's value.
*/
static const struct
{
    u32 offset;  // relF section
    s32 opcode;  // OP_IF_LARGE_EQUAL or OP_IF_SMALL
    s32 lockValue;
    s32 flag;
    const char * what;
} sLockOpenedTests[] = {
    {0x58f2c, OP_IF_LARGE_EQUAL, 80, AP_GSWF_LOCK(4), "2-2 lock (mi2_03): open scene's wait"},
    {0x59304, OP_IF_LARGE_EQUAL, 80, AP_GSWF_LOCK(4), "2-2 lock (mi2_03): NPC removed once open"},
    {0xbfedc, OP_IF_SMALL, 201, AP_GSWF_CRAG_LOCK, "5-3 lock (gn3_03): NPC line"},
    {0xbff64, OP_IF_SMALL, 201, AP_GSWF_CRAG_LOCK, "5-3 lock (gn3_03): NPC line"},
    {0xbffc4, OP_IF_SMALL, 201, AP_GSWF_CRAG_LOCK, "5-3 lock (gn3_03): NPC line"},
    {0xf2b7c, OP_IF_LARGE_EQUAL, 316, AP_GSWF_UNDERWHERE_LOCK, "7-2 lock (an2_03): room loop"},
    {0xf2c18, OP_IF_LARGE_EQUAL, 316, AP_GSWF_UNDERWHERE_LOCK, "7-2 lock (an2_03): room loop"},
    {0xf2c3c, OP_IF_LARGE_EQUAL, 316, AP_GSWF_UNDERWHERE_LOCK, "7-2 lock (an2_03): room loop"},
    {0xf6ca4, OP_IF_LARGE_EQUAL, 323, AP_GSWF_LOCK(11), "7-2 lock (an2_06): room loop"},
    {0xf6d40, OP_IF_LARGE_EQUAL, 323, AP_GSWF_LOCK(11), "7-2 lock (an2_06): room loop"},
    {0xf6d64, OP_IF_LARGE_EQUAL, 323, AP_GSWF_LOCK(11), "7-2 lock (an2_06): room loop"},
};

static void patchLockOpenedTests()
{
    for (auto & test : sLockOpenedTests)
    {
        EvtScriptCode * at = relfScript(test.offset);
        const s32 words[] = {EVT_CMD(2, test.opcode), GSW_VAR(0), test.lockValue};
        if (!matches(at, words, 3, test.what))
            continue;
        game_mode::set<s32>(&at[0], EVT_CMD(2, test.opcode == OP_IF_SMALL ? OP_IF_EQUAL : OP_IF_NOT_EQUAL));
        game_mode::set<s32>(&at[1], GSWF_VAR(test.flag));
        game_mode::set<s32>(&at[2], 0);
    }
}

static void patchStoryLocks()
{
    patchLockOpenedTests();
    s32 patched = 0;
    for (auto & lock : sStoryLocks)
    {
        EvtScriptCode * set = relfScript(lock.openSet);
        const s32 setWords[] = {EVT_CMD(2, OP_SET), GSW_VAR(0), lock.lockValue};
        EvtScriptCode * test = relfScript(lock.appearsTest);
        const s32 testWords[] = {EVT_CMD(2, OP_IF_SMALL), GSW_VAR(0), lock.lockValue};
        if (!matches(set, setWords, 3, lock.what) || !matches(test, testWords, 3, lock.what))
            continue;
        game_mode::set<s32>(&set[1], GSWF_VAR(lock.flag));
        game_mode::set<s32>(&set[2], 1);
        game_mode::set<s32>(&test[0], EVT_CMD(2, OP_IF_EQUAL));
        game_mode::set<s32>(&test[1], GSWF_VAR(lock.flag));
        game_mode::set<s32>(&test[2], 0);
        patched++;
    }
    wii::os::OSReport("[spmap] locks: %d of %d follow their own flag\n", patched,
                      static_cast<s32>(sizeof(sStoryLocks) / sizeof(sStoryLocks[0])));
}

static bool holdsKey(s32 key)
{
    s32 wanted = key_groups::canonical(key);
    for (u16 held : spm::mario_pouch::pouchGetPtr()->keyItem)
    {
        if (held != 0 && key_groups::canonical(held) == wanted)
            return true;
    }
    return false;
}

// A save from before the locks had flags: one past a lock's value has it opened, unless the key's held
static void convertStoryLocks()
{
    if (spm::swdrv::swGet(AP_GSWF_LOCKS_CONVERTED))
        return;
    spm::swdrv::swSet(AP_GSWF_LOCKS_CONVERTED);
    for (auto & lock : sStoryLocks)
    {
        if (story_progress::getChapterValue(lock.chapter) >= lock.lockValue && !holdsKey(lock.key))
            spm::swdrv::swSet(lock.flag);
    }
}

static void syncStoryLocks()
{
    convertStoryLocks();
    for (auto & lock : sStoryLocks)
    {
        if (spm::swdrv::swGet(lock.flag) && story_progress::getChapterValue(lock.chapter) == lock.lockValue - 1)
            story_progress::advanceChapter(lock.chapter, lock.lockValue);
    }
}

// ---- 7-1's lock to Luigi ----

/*
    7-1's lock in an1_03 (Door Key 49, on the door toward Luigi's rooms) is only there below story value
    296: in vanilla it belongs to the Underwhere visit after Chapter 6, and Chapter 7 starts at 303, so the
    randomizer never had it (2026-11-12). Its key's spot (Queen Jaydes, an1_04) is reachable again
    (check_stages), so the lock is back too (user, 2026-11-12): it appears while AP_GSWF_LUIGI_LOCK is
    clear, and opening it sets that flag instead of the story value. A save that already has Luigi's join
    collected counts it as open.
*/
#define LUIGI_LOCK_TEST 0xe78ec  // an1_03's init: IF_SMALL(GSW(0), 296) around the lock (relF 0x196bec)
#define LUIGI_LOCK_OPEN 0xe74d8  // its open script: SET(GSW(0), 296) (relF 0x1967d8)
#define LUIGI_LOCK_VALUE 296

static void patchLuigiLock()
{
    EvtScriptCode * test = relfScript(LUIGI_LOCK_TEST);
    const s32 testWords[] = {EVT_CMD(2, OP_IF_SMALL), GSW_VAR(0), LUIGI_LOCK_VALUE};
    EvtScriptCode * set = relfScript(LUIGI_LOCK_OPEN);
    const s32 setWords[] = {EVT_CMD(2, OP_SET), GSW_VAR(0), LUIGI_LOCK_VALUE};
    if (!matches(test, testWords, 3, "7-1 lock") || !matches(set, setWords, 3, "7-1 lock"))
        return;
    game_mode::set<s32>(&test[0], EVT_CMD(2, OP_IF_EQUAL));
    game_mode::set<s32>(&test[1], GSWF_VAR(AP_GSWF_LUIGI_LOCK));
    game_mode::set<s32>(&test[2], 0);
    game_mode::set<s32>(&set[1], GSWF_VAR(AP_GSWF_LUIGI_LOCK));
    game_mode::set<s32>(&set[2], 1);
}

// ---- 4-2's old man and the Ancient Clue (sp2_05) ----

/*
    His talk script is a SWITCH on the story value: below 143 he haggles over the clue, below 144 he sells
    it for 100, and from 145 on he's done with it. A Chapter 4 already past 145 (with Fleep's join not
    collected yet) left him refusing, so Fleep's check couldn't be had (user, 2026-11-29). The SWITCH reads
    AP_GSW_CLUE_STAGE instead, set on every map change: the chapter's value (at most 143) until the clue is
    bought, 144 while it's held, and from 145 once Fleep's join is collected. His SET(story value, 143/144)
    and Fleep's join scene's SET(story value, 145) become ap_clue_raise, which never lowers the story and
    only moves it from Fleep's first knock (141) on.
*/
#define CLUE_SWITCH 0x9ef44                                    // SWITCH(GSW(0)) (relF file 0x14e244)
// SET(GSW(0), 143 / 144 / 144) in his script, and SET(GSW(0), 145) in Fleep's join scene (relF file 0x14b638)
static const u32 sClueSets[] = {0x9ef54, 0x9f2c4, 0x9f4b8, 0x9c338};
static const s32 sClueSetValues[] = {143, 144, 144, 145};
#define ANCIENT_CLUE 25
#define CLUE_FLEEP 226        // Fleep's item id (pixl_joins PIXL_FLEEP)
#define CLUE_FIRST_KNOCK 141  // Fleep's first knock sets this; vanilla meets the old man from here
#define CLUE_HELD 144
#define CLUE_DONE 145

static bool holdsClue()
{
    for (u16 held : spm::mario_pouch::pouchGetPtr()->keyItem)
    {
        if (held == ANCIENT_CLUE)
            return true;
    }
    return false;
}

static void setClueStage()
{
    s32 value = story_progress::getChapterValue(4);
    s32 stage;
    if (spm::swdrv::swGet(AP_GSWF_JOIN(CLUE_FLEEP)))
        stage = value < CLUE_DONE ? CLUE_DONE : (value > 255 ? 255 : value);
    else if (holdsClue())
        stage = CLUE_HELD;
    else
        stage = value < CLUE_HELD - 1 ? value : CLUE_HELD - 1;
    save_data::setGswByte(AP_GSW_CLUE_STAGE, static_cast<u8>(stage));
}

// ap_clue_raise(value): his scene reached step value. Recorded for the rest of this visit; the story moves
// there too only if it's at Fleep's first knock or later and below value. (Returns 2: finished.)
static EVT_DEFINE_USER_FUNC(ap_clue_raise)
{
    (void) isFirstCall;
    s32 value = spm::evtmgr_cmd::evtGetValue(evt, evt->pCurData[0]);
    save_data::setGswByte(AP_GSW_CLUE_STAGE, static_cast<u8>(value));
    s32 & story = spm::spmario::gp->gsw0;
    if (story >= CLUE_FIRST_KNOCK && story < value)
        story = value;
    return 2;
}

static void patchClueSeller()
{
    EvtScriptCode * sw = relfScript(CLUE_SWITCH);
    const s32 swWords[] = {EVT_CMD(1, OP_SWITCH), GSW_VAR(0)};
    if (!matches(sw, swWords, 2, "4-2 old man (Ancient Clue)"))
        return;
    for (u32 i = 0; i < sizeof(sClueSets) / sizeof(sClueSets[0]); i++)
    {
        const s32 setWords[] = {EVT_CMD(2, OP_SET), GSW_VAR(0), sClueSetValues[i]};
        if (!matches(relfScript(sClueSets[i]), setWords, 3, "4-2 old man (Ancient Clue)"))
            return;
    }
    game_mode::set<s32>(&sw[1], GSW_VAR(AP_GSW_CLUE_STAGE));
    for (u32 offset : sClueSets)
    {
        EvtScriptCode * set = relfScript(offset);
        game_mode::set<s32>(&set[0], EVT_CMD(2, OP_USER_FUNC));
        game_mode::set<s32>(&set[1], reinterpret_cast<s32>(ap_clue_raise));
    }
}

// ---- 2-3's vault (mi3_01) ----

/*
    mi3_01's init marks the vault unlocked and emptied (GSWF 702, 703) from story value 87 on. Dimentio's
    chase in 8-3 goes through mi3_01 at Chapter 8's value, so the Rubies were gone before 2-3 was played
    (user, 2026-11-30). The test reads AP_GSW_VAULT_STORY, Chapter 2's own value, instead.
*/
#define VAULT_TEST 0x5fd7c  // IF_LARGE_EQUAL(GSW(0), 87) (relF file 0x10f07c)
#define VAULT_EMPTIED 87

static void setVaultStory()
{
    s32 value = story_progress::getChapterValue(2);
    save_data::setGswByte(AP_GSW_VAULT_STORY, static_cast<u8>(value > 255 ? 255 : value));
}

static void patchVault()
{
    EvtScriptCode * at = relfScript(VAULT_TEST);
    const s32 words[] = {EVT_CMD(2, OP_IF_LARGE_EQUAL), GSW_VAR(0), VAULT_EMPTIED};
    if (matches(at, words, 3, "2-3 vault (mi3_01)"))
        game_mode::set<s32>(&at[1], GSW_VAR(AP_GSW_VAULT_STORY));
}

void onMapChange()
{
    setCloudCases();
    setVaultStory();
    setClueStage();
    syncStoryLocks();
    if (!spm::swdrv::swGet(AP_GSWF_LUIGI_LOCK) && spm::swdrv::swGet(AP_GSWF_GIFT(story_gifts::GIFT_LUIGI)))
        spm::swdrv::swSet(AP_GSWF_LUIGI_LOCK);
    bool lessonCollected = spm::swdrv::swGet(AP_GSWF_GIFT(story_gifts::GIFT_BESTOVIUS));
    save_data::setGswByte(AP_GSW_LESSON, lessonCollected ? LESSON_DONE : 0);
}

// ---- Patching ----

// Makes one of Bestovius's IFs compare AP_GSW_LESSON instead of the story value.
static void patchLessonCheck(u32 offset, s32 value, s32 opcode, const char * what)
{
    EvtScriptCode * at = relfScript(offset);
    const s32 expected[] = {EVT_CMD(2, opcode), GSW_VAR(0), value};
    if (matches(at, expected, 3, what))
        game_mode::set<s32>(&at[1], GSW_VAR(AP_GSW_LESSON));
}

// Turns the lesson's SET(story value, 16) into ap_lesson(16).
static void patchLessonEnd()
{
    EvtScriptCode * at = relfScript(LESSON_END);
    const s32 expected[] = {EVT_CMD(2, OP_SET), GSW_VAR(0), LESSON_END_VALUE};
    if (matches(at, expected, 3, "Bestovius: lesson"))
    {
        game_mode::set<s32>(&at[0], EVT_CMD(2, OP_USER_FUNC));
        game_mode::set<s32>(&at[1], reinterpret_cast<s32>(ap_lesson));
    }
}

void init()
{
    findCloudCases();
    caseComparesWithSaveByte(relfScript(WATCHITT_CASE), 25, AP_GSW_WATCHITT, "Watchitt: waits for Thoreau");
    for (auto & check : sLessonChecks)
        patchLessonCheck(check.offset, check.value, check.opcode, check.what);
    patchLessonEnd();
    patchStoryLocks();
    patchLuigiLock();
    patchClueSeller();
    patchVault();
    patchWhacka();
    wii::os::OSReport("[spmap] joins: Watchitt and Bestovius patched\n");
}

}
