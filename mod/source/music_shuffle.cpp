#include <common.h>
#include <msl/stdio.h>
#include <msl/string.h>
#include <spm/spmario.h>
#include <spm/spmario_snd.h>
#include <wii/dvd.h>
#include <wii/os.h>

#include "code_patching.h"
#include "game_addresses.h"
#include "music_shuffle.h"
#include "options_menu.h"

namespace mod::music_shuffle {

// The game's track list holds at most this many tracks (its lookup stops there)
#define MAX_TRACKS 150

/*
    Tracks that play once (fanfares, chapter starts, the credits...): the ones whose music file has
    its "loop" setting off. Found by reading each track's .brstm file header on the disc (through
    sound/wiimario_snd.brsar), US 1.0.
    The game waits for some of these to finish; a looping song in their place never would. And a
    jingle in a looping song's place leaves silence once it ends. So they only trade with each other.
*/
static const char * const sPlayOnce[] = {
    "BGM_EVT_OPENING1", "BGM_EVT_STAFF1", "BGM_EVT_YADO1", "BGM_EVT_HAMERU1",
    "BGM_EVT_MAP_START1", "BGM_EVT_MAP_START2", "BGM_EVT_MAP_START3", "BGM_EVT_MAP_START4",
    "BGM_EVT_MAP_START5", "BGM_EVT_MAP_START6", "BGM_EVT_MAP_START7", "BGM_EVT_MAP_START8",
    "BGM_EVT_HOUKAI1", "BGM_EVT_STG7_RPG_FF1", "BGM_EVT_BOOK_OPEN1", "BGM_EVT_HAPPY_FLOWER1",
    "BGM_FF_AREA_CLEAR1", "BGM_FF_AREA_START1", "BGM_FF_GAMEOVER1", "BGM_FF_MISS1",
    "BGM_FF_CORRECT1", "BGM_FF_FAULT1", "BGM_FF_UMAI1", "BGM_FF_CORRECT2",
    "BGM_FF_COMPANION1", "BGM_FF_ITEM_GET1", "BGM_FF_PURE_HEART_GET1_S2", "BGM_FF_FAIRLIN_GET1",
    "BGM_FF_KEYITEM_GET1", "BGM_FF_LEVELUP1", "BGM_FF_ZIGENWAZA_GET1", "BGM_FF_CARD_GET1",
};

#define CUSTOM_FANFARE_PREFIX "CUSTOM_FF_"

// Whether a track plays once (is in the list above, or is a custom fanfare).
static bool isPlayOnce(const char * name)
{
    if (msl::string::strncmp(name, CUSTOM_FANFARE_PREFIX, msl::string::strlen(CUSTOM_FANFARE_PREFIX)) == 0)
        return true;
    for (const char * once : sPlayOnce)
    {
        if (msl::string::strcmp(name, once) == 0)
            return true;
    }
    return false;
}

// ---- Custom songs ----

/*
    Songs the user converted with tools/song_converter.py ("Custom Songs" folder), which
    tools/make_dev_disc.py puts on the disc as sound/custom/00.brstm, 01.brstm, ... Music shuffle
    mixes them in with the game's looping songs.

    The game only plays songs from its sound archive (sound/wiimario_snd.brsar), so each custom song
    gets a track list entry ("CUSTOM_SONG_<n>") that plays the archive's unused BGM_DUMMY sound, and
    when that sound's file (dummy_32k.brstm) is opened, the custom song's file is opened instead. The
    game's songs and BGM_DUMMY are all 2-channel looping streams, like the converter's.

    The game's track list (BgmEntry[150], 143 used) is copied into a longer one with the custom
    entries after the game's, and the game's lookup (spsndBGMOn_f_d) is let past 150.

    Custom fanfares (user, 2026-12-01) work the same way, from sound/customff/NN.brstm, as
    "CUSTOM_FF_<n>" entries after the custom songs. Their files have the "loop" setting off, so the
    stream ends by itself, and Shuffle fanfares mixes them in with the game's play-once tracks, whole
    (the user chose no trimming), CUSTOM_WEIGHT times each like the songs.
*/
// (MAX_CUSTOM_SONGS in apworld/spm/patcher.py too.) Raised from 100 (user, 2026-12-01: "I need more
// songs"); each takes 12 + 16 bytes here and 4 in the shuffle's pool. Only the game's looping tracks'
// places are filled, so the more custom songs, the fewer of them (and of the game's songs) one file hears.
#define MAX_CUSTOM 500
#define MAX_CUSTOM_FANFARES 50
#define CUSTOM_COUNT (MAX_CUSTOM + MAX_CUSTOM_FANFARES)
#define LIST_SIZE (MAX_TRACKS + CUSTOM_COUNT)
// How many times each custom song or fanfare goes into the shuffle's pool (a game track goes in once)
#define CUSTOM_WEIGHT 2
#define DUMMY_SOUND 1233             // BGM_DUMMY's number in the sound archive
#define DUMMY_FILE "dummy_32k.brstm"
#define CUSTOM_PATH "/sound/custom/%02d.brstm"
#define CUSTOM_FANFARE_PATH "/sound/customff/%02d.brstm"
static u32 * const LOOKUP_LIMIT_A = reinterpret_cast<u32 *>(0x80239f94);  // cmpwi r29, 150
static u32 * const LOOKUP_LIMIT_B = reinterpret_cast<u32 *>(0x80239f9c);  // cmpwi r29, 150
#define CMPWI_R29(imm) (0x2C1D0000 | ((imm) & 0xFFFF))

static spm::spmario_snd::BgmEntry sList[LIST_SIZE + 1];  // the longer list (null name at the end)
// The custom songs' names, then the custom fanfares' (sCustomCount + sFanfareCount used)
static char sCustomNames[CUSTOM_COUNT][16];
static s32 sGameTracks;   // the game's own tracks: the first ones in the list
static s32 sCustomCount;  // custom songs
static s32 sFanfareCount; // custom fanfares
static bool sListReady;
static char sCustomPath[32];  // the custom song the next opening of DUMMY_FILE gets ("" = none)

// Testing only: the title screen plays this custom song (its number on the disc: Custom Songs in name
// order), whatever the settings; -1 = off. 4 = Tokyo Daylight, for testing loop points (user,
// 2026-11-29). Set back to -1 after testing.
#define TEST_TITLE_CUSTOM -1
#define TITLE_TRACK "BGM_EVT_TITLE1"

static s32 (*DVDConvertPathToEntrynumReal)(const char * path);

// Whether `text` ends with `end`.
static bool endsWith(const char * text, const char * end)
{
    u32 a = msl::string::strlen(text);
    u32 b = msl::string::strlen(end);
    return a >= b && msl::string::strcmp(text + a - b, end) == 0;
}

// Runs instead of the game's "find a file on the disc": the dummy song's file is the custom song's.
static s32 DVDConvertPathToEntrynumHook(const char * path)
{
    if (sCustomPath[0] != '\0' && endsWith(path, DUMMY_FILE))
        return DVDConvertPathToEntrynumReal(sCustomPath);
    return DVDConvertPathToEntrynumReal(path);
}

// The custom song or fanfare number of a track name (fanfares after the songs), or -1.
static s32 customIndex(const char * name)
{
    for (s32 i = 0; i < sCustomCount + sFanfareCount; i++)
    {
        if (msl::string::strcmp(name, sCustomNames[i]) == 0)
            return i;
    }
    return -1;
}

// The next opening of DUMMY_FILE gets custom song or fanfare number `custom` (nothing if -1).
static void pointDummyAt(s32 custom)
{
    if (custom >= sCustomCount)
        msl::stdio::snprintf(sCustomPath, sizeof(sCustomPath), CUSTOM_FANFARE_PATH, custom - sCustomCount);
    else if (custom >= 0)
        msl::stdio::snprintf(sCustomPath, sizeof(sCustomPath), CUSTOM_PATH, custom);
}

/*
    Un-pausing a music player opens its music file again, so a paused custom song would come back as
    whichever custom song started last. Thoreau's join pauses the room's song (player 0), plays the
    Pixl song on player 1 and un-pauses player 0 at the end: with both custom, player 0 came back
    playing the Pixl song's file, crackly (user, 2026-12-04; read live: player 0 on CUSTOM_SONG_185,
    the redirect on 97). So before an un-pause, the redirect goes back to that player's own song.
*/
static void pointDummyAtPlayer(s32 player)
{
    spm::spmario_snd::BgmEntry * entry = game_addresses::spsndBgmPlayers[player].bgmEntry;
    if (entry != nullptr && entry->name != nullptr)
        pointDummyAt(customIndex(entry->name));
}

// How many files numbered from 00 there are at `format` on the disc, up to `most`.
static s32 countFiles(const char * format, s32 most)
{
    char path[32];
    s32 count = 0;
    while (count < most)
    {
        msl::stdio::snprintf(path, sizeof(path), format, count);
        if (DVDConvertPathToEntrynumReal(path) < 0)
            break;
        count++;
    }
    return count;
}

// List entry `index` (after the game's) for a custom track: `like`'s settings (volume, player...),
// playing the dummy sound.
static void addCustom(s32 index, const char * format, s32 number, const spm::spmario_snd::BgmEntry & like)
{
    msl::stdio::snprintf(sCustomNames[index], sizeof(sCustomNames[index]), format, number);
    spm::spmario_snd::BgmEntry & entry = sList[sGameTracks + index];
    entry = like;
    entry.name = sCustomNames[index];
    entry.brsarIdx = DUMMY_SOUND;
}

// Once: counts the game's tracks and the custom songs on the disc, and (if there are any) gives the
// game the longer list.
static void prepareList()
{
    if (sListReady)
        return;
    sListReady = true;
    spm::spmario_snd::BgmEntry * game = game_addresses::spsbgmlist;
    sGameTracks = 0;
    while (sGameTracks < MAX_TRACKS && game[sGameTracks].name != nullptr)
        sGameTracks++;
    sCustomCount = countFiles(CUSTOM_PATH, MAX_CUSTOM);
    sFanfareCount = countFiles(CUSTOM_FANFARE_PATH, MAX_CUSTOM_FANFARES);
    wii::os::OSReport("[spmap] musicshuffle: %d custom songs, %d custom fanfares\n", sCustomCount, sFanfareCount);
    if (sCustomCount + sFanfareCount == 0 || sGameTracks == 0)
        return;
    // The fanfares get a game fanfare's settings: the item jingle's, or else the first play-once track's
    s32 fanfareLike = -1;
    for (s32 i = 0; i < sGameTracks; i++)
    {
        if (msl::string::strcmp(game[i].name, "BGM_FF_ITEM_GET1") == 0)
        {
            fanfareLike = i;
            break;
        }
        if (fanfareLike < 0 && isPlayOnce(game[i].name))
            fanfareLike = i;
    }
    if (fanfareLike < 0)
        fanfareLike = 0;
    msl::string::memcpy(sList, game, sGameTracks * sizeof(sList[0]));
    for (s32 i = 0; i < sCustomCount; i++)
        addCustom(i, "CUSTOM_SONG_%02d", i, game[0]);  // a map song's settings
    for (s32 i = 0; i < sFanfareCount; i++)
        addCustom(sCustomCount + i, CUSTOM_FANFARE_PREFIX "%02d", i, game[fanfareLike]);
    sList[sGameTracks + sCustomCount + sFanfareCount].name = nullptr;
    code_patching::writeInstruction(LOOKUP_LIMIT_A, CMPWI_R29(LIST_SIZE));
    code_patching::writeInstruction(LOOKUP_LIMIT_B, CMPWI_R29(LIST_SIZE));
    game_addresses::spsbgmlist = sList;
}

// ---- The shuffle ----

static s32 sTrackCount;
static u16 sShuffled[MAX_TRACKS];  // for each track number: the number of the track played instead
static u32 sSeed;                 // the seed the shuffle was made with
static bool sBuilt;

// Turns the save file's name into a number, always the same for the same name ("FNV-1a" hash).
static u32 hashName(const char * name)
{
    u32 hash = 2166136261u;
    for (; *name; name++)
        hash = (hash ^ static_cast<u8>(*name)) * 16777619u;
    return hash;
}

// The next number in a repeatable random sequence ("xorshift"): the same seed always gives the
// same sequence.
static u32 nextRandom(u32 & state)
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

// Shuffles the tracks in one group (looping, or play-once) among themselves.
static void shuffleGroup(bool playOnce, u32 & randomState)
{
    spm::spmario_snd::BgmEntry * list = game_addresses::spsbgmlist;
    static u16 members[MAX_TRACKS];
    s32 count = 0;
    for (s32 i = 0; i < sTrackCount; i++)
    {
        if (isPlayOnce(list[i].name) == playOnce)
            members[count++] = static_cast<u16>(i);
    }

    // Shuffle a copy of the group (the "Fisher-Yates" method: from the end, swap each place with a
    // random place before it). The custom songs join the looping songs' copy, and the custom fanfares
    // the play-once tracks' copy, CUSTOM_WEIGHT times each, so some of the copy is left over: a custom
    // track can take up to CUSTOM_WEIGHT places, and is heard more than a game track (user, 2026-11-25:
    // "weighted slightly heavier").
    static u16 order[MAX_TRACKS + CUSTOM_COUNT * CUSTOM_WEIGHT];  // (static: too big for the stack)
    msl::string::memcpy(order, members, count * sizeof(order[0]));
    s32 pool = count;
    s32 first = playOnce ? sGameTracks + sCustomCount : sGameTracks;
    s32 customs = playOnce ? sFanfareCount : sCustomCount;
    for (s32 copy = 0; copy < CUSTOM_WEIGHT; copy++)
    {
        for (s32 i = 0; i < customs; i++)
            order[pool++] = static_cast<u16>(first + i);
    }
    for (s32 i = pool - 1; i > 0; i--)
    {
        s32 j = nextRandom(randomState) % (i + 1);
        u16 swap = order[i];
        order[i] = order[j];
        order[j] = swap;
    }
    // Each track plays the one now in its place
    for (s32 i = 0; i < count; i++)
        sShuffled[members[i]] = order[i];
}

// Builds the shuffle for a seed: looping tracks first, then the play-once tracks.
static void build(u32 seed)
{
    prepareList();
    sTrackCount = sGameTracks;

    u32 randomState = seed ? seed : 1;
    shuffleGroup(false, randomState);
    shuffleGroup(true, randomState);
    sSeed = seed;
    sBuilt = true;
    wii::os::OSReport("[spmap] musicshuffle: %d tracks (and %d custom songs, %d custom fanfares) shuffled for \"%s\"\n",
                      sTrackCount, sCustomCount, sFanfareCount, spm::spmario::gp->saveName);
}

// The track to play instead of `name`, if its group's setting (Music shuffle or Shuffle fanfares)
// is on; otherwise `name` itself.
static const char * replacement(const char * name)
{
    bool playOnce = isPlayOnce(name);
    if (!options_menu::get(playOnce ? options_menu::OPTION_FANFARE_SHUFFLE : options_menu::OPTION_MUSIC_SHUFFLE))
        return name;
    u32 seed = hashName(spm::spmario::gp->saveName);
    if (!sBuilt || seed != sSeed)
        build(seed);
    spm::spmario_snd::BgmEntry * list = game_addresses::spsbgmlist;
    for (s32 i = 0; i < sTrackCount; i++)
    {
        if (msl::string::strcmp(list[i].name, name) == 0)
            return list[sShuffled[i]].name;
    }
    return name;
}

// ---- Letting a shuffled jingle play to the end ----

/*
    The game times what comes after a jingle by the original jingle's length. For example, getting
    an item stops music player 2 (the jingle) and turns the others back up after 1 to 3 seconds. So
    while a replacement jingle is still playing:
      - a request to stop its player, or to start another track on it, waits until it ends
      - turning the other players' volume back up waits too
      - so does un-pausing another player. Cutscenes pause a song for a jingle and un-pause it after
        the jingle's original length: Thoreau's join pauses the Pixl song (player 1) for
        BGM_FF_FAIRLIN_GET1 (player 2), and the end of the scene un-pauses the room's song (player 0).
        Without the wait, those songs came back on top of a longer replacement jingle (user,
        2026-12-04: the join's music "keeps playing after the check is obtained", crackly, with the
        room's song under it)
    The game has 3 music players. Each track request says which one in the lowest 4 bits of its flags.
*/
#define MUSIC_PLAYERS 3
#define FLAGS_PLAYER_BITS 0xF
// The longest a jingle is waited for: 20 seconds (the credits count as a play-once track). A custom
// fanfare is waited for until it really ends, however long (user, 2026-12-01): its file doesn't loop
// (the converter and patcher see to that), so its stream does end.
#define HOLD_MAX_FRAMES (60 * 20)

// What's being held back on one music player
struct Hold
{
    bool active;         // a replacement jingle was started on this player
    s32 frames;          // how long it has been playing
    bool untilEnd;       // a custom fanfare: no HOLD_MAX_FRAMES limit
    bool stopWaiting;    // the game asked to stop the player meanwhile
    s32 stopFade;
    bool trackWaiting;   // the game asked to start a track on it meanwhile (its original name)
    u32 trackFlags;
    const char * trackName;
    s32 trackFade;
};
static Hold sHolds[MUSIC_PLAYERS];
static bool sVolumeRestoreWaiting[MUSIC_PLAYERS];
static s32 sVolumeRestoreFade[MUSIC_PLAYERS];
static bool sResumeWaiting[MUSIC_PLAYERS];
static s32 sResumeFade[MUSIC_PLAYERS];

// Whether a music player is still playing its track (the sound library clears the handle when a
// stream ends).
static bool stillPlaying(s32 player)
{
    spm::spmario_snd::BgmPlayer & p = game_addresses::spsndBgmPlayers[player];
    return p.bgmEntry != nullptr && p.soundHandle.mSound != nullptr;
}

// Whether a player is playing a replacement jingle that's still going.
static bool holding(s32 player)
{
    return player >= 0 && player < MUSIC_PLAYERS && sHolds[player].active && stillPlaying(player);
}

// Whether any player is.
static bool anyHolding()
{
    for (s32 player = 0; player < MUSIC_PLAYERS; player++)
    {
        if (holding(player))
            return true;
    }
    return false;
}

// Starts a track (or its replacement), and notes whether it's a replacement jingle to hold for.
static s32 (*spsndBGMOn_f_dReal)(u32 flags, const char * name, s32 fadeMsec);
static s32 startTrack(u32 flags, const char * name, s32 fadeMsec)
{
    s32 player = flags & FLAGS_PLAYER_BITS;
    const char * played = name != nullptr && game_addresses::spsbgmlist != nullptr ? replacement(name) : name;
#if TEST_TITLE_CUSTOM >= 0
    if (name != nullptr && msl::string::strcmp(name, TITLE_TRACK) == 0 && game_addresses::spsbgmlist != nullptr)
    {
        prepareList();
        if (TEST_TITLE_CUSTOM < sCustomCount)
            played = sCustomNames[TEST_TITLE_CUSTOM];
    }
#endif
    s32 custom = played != nullptr ? customIndex(played) : -1;
    pointDummyAt(custom);
    s32 result = spsndBGMOn_f_dReal(flags, played, fadeMsec);
    if (player < MUSIC_PLAYERS)
        sResumeWaiting[player] = false;  // a new track: an old un-pause is for the old one
    if (player < MUSIC_PLAYERS)
        sHolds[player] = Hold{played != name && isPlayOnce(name), 0, custom >= sCustomCount, false, 0, false, 0, nullptr, 0};
    return result;
}

// Runs instead of the game's "start a track". Every song starts here.
static s32 spsndBGMOn_f_dHook(u32 flags, const char * name, s32 fadeMsec)
{
    s32 player = flags & FLAGS_PLAYER_BITS;
    if (holding(player))
    {
        Hold & h = sHolds[player];
        h.stopWaiting = false;
        h.trackWaiting = true;
        h.trackFlags = flags;
        h.trackName = name;
        h.trackFade = fadeMsec;
        return 1;
    }
    return startTrack(flags, name, fadeMsec);
}

// Runs instead of the game's "stop a music player".
static bool (*spsndBGMOff_f_dReal)(s32 player, u32 fadeoutTime);
static bool spsndBGMOff_f_dHook(s32 player, u32 fadeoutTime)
{
    if (holding(player))
    {
        Hold & h = sHolds[player];
        h.trackWaiting = false;
        h.stopWaiting = true;
        h.stopFade = fadeoutTime;
        return true;
    }
    return spsndBGMOff_f_dReal(player, fadeoutTime);
}

// Runs instead of the game's "turn a music player back up".
static s32 (*bgmVolumeRestoreReal)(s32 player, s32 fadeMsec);
static s32 bgmVolumeRestoreHook(s32 player, s32 fadeMsec)
{
    if (player >= 0 && player < MUSIC_PLAYERS && anyHolding())
    {
        sVolumeRestoreWaiting[player] = true;
        sVolumeRestoreFade[player] = fadeMsec;
        return 1;
    }
    return bgmVolumeRestoreReal(player, fadeMsec);
}

// Runs instead of the game's "un-pause a music player".
static s32 (*bgmResumeReal)(s32 player, s32 fadeMsec);
static s32 bgmResumeHook(s32 player, s32 fadeMsec)
{
    if (player >= 0 && player < MUSIC_PLAYERS && anyHolding() && !holding(player))
    {
        sResumeWaiting[player] = true;
        sResumeFade[player] = fadeMsec;
        return 1;
    }
    if (player >= 0 && player < MUSIC_PLAYERS)
        pointDummyAtPlayer(player);
    return bgmResumeReal(player, fadeMsec);
}

// Runs instead of the game's "pause a music player": a later pause cancels a held un-pause.
static s32 (*bgmPauseReal)(s32 player, s32 fadeMsec);
static s32 bgmPauseHook(s32 player, s32 fadeMsec)
{
    if (player >= 0 && player < MUSIC_PLAYERS)
        sResumeWaiting[player] = false;
    return bgmPauseReal(player, fadeMsec);
}

void tick()
{
    // A held jingle that's over (or ran too long): do what the game asked for meanwhile
    for (s32 player = 0; player < MUSIC_PLAYERS; player++)
    {
        Hold & h = sHolds[player];
        if (!h.active)
            continue;
        if (stillPlaying(player) && (h.untilEnd || ++h.frames < HOLD_MAX_FRAMES))
            continue;
        Hold done = h;
        h.active = false;
        if (done.stopWaiting)
            spsndBGMOff_f_dReal(player, done.stopFade);
        else if (done.trackWaiting)
            startTrack(done.trackFlags, done.trackName, done.trackFade);
    }

    // Once no jingle is held, turn the other players back up
    if (anyHolding())
        return;
    for (s32 player = 0; player < MUSIC_PLAYERS; player++)
    {
        if (sVolumeRestoreWaiting[player])
        {
            sVolumeRestoreWaiting[player] = false;
            bgmVolumeRestoreReal(player, sVolumeRestoreFade[player]);
        }
        if (sResumeWaiting[player])
        {
            sResumeWaiting[player] = false;
            pointDummyAtPlayer(player);
            bgmResumeReal(player, sResumeFade[player]);
        }
    }
}

void init()
{
    spsndBGMOn_f_dReal = code_patching::hookFunction(spm::spmario_snd::spsndBGMOn_f_d, spsndBGMOn_f_dHook);
    spsndBGMOff_f_dReal = code_patching::hookFunction(spm::spmario_snd::spsndBGMOff_f_d, spsndBGMOff_f_dHook);
    bgmVolumeRestoreReal = code_patching::hookFunction(game_addresses::bgm_volume_restore, bgmVolumeRestoreHook);
    bgmResumeReal = code_patching::hookFunction(game_addresses::bgm_resume, bgmResumeHook);
    bgmPauseReal = code_patching::hookFunction(game_addresses::bgm_pause, bgmPauseHook);
    DVDConvertPathToEntrynumReal = code_patching::hookFunction(wii::dvd::DVDConvertPathToEntrynum, DVDConvertPathToEntrynumHook);
    wii::os::OSReport("[spmap] musicshuffle: ready\n");
}

}
