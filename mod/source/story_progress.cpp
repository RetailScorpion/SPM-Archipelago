#include <common.h>
#include <msl/string.h>
#include <spm/spmario.h>
#include <spm/swdrv.h>
#include <wii/os.h>

#include "save_data.h"
#include "story_progress.h"

namespace mod::story_progress {

// The value each chapter starts at: what the game sets when you go through that chapter's door
static const s32 sChapterStart[STORY_CHAPTER_COUNT + 1] = {
    STORY_HUB_VALUE, 11, 66, 101, 129, 179, 225, 303, 359,
};

// The value after each chapter's ending cutscene
static const s32 sChapterFinished[STORY_CHAPTER_COUNT + 1] = {
    0, 53, 95, 125, 173, 220, 286, 353, 419,
};

// The value after each section's ending (X-1, X-2, X-3): reaching it means the next section is
// reached. 0 = the chapter doesn't have regular sections.
static const s32 sSectionEnd[STORY_CHAPTER_COUNT + 1][3] = {
    {0, 0, 0},
    {18, 29, 38},
    {77, 83, 89},
    {106, 112, 118},
    {139, 150, 161},
    {187, 195, 203},
    {0, 0, 0},  // Sammer's Kingdom, then the World of Nothing
    {307, 328, 340},
    {365, 385, 403},  // Castle Bleck: after O'Chunks (ls1_12), Mimi (ls2_18), Dimentio (ls3_13)
};

// 8-3's Dimentio chase: ls3_12 sets 400 before it, and his fight in ls3_13 sets 403
#define DIMENTIO_CHASE_START 400
#define DIMENTIO_CHASE_END 403

/*
    Replaying the chase for a check missed in it (user, 2026-11-30). Entering ls3_12 with Chapter 8 past
    the chase (401 or more) and one of these flags clear, the live value drops to 399 for the visit, so
    the room's script starts the chase again. Chapter 8's own value stays saved in its slot: the chase's
    maps get 400 instead of it, and coming back to ls3_12 from the last one loads it again, so the room
    after the chase (ls3_12 at 401: Dimentio waits in ls3_13) and his fight don't play a second time.
*/
#define CHASE_ROOM "ls3_12"
#define CHASE_REPLAY_VALUE 399  // ls3_12's script starts the chase below 400
static const s32 sChaseFlags[] = {
    7171,  // Slim joins (mi3_01): AP_GSWF_JOIN(223)
    731,   // Boo Card (mi3_01)
    1281,  // Dark Boo Card (an2_02)
    603,   // Goomba Card (he1_02)
};
// The maps the chase goes through, in order (from a playthrough's log, 2026-11-29)
static const char * const sChaseMaps[] = {
    "he1_02", "mi3_01", "ta2_01", "sp2_03", "gn2_04", "wa1_27", "an2_02",
};

static bool isChaseMap(const char * map)
{
    for (const char * chaseMap : sChaseMaps)
    {
        if (msl::string::strcmp(map, chaseMap) == 0)
            return true;
    }
    return false;
}

static bool chaseCheckMissing()
{
    for (s32 flag : sChaseFlags)
    {
        if (!spm::swdrv::swGet(flag))
            return true;
    }
    return false;
}

// After the chapter being entered is loaded: starts, continues or ends a replay of the chase.
static void replayChase(const char * nextMap, s32 next)
{
    s32 & storyValue = spm::spmario::gp->gsw0;
    if (save_data::getGswByte(AP_GSW_CHASE_REPLAY) != 0)
    {
        if (next == STORY_CHAPTER_COUNT && isChaseMap(nextMap))
        {
            storyValue = DIMENTIO_CHASE_START;
            return;
        }
        // Back in ls3_12 from the chase, or anywhere else: Chapter 8's own value (just loaded) is back
        save_data::setGswByte(AP_GSW_CHASE_REPLAY, 0);
        wii::os::OSReport("[spmap] story: Dimentio chase replay over, %s at %d\n", nextMap, storyValue);
        return;
    }
    if (next == STORY_CHAPTER_COUNT && msl::string::strcmp(nextMap, CHASE_ROOM) == 0
        && storyValue > DIMENTIO_CHASE_START && chaseCheckMissing())
    {
        save_data::setGswByte(AP_GSW_CHASE_REPLAY, 1);
        storyValue = CHASE_REPLAY_VALUE;
        wii::os::OSReport("[spmap] story: replaying the Dimentio chase\n");
    }
}

// Which chapter a map belongs to, by the start of its name. (Chapter 7's "an" maps also host the
// Underwhere scenes after Chapter 6; those aren't handled separately yet.)
static const struct
{
    const char * prefix;
    s32 context;
} sMapPrefixes[] = {
    {"mac_", STORY_CONTEXT_HUB},
    {"he", 1}, {"mi", 2}, {"ta", 3}, {"sp", 4}, {"gn", 5}, {"wa", 6}, {"an", 7}, {"ls", 8},
};

StoryState gStory;

// The save byte where a chapter's slot is stored.
static s32 slotSaveByte(s32 chapter)
{
    return AP_GSW_STORY_SLOTS + (chapter - 1) * 2;
}

// A chapter's saved value, or its starting value if it has none yet.
static s32 loadSlot(s32 chapter)
{
    s32 value = save_data::getGswU16(slotSaveByte(chapter));
    return value != 0 ? value : sChapterStart[chapter];
}

// Saves a chapter's value.
static void storeSlot(s32 chapter, s32 value)
{
    save_data::setGswU16(slotSaveByte(chapter), static_cast<u16>(value));
}

// Refreshes the copy of every slot the developer tools display.
static void refreshToolCopy()
{
    gStory.slots[0] = STORY_HUB_VALUE;
    for (s32 chapter = 1; chapter <= STORY_CHAPTER_COUNT; chapter++)
        gStory.slots[chapter] = loadSlot(chapter);
}

void init()
{
    gStory.context = STORY_CONTEXT_NONE;
}

void resetContext()
{
    gStory.context = STORY_CONTEXT_NONE;
}

s32 contextForMap(const char * map)
{
    for (auto & entry : sMapPrefixes)
    {
        if (msl::string::strncmp(map, entry.prefix, msl::string::strlen(entry.prefix)) == 0)
            return entry.context;
    }
    return STORY_CONTEXT_NONE;
}

s32 getChapterValue(s32 chapter)
{
    return loadSlot(chapter);
}

bool isChapterFinished(s32 chapter)
{
    return loadSlot(chapter) >= sChapterFinished[chapter];
}

s32 sectionsReached(s32 chapter)
{
    if (isChapterFinished(chapter))
        return 4;
    s32 value = loadSlot(chapter);
    s32 reached = 1;
    for (s32 sectionEnd : sSectionEnd[chapter])
    {
        if (sectionEnd != 0 && value >= sectionEnd)
            reached++;
    }
    return reached;
}

void advanceChapter(s32 chapter, s32 value)
{
    if (value <= loadSlot(chapter))
        return;
    storeSlot(chapter, value);
    if (gStory.context == chapter)
        spm::spmario::gp->gsw0 = value;
    refreshToolCopy();
    wii::os::OSReport("[spmap] story: chapter %d advanced to %d\n", chapter, value);
}

// Which chapter the map being entered counts as. Two exceptions to the plain map-name rule.
static s32 nextContext(const char * nextMap, s32 storyValue)
{
    s32 next = contextForMap(nextMap);

    // A new file's prologue: its Flipside scenes need the real early values, so per-chapter values
    // only start once the prologue reaches the Lineland door.
    if (gStory.context <= STORY_CONTEXT_HUB && storyValue < STORY_PROLOGUE_END)
        return STORY_CONTEXT_NONE;

    // Castle Bleck between chapters: the Count Bleck scene after the prologue or a chapter, and
    // the Peach / Luigi intermissions, use Chapter 8's maps (ls*) at the story value from before
    // Chapter 8. They keep the value they arrive with, rather than getting Chapter 8's. Chapter 8
    // itself is entered from the hub (Flopside), or loaded from a save at 359 or more.
    if (next == STORY_CHAPTER_COUNT && gStory.context != STORY_CONTEXT_HUB
        && gStory.context != STORY_CHAPTER_COUNT && storyValue < sChapterStart[STORY_CHAPTER_COUNT])
        return STORY_CONTEXT_NONE;

    // 8-3's Dimentio chase (ls3_12, from 400 until his fight at 403) sends Mario through earlier
    // chapters' maps (he1_02, mi3_01, ...) at Chapter 8's value. They stay Chapter 8: with their own
    // chapter's value, an unvisited one played its start scene on top of the chase (user, 2026-11-29).
    if (gStory.context == STORY_CHAPTER_COUNT && next >= 1 && next < STORY_CHAPTER_COUNT
        && storyValue >= DIMENTIO_CHASE_START && storyValue < DIMENTIO_CHASE_END)
        return STORY_CHAPTER_COUNT;

    return next;
}

void onMapChange(const char * nextMap)
{
    s32 & storyValue = spm::spmario::gp->gsw0;
    s32 next = nextContext(nextMap, storyValue);

    // Save the chapter being left (sync kept it up to date; this catches the very last change).
    // Never backwards: a scene played late still sets its old value.
    if (gStory.context > STORY_CONTEXT_HUB && storyValue > loadSlot(gStory.context))
        storeSlot(gStory.context, storyValue);
    else if (gStory.context == STORY_CONTEXT_HUB && storyValue != STORY_HUB_VALUE)
        wii::os::OSReport("[spmap] story: hub wrote %d, discarded\n", storyValue);

    // Load the chapter being entered
    s32 old = storyValue;
    if (next == STORY_CONTEXT_HUB)
        storyValue = STORY_HUB_VALUE;
    else if (next != STORY_CONTEXT_NONE)
        storyValue = loadSlot(next);
    replayChase(nextMap, next);

    wii::os::OSReport("[spmap] story: map %s, context %d -> %d, value %d -> %d\n",
                      nextMap, gStory.context, next, old, storyValue);
    gStory.context = next;
    refreshToolCopy();
}

void leaveAsFromHub()
{
    s32 & storyValue = spm::spmario::gp->gsw0;
    if (gStory.context > STORY_CONTEXT_HUB && storyValue > loadSlot(gStory.context))
        storeSlot(gStory.context, storyValue);
    // (the value itself is left alone: the room being left still runs until the map changes)
    gStory.context = STORY_CONTEXT_HUB;
    refreshToolCopy();
}

void sync()
{
    if (gStory.context <= STORY_CONTEXT_HUB)
        return;
    // Only forwards; a lower value set by a late scene is undone at the next map change
    s32 value = spm::spmario::gp->gsw0;
    if (value > gStory.slots[gStory.context])
    {
        storeSlot(gStory.context, value);
        gStory.slots[gStory.context] = value;
    }
}

}
