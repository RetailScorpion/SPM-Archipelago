#include <common.h>
#include <evt_cmd.h>
#include <msl/string.h>
#include <spm/mario_pouch.h>
#include <spm/evt_snd.h>
#include <spm/spmario.h>
#include <wii/os.h>

#include "cutscene_skips.h"
#include "game_mode.h"
#include "mailbox.h"
#include "options_menu.h"
#include "save_data.h"
#include "script_patching.h"
#include "story_progress.h"

namespace mod::cutscene_skips {

using namespace mod::script_patching;

#define BLECK_SCENE_MAP "ls4_11"  // Castle Bleck's throne room
#define ITEM_RETURN_PIPE 50

// Whether a map is one of the opening's (aa1_*, aa2_*). aa3_01 is the ending and aa4_01 the title
// screen's background, so they don't count.
static bool isOpeningMap(const char * map)
{
    return msl::string::strncmp(map, "aa1_", 4) == 0 || msl::string::strncmp(map, "aa2_", 4) == 0;
}

/*
    A new file: an opening map at story value 0. Vanilla ends the Tippi scene by setting the story
    value to 2 and going to Flipside Tower (mac_02), where Merlon's scenes (story values 2-9) give the
    first Pure Heart and the Return Pipe. All of that is skipped: the file starts in Flipside Tower
    at the prologue's end, and Mario gets the Return Pipe Merlon would have given. Which doors are
    open comes from the seed's Pure Hearts (pure_hearts).
*/
static bool skipOpening(spm::seqdrv::SeqWork * wp)
{
    if (spm::spmario::gp->gsw0 != 0 || !isOpeningMap(wp->p0))
        return false;
    wii::os::OSReport("[spmap] cutscenes: new file, skipping the opening (%s) and Merlon to Flipside Tower\n", wp->p0);
    spm::spmario::gp->gsw0 = STORY_PROLOGUE_END;
    spm::mario_pouch::pouchAddItem(ITEM_RETURN_PIPE);
    wp->p0 = "mac_02";
    wp->p1 = nullptr;
    return true;
}

/*
    The Count Bleck scenes: the game heads to ls4_11 right after the prologue (story value 9) or a
    chapter's ending (its "finished" value). Each entry says where that scene sends Mario at its end.
    After Chapters 1 and 2, that's the end of the Peach / Luigi scene that follows it.
    The chapters' own values aren't changed (the hub ignores what these scenes set); the prologue's
    is, since it carries on into Chapter 1 (the scene sets 10).
*/
static const struct
{
    s32 storyValue;     // the story value when the game heads to the scene
    const char * map;   // where Mario ends up
    const char * door;  // which door he arrives by (nullptr = the map's default spot)
    s32 newValue;       // story value to set, or -1 to leave it
} sBleckScenes[] = {
    {9, "he1_01", "doa1_l", 10},     // prologue -> 1-1
    {53, "mac_02", "doa6_l", -1},    // Chapter 1 -> Bleck (54) -> Peach (55-57)
    {95, "mac_02", "doa8_l", -1},    // Chapter 2 -> Bleck (96) -> Luigi (97-98)
    {125, "mac_02", "doa9_l", -1},   // Chapter 3 -> Bleck (126)
    {173, "mac_02", "doa10_l", -1},  // Chapter 4 -> Bleck (174)
    {220, "mac_02", nullptr, -1},    // Chapter 5 -> Bleck (221)
    {286, "mac_02", "doa12_l", -1},  // Chapter 6 -> Bleck (287)
    {353, "mac_02", nullptr, -1},    // Chapter 7 -> Bleck (354)
};

static bool skipBleckScene(spm::seqdrv::SeqWork * wp)
{
    if (msl::string::strcmp(wp->p0, BLECK_SCENE_MAP) != 0)
        return false;
    s32 & storyValue = spm::spmario::gp->gsw0;
    for (auto & scene : sBleckScenes)
    {
        if (scene.storyValue != storyValue)
            continue;
        wii::os::OSReport("[spmap] cutscenes: skipping the Count Bleck scene at story value %d, to %s\n",
                          storyValue, scene.map);
        if (scene.newValue >= 0)
            storyValue = scene.newValue;
        wp->p0 = scene.map;
        wp->p1 = scene.door;
        return true;
    }
    return false;
}

/*
    King Sammer's scenes around the first Sammer Guy duel (wa1_02). Below Chapter 6 value 228 the room
    plays its scripted version: King Sammer's welcome and the Sammer Guy's challenge (227), the duel,
    then his explanation of the duels (228). Its entry in the story's room table has no values (0, 0),
    since the scenes run that duel, so the room's ordinary version counts its Sammer Guy as beaten.
    When skipping, the room always plays its ordinary version, and its table entry gets the values
    the other rooms have: the duel starts at 227 and winning it sets 228. Without skipping, both go
    back to vanilla.
*/
#define SAMMER_SCENES_CASE 0xd7178    // wa1_02's SWITCH on the story value: CASE_SMALL(228), scripted
#define SAMMER_SCENES_VALUE 228
#define SAMMER_STORY_ROOMS 0xd1938    // the story's Sammer room table (relF section 5), 0x28 per room
#define SAMMER_ROOM_START 3           // words: story value when the duel starts, then when it's won
#define SAMMER_ROOM_WON 4
#define SAMMER_FIRST_START 227
#define SAMMER_FIRST_WON 228

static s32 * sFirstSammerRoom;

static void patchSammerScenes()
{
    caseComparesWithSaveByte(relfScript(SAMMER_SCENES_CASE), SAMMER_SCENES_VALUE, AP_GSW_SAMMER_SCENES,
                             "first Sammer duel: scenes");
    s32 * room = relfScript(SAMMER_STORY_ROOMS);
    const s32 expected[] = {0, 1, 0, 0};  // state, gate 1, no story values
    if (matches(room + 1, expected, 4, "first Sammer duel: story room"))
        sFirstSammerRoom = room;
}

static void setSammerScenes(bool skip)
{
    save_data::setGswByte(AP_GSW_SAMMER_SCENES, skip ? 0 : SAMMER_SCENES_VALUE);
    if (sFirstSammerRoom != nullptr)
    {
        sFirstSammerRoom[SAMMER_ROOM_START] = skip ? SAMMER_FIRST_START : 0;
        sFirstSammerRoom[SAMMER_ROOM_WON] = skip ? SAMMER_FIRST_WON : 0;
    }
}

/*
    Dimentio and Mr. L after Brobot L-type (wa1_27): the script that ends the fight sets Chapter 6 to
    286, then plays their scene, then the save prompt and the map change to Count Bleck's scene (which
    skipBleckScene sends on to Flipside). When skipping, the command after the 286 becomes a jump to a
    label put in place of the short wait before the save prompt. The script has no labels of its own;
    the game collects a script's labels when it starts, so the patch is in place before it runs.
*/
#define JUMP_LABEL 77
#define OP_LBL 3
#define OP_GOTO 4
#define OP_WAIT_FRM 9

static const struct
{
    u32 offset;     // bytes from the start of relF's script section
    s32 count;      // words replaced
    s32 skip[4];    // the words when skipping
    s32 vanilla0;   // the vanilla first word (checked once)
    const char * what;
} sJumpPatches[] = {
    // USER_FUNC(evt_snd_bgmoff_f_d, 2, 3000) -> GOTO(77), WAIT_FRM(0) (never reached)
    {0xdb394, 4, {EVT_CMD(1, OP_GOTO), JUMP_LABEL, EVT_CMD(1, OP_WAIT_FRM), 0}, EVT_CMD(3, OP_USER_FUNC),
     "Brobot L-type: jump past Dimentio and Mr. L"},
    // WAIT_MSEC(500) -> LBL(77)
    {0xdc018, 2, {EVT_CMD(1, OP_LBL), JUMP_LABEL}, EVT_CMD(1, 10), "Brobot L-type: the save prompt"},
};
static s32 sJumpVanilla[2][4];  // each patch's vanilla words, kept to put back
static bool sJumpReady;

static void patchJumps()
{
    for (u32 i = 0; i < sizeof(sJumpPatches) / sizeof(sJumpPatches[0]); i++)
    {
        if (!matches(relfScript(sJumpPatches[i].offset), &sJumpPatches[i].vanilla0, 1, sJumpPatches[i].what))
            return;
    }
    for (u32 i = 0; i < sizeof(sJumpPatches) / sizeof(sJumpPatches[0]); i++)
    {
        const s32 * at = relfScript(sJumpPatches[i].offset);
        for (s32 w = 0; w < sJumpPatches[i].count; w++)
            sJumpVanilla[i][w] = at[w];
    }
    sJumpReady = true;
}

static void setJumps(bool skip)
{
    if (!sJumpReady)
        return;
    for (u32 i = 0; i < sizeof(sJumpPatches) / sizeof(sJumpPatches[0]); i++)
    {
        s32 * at = relfScript(sJumpPatches[i].offset);
        for (s32 w = 0; w < sJumpPatches[i].count; w++)
            at[w] = skip ? sJumpPatches[i].skip[w] : sJumpVanilla[i][w];
    }
}

/*
    Tippi's welcome and pointing tutorial at the start of 1-1 (he1_01). Below story value 12 the map's
    start-up runs the chapter opening (the book page and title card) and hands it Tippi's welcome to
    play after it (story value 12); a line about pointing follows (13), then the tutorial, where
    pointing at the hidden spot reveals Bestovius's house (14). Below 14 the start-up hides the house's
    door and leaves it for Tippi to find; revealing it (a short line from Tippi) sets 14. So when
    skipping, the welcome is swapped for a script that only starts the music and sets 13: the
    talking is skipped, but the door is still hidden until Mario finds it with Tippi, as in vanilla.
    The title card still plays. (Tippi can point from story value 9 anyway: tippi_always_on.)
*/
#define TIPPI_WELCOME_ARG 0x3af74  // in he1_01's start-up: SET(LW(0), <Tippi's welcome>), its script word
#define TUTORIAL_TALK_DONE 13        // Tippi's welcome and pointing line over; the house still hidden

EVT_BEGIN(ap_skip_tippi_tutorial)
    USER_FUNC(spm::evt_snd::evt_snd_bgmon, 0, PTR("BGM_MAP_STG1"))
    SET(GSW(0), TUTORIAL_TALK_DONE)
    RETURN()
EVT_END()

static s32 * sWelcomeArg;
static s32 sWelcomeVanilla;

static void patchTippiTutorial()
{
    s32 * at = relfScript(TIPPI_WELCOME_ARG);
    const s32 expectedHeader[] = {EVT_CMD(2, OP_SET), LW_VAR(0)};
    if (!matches(at - 2, expectedHeader, 2, "Tippi's welcome in 1-1"))
        return;
    sWelcomeArg = at;
    sWelcomeVanilla = *at;
}

static void setTippiTutorial(bool skip)
{
    if (sWelcomeArg != nullptr)
        *sWelcomeArg = skip ? reinterpret_cast<s32>(ap_skip_tippi_tutorial) : sWelcomeVanilla;
}

void init()
{
    patchSammerScenes();
    patchJumps();
    patchTippiTutorial();
}

bool playCutscenes()
{
    return !options_menu::get(options_menu::OPTION_SKIP_CUTSCENES);
}

/*
    5-1's arrival (user, 2026-11-08): Chapter 5 starts at 179 in Downtown of Crag (gn1_01), where Mario
    drops out of the sky, the Cragnons take him to their chief Marbald, and the Floro Sapiens snatch
    villagers ("HEEEEEELP!"); that last scene sets 181 and gives Mario control at the town's left
    (gn1_01's scripts: 180 at relF 0x15e828, 181 at 0x15fdc0; the user's save at 181 was the reference).
    When skipping, arriving there before 181 goes straight to 181, through the chapter door's usual
    entrance (user: as the tower's door brings Mario once the story is past it): doa5_l, which the tower's
    section menu uses for 5-1 (relF evt_mac_door_section_dest: Chapter 5, section 1 = gn1_01, doa5_l).
*/
#define CRAG_MAP "gn1_01"
#define CRAG_DOOR "doa5_l"
#define CRAG_START 179
#define CRAG_FREE 181

static void skipCragArrival(spm::seqdrv::SeqWork * wp)
{
    if (msl::string::strcmp(wp->p0, CRAG_MAP) != 0)
        return;
    if (game_mode::vanilla())
    {
        s32 & storyValue = spm::spmario::gp->gsw0;
        if (storyValue < CRAG_START || storyValue >= CRAG_FREE)
            return;
        storyValue = CRAG_FREE;
    }
    else
    {
        s32 value = story_progress::getChapterValue(5);
        if (value < CRAG_START || value >= CRAG_FREE)
            return;
        story_progress::advanceChapter(5, CRAG_FREE);
    }
    wii::os::OSReport("[spmap] cutscenes: skipping 5-1's arrival and the Cragnon chief (to %d)\n", CRAG_FREE);
    wp->p1 = CRAG_DOOR;
}

/*
    The scenes at the start of each section (user, 2026-12-03: skip "the talky junk that happens before
    you can control your character", but keep the chapter title cards). A section's first map starts
    the shared storybook intro (main.dol 0x803cc788) while the story value is below that section's
    value, and hands it the section's own scene to play after it (Tippi's welcome in 1-1, Francis in
    3-4, ...). That scene sets the section's value, and below it the intro plays again. When skipping,
    arriving there sets the value straight away, so neither plays and the map starts as it does on a
    later visit: through a chapter door, that's with the chapter's title card (main.dol 0x803cde18).
    The intro picks its section from the story value (the first value it's below) and only plays in
    that section's map, so the value is only moved from the section before's value up.
    The scenes were checked to do nothing else that matters (relF scripts, US 1.0): most only talk and
    set the value. Left alone:
      - 4-1 (sp1_01): Mario can't breathe in space and is sent back to Flipside, which starts the hunt
        for the Space Helmet there
      - 5-1 (gn1_01): its own skip, skipCragArrival, which also skips the scene after the first
      - 1-1 (he1_01) goes to 13, not 12: past Tippi's pointing line too (the welcome's swap below does
        the same), with Bestovius's house still to find
    8-3's Dimentio chase runs through mi3_01 and ta2_01 at Chapter 8's value (400), where no intro
    plays, so on a randomizer file nothing is moved during the chase or a replay of it (the logic
    session's catch, 2026-12-03): Chapter 8 at 400-402, or AP_GSW_CHASE_REPLAY set. (A vanilla file
    goes by the live value, which is 400 there.)
*/
#define DIMENTIO_CHASE_START 400  // (story_progress.cpp too)
#define DIMENTIO_CHASE_END 403

static bool inDimentioChase()
{
    if (save_data::getGswByte(AP_GSW_CHASE_REPLAY) != 0)
        return true;
    s32 value = story_progress::getChapterValue(8);
    return value >= DIMENTIO_CHASE_START && value < DIMENTIO_CHASE_END;
}

static const struct
{
    const char * map;  // the section's first map
    s32 chapter;
    s32 from;          // the section before's value: below it, the intro wouldn't play here
    s32 value;         // the section's value, which its scene sets
    s32 setTo;         // what skipping sets
} sSectionStarts[] = {
    {"he1_01", 1, 0, 12, TUTORIAL_TALK_DONE},
    {"he2_01", 1, 12, 19, 19}, {"he3_01", 1, 19, 30, 30}, {"he4_01", 1, 30, 39, 39},
    {"mi1_01", 2, 39, 67, 67}, {"mi2_01", 2, 67, 78, 78}, {"mi3_01", 2, 78, 84, 84}, {"mi4_01", 2, 84, 90, 90},
    {"ta1_01", 3, 90, 102, 102}, {"ta2_01", 3, 102, 107, 107}, {"ta3_01", 3, 107, 113, 113},
    {"ta4_01", 3, 113, 119, 119},  // (its scene takes Mario to Francis and Tippi in ta4_13 and back)
    {"sp2_01", 4, 130, 140, 140}, {"sp3_01", 4, 140, 151, 151}, {"sp4_01", 4, 151, 162, 162},
    {"gn2_01", 5, 180, 188, 188}, {"gn3_01", 5, 188, 196, 196}, {"gn4_01", 5, 196, 204, 204},
    {"wa1_01", 6, 204, 226, 226}, {"wa2_01", 6, 226, 273, 273},
    {"an1_01", 7, 273, 304, 304}, {"an2_01", 7, 304, 308, 308}, {"an3_01", 7, 308, 329, 329},
    {"an4_01", 7, 329, 341, 341},
    {"ls1_01", 8, 341, 360, 360}, {"ls2_01", 8, 360, 372, 372}, {"ls3_01", 8, 372, 388, 388},
    {"ls4_01", 8, 388, 406, 406},
};

static void skipSectionStart(spm::seqdrv::SeqWork * wp)
{
    for (auto & section : sSectionStarts)
    {
        if (msl::string::strcmp(wp->p0, section.map) != 0)
            continue;
        if (game_mode::vanilla())
        {
            s32 & storyValue = spm::spmario::gp->gsw0;
            if (storyValue < section.from || storyValue >= section.value)
                return;
            storyValue = section.setTo;
        }
        else
        {
            s32 value = story_progress::getChapterValue(section.chapter);
            if (value < section.from || value >= section.value || inDimentioChase())
                return;
            story_progress::advanceChapter(section.chapter, section.setTo);
        }
        wii::os::OSReport("[spmap] cutscenes: skipping %s's intro and opening scene (to %d)\n", section.map,
                          section.setTo);
        return;
    }
}

void onMapChange(spm::seqdrv::SeqWork * wp)
{
    // A new file gets the last played file's settings before deciding on its opening; any other map
    // change with a file loaded remembers that file's
    if (wp->p0 != nullptr && spm::spmario::gp->gsw0 == 0 && isOpeningMap(wp->p0))
        options_menu::carryOverToNewFile();
    else if (wp->p0 != nullptr && spm::spmario::gp->gsw0 != 0)
        options_menu::remember();

    bool play = playCutscenes();
    setSammerScenes(!play);
    setJumps(!play);
    setTippiTutorial(!play);
    if (wp->p0 == nullptr || play)
        return;
    skipCragArrival(wp);  // for vanilla files too: it's within the chapter's own story
    skipSectionStart(wp);  // (likewise)
    // A vanilla file starts and carries on as vanilla does: the opening and the Count Bleck scenes move
    // the story value along in ways only the randomizer's own story handling copes with (game_mode)
    if (game_mode::vanilla())
        return;
    if (!skipOpening(wp))
        skipBleckScene(wp);
}

}
