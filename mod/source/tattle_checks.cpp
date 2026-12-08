#include <common.h>
#include <msl/math.h>
#include <msl/string.h>
#include <evt_cmd.h>
#include <spm/camdrv.h>
#include <spm/evt_mario.h>
#include <spm/evt_msg.h>
#include <spm/evtmgr.h>
#include <spm/evtmgr_cmd.h>
#include <spm/fairy.h>
#include <spm/icondrv.h>
#include <spm/item_data.h>
#include <spm/mario.h>
#include <spm/mario_pouch.h>
#include <spm/npcdrv.h>
#include <spm/swdrv.h>
#include <wii/os.h>

#include "game_mode.h"
#include "code_patching.h"
#include "game_addresses.h"
#include "location_flags.h"
#include "mailbox.h"
#include "save_data.h"
#include "sound_effect_shuffle.h"
#include "tattle_checks.h"

namespace mod::tattle_checks {

#define TATL 220  // ITEM_ID_FAIRY_MONOSHIRI: the unused Tippi Pixl
#define TATL_NAME "ap_tatl_name"
#define TATL_DESC "ap_tatl_desc"
#define TATL_TATTLE "ap_tatl_tattle"  // the tattle Tatl shows (text in sTattleText)

#define FLEEP 226                      // Fleep's Pixl id, in his motion
#define LI_R3_FLEEP 0x386000E2         // li r3, 0xe2
#define MOT_FLEEP 0x26
#define FLEEP_STAGE_USE 30             // his motion's stage after 1 is pressed again (the flip)
#define FLEEP_STAGE_END 40             // ... and the stage that puts the Pixl away (also B's)
#define NPC_ACTIVE 0x1                 // NPCEntry flag8
#define NPC_FREEZE_ALL 0x1             // NPCWork flag

// How near Tatl an NPC has to be, in world units (in 2D, where Fleep's motion runs): across, and
// below and above its feet
#define REACH_X 32.0f
#define REACH_BELOW 24.0f
#define REACH_ABOVE 72.0f

static char sTattleText[0x440];

// Tatl's sounds: the sound archive numbers the patcher gives them (apworld/spm/sound_patch.py, TATL_SOUNDS)
#define SOUND_TATL_CALL 1377    // when she's called out (pointing starts)
#define SOUND_TATL_TATTLE 1378  // when she tattles
static bool sWasPointing = false;

// Whether this seed has tattle checks (and the seed's items are in the game).
static bool enabled()
{
    return mailbox::gMailbox.seedPlaced && (mailbox::gMailbox.seedFlags & SEED_FLAG_TATTLE_CHECKS);
}

// The kind of enemy (its position in TATTLE_CARDS) whose catch card this is, or -1.
static s32 kindOfCard(s32 card)
{
    for (s32 k = 0; k < location_flags::TATTLE_KIND_COUNT; k++)
        if (location_flags::TATTLE_CARDS[k] == card)
            return k;
    return -1;
}

static const char * (*searchGetNpcMsgReal)(spm::npcdrv::NPCEntry * npc);
static const char * searchGetNpcMsgHook(spm::npcdrv::NPCEntry * npc)
{
    const char * text = searchGetNpcMsgReal(npc);
    if (!enabled() || spm::mario_pouch::pouchGetCurPixl() != TATL)
        return text;
    s32 kind = kindOfCard(spm::npcdrv::npcTribes[npc->tribeId].catchCardItemId);
    if (kind < 0)
        return text;
    s32 flag = AP_GSWF_TATTLE_BASE + kind;
    if (!spm::swdrv::swGet(flag))
    {
        spm::swdrv::swSet(flag);
        wii::os::OSReport("[spmap] tattle: tribe %d (kind %d) tattled with Tatl\n", npc->tribeId, kind);
    }
    return text;
}

// ---- Tatl's pointer: Fleep's motion, with Tatl as the Pixl ----

// Pressing 1 with Tatl: Fleep's pointer (moved with the arrow buttons; 1 again tattles, B cancels).
// The game's entry for this Pixl is an assert.
static s32 tatlAbility(s32, s32 mode)
{
    if (game_addresses::fairy_work_by_id(TATL) == nullptr)
        return 0;  // no Tatl out to move around
    return game_addresses::fleep_ability(FLEEP, mode);
}

// Replaces "li r3, 0xe2" in Fleep's motion: the Pixl it moves around is Tatl when she's the one out.
static s32 fleepMotionPixl()
{
    return spm::mario_pouch::pouchGetCurPixl() == TATL ? TATL : FLEEP;
}

// Replaces Fleep's motion's "is Mario in 3D" test, whose yes flips him back to 2D first: with Tatl he
// stays in 3D, so enemies only reachable in 3D can be tattled too (user, 2026-12-03)
static bool fleepMotionCheck3d()
{
    return spm::mario::marioCheck3d() && spm::mario_pouch::pouchGetCurPixl() != TATL;
}

// Fleep's motion plays animations Tatl's model doesn't have (A_1, A_2): she uses her primary one
// (user 2026-11-07: until her custom model, which will have two)
static void (*fairyChangeAnimReal)(void * fairy, const char * anim);
static void fairyChangeAnimHook(void * fairy, const char * anim)
{
    auto * entry = static_cast<spm::fairy::FairyEntry *>(fairy);
    if (entry->itemId == TATL && anim != nullptr && anim[0] == 'A' && anim[1] == '_')
        anim = "S_1";
    fairyChangeAnimReal(fairy, anim);
}

EVT_BEGIN(ap_tatl_tattle_evt)
    USER_FUNC(spm::evt_mario::evt_mario_key_off, 0)
    USER_FUNC(spm::evt_msg::evt_msg_print, 0, PTR(TATL_TATTLE), 0, 0)
    USER_FUNC(spm::evt_mario::evt_mario_key_on)
    RETURN()
EVT_END()

// Her tattle's script while it runs, or -1
static s32 sTattleEvtId = -1;

/*
    Enemies stand still while Tatl's pointer is out and while her tattle is up (user, 2026-12-03). The
    mod only clears the freeze it set itself: one the game already had on stays the game's.
*/
static bool sFrozeNpcs = false;

static void freezeNpcs(bool pointing)
{
    bool tattling = sTattleEvtId >= 0 && spm::evtmgr::evtCheckID(sTattleEvtId);
    if (!tattling)
        sTattleEvtId = -1;
    bool want = pointing || tattling;
    spm::npcdrv::NPCWork * work = spm::npcdrv::npcGetWorkPtr();
    if (want && !sFrozeNpcs && !(work->flag & NPC_FREEZE_ALL))
    {
        work->flag |= NPC_FREEZE_ALL;
        sFrozeNpcs = true;
    }
    else if (!want && sFrozeNpcs)
    {
        work->flag &= ~NPC_FREEZE_ALL;
        sFrozeNpcs = false;
    }
}

/*
    Fleep's flip makes the enemies near him dizzy (npcFleeped, from the flip's only caller). Tatl's
    pointer is Fleep's motion, so tattling made the enemy dizzy too (user, 2026-12-03): not with Tatl.
*/
static void (*npcFleepedReal)(spm::npcdrv::NPCEntry * npc);
static void npcFleepedHook(spm::npcdrv::NPCEntry * npc)
{
    if (spm::mario_pouch::pouchGetCurPixl() == TATL)
        return;
    npcFleepedReal(npc);
}

// In 3D, how near Tatl an NPC has to be on screen (a guess to tune): across, and below and above its feet
#define REACH_3D_X 40.0f
#define REACH_3D_BELOW 30.0f
#define REACH_3D_ABOVE 90.0f

// Where a point in the world is on screen (Mario's camera), with y counting up like the world's. False for
// a point behind the camera: its projection lands on screen mirrored (user, 2026-12-03: a Piranha Plant
// behind the camera was tattled from beside Mario)
static bool screenPos(const wii::mtx::Vec3 & world, f32 & x, f32 & y)
{
    spm::camdrv::CamEntry * cam = spm::camdrv::camGetPtr(spm::mario::marioGetPtr()->camId);
    const wii::mtx::Mtx34 & view = cam->viewMtx;
    f32 depth = view[2][0] * world.x + view[2][1] * world.y + view[2][2] * world.z + view[2][3];
    wii::mtx::Vec3 copy = world;
    f32 z;
    spm::mario::marioGetScreenPos(&copy, &x, &y, &z);
    y = -y;
    return depth < 0.0f;  // the camera looks down its -z
}

#define NPC_BOTH_DIMENSIONS 0x80000  // NPCEntry flag8: there in 2D and 3D alike

/*
    Whether an NPC is in the dimension Mario is in: 2D enemies are only tattled in 2D and 3D ones in 3D
    (user, 2026-12-03). The game's own test for an NPC touching Mario (at 0x801c2c7c): flippedTo3d has
    to match his dimension, unless the NPC is in both.
*/
static bool inMariosDimension(const spm::npcdrv::NPCEntry * npc)
{
    if (npc->flag8 & NPC_BOTH_DIMENSIONS)
        return true;
    return (npc->flippedTo3d != 0) == spm::mario::marioCheck3d();
}

// The NPC nearest Tatl's point, within reach, or nullptr. In 3D, distances are measured on screen.
static spm::npcdrv::NPCEntry * npcAtTatl(const wii::mtx::Vec3 & at)
{
    bool in3d = spm::mario::marioCheck3d();
    f32 reachX = in3d ? REACH_3D_X : REACH_X;
    f32 reachBelow = in3d ? REACH_3D_BELOW : REACH_BELOW;
    f32 reachAbove = in3d ? REACH_3D_ABOVE : REACH_ABOVE;
    f32 atX = at.x, atY = at.y;
    if (in3d)
        screenPos(at, atX, atY);
    spm::npcdrv::NPCWork * work = spm::npcdrv::npcGetWorkPtr();
    spm::npcdrv::NPCEntry * best = nullptr;
    f32 bestDistance = 0.0f;
    for (s32 i = 0; i < work->num; i++)
    {
        spm::npcdrv::NPCEntry * npc = &work->entries[i];
        if (!(npc->flag8 & NPC_ACTIVE) || npc->master != nullptr || !inMariosDimension(npc))
            continue;
        f32 npcX = npc->position.x, npcY = npc->position.y;
        if (in3d && !screenPos(npc->position, npcX, npcY))
            continue;
        f32 dx = atX - npcX;
        f32 dy = atY - npcY;
        if (dx < -reachX || dx > reachX || dy < -reachBelow || dy > reachAbove)
            continue;
        f32 dyMiddle = dy - reachAbove / 3.0f;
        f32 distance = dx * dx + dyMiddle * dyMiddle;
        if (best == nullptr || distance < bestDistance)
        {
            best = npc;
            bestDistance = distance;
        }
    }
    return best;
}

/*
    The 3D timer stands still while Tatl's pointer or tattle is up in 3D (user, 2026-12-03): it's held at
    the value it had when she came out.
*/
static s32 sHeldFlipTimer = -1;

static void holdFlipTimer(bool hold)
{
    spm::mario_pouch::MarioPouchWork * pouch = spm::mario_pouch::pouchGetPtr();
    if (!hold || !spm::mario::marioCheck3d())
        sHeldFlipTimer = -1;
    else if (sHeldFlipTimer < 0)
        sHeldFlipTimer = pouch->flipTimer;
    else
        pouch->flipTimer = sHeldFlipTimer;
}

// ---- Her sprite ----
// RetailScorpion's pictures (icons 414-416, added by tools/wicon.py) drawn in place of the Pixl model as
// the game's world icon objects: her glow, and four wings (the left two as drawn, the right two mirrored)
// flapping flat round their hinges.
#define TATL_WING_UPPER_ICON 414    // hinge at its bottom middle
#define TATL_WING_LOWER_ICON 415    // stored upside down, hinge at its bottom middle (drawn flipped)
#define TATL_BODY_ICON 416
#define TATL_WING_UPPER_HEIGHT 68.0f
#define TATL_WING_LOWER_HEIGHT 48.0f
#define TATL_BODY_HEIGHT 100.0f
#define TATL_UPPER_HINGE_X 29.3f    // hinges from the glow's middle, in pixels (y up)
#define TATL_UPPER_HINGE_Y 13.2f
#define TATL_LOWER_HINGE_X 27.9f
#define TATL_LOWER_HINGE_Y -12.0f
#define TATL_LOWER_TILT 15.0f       // the lower wings are turned up this far from the picture, towards the sides
#define TATL_ICON_SCALE 0.3f        // her glow about Boomer's size
#define TATL_FLAP_DEGREES 25.0f     // how far the wings swing down, round their hinges
#define TATL_FLAP_FRAMES 10.0f      // six flaps a second
#define TATL_WING_ALPHA 160         // the wings are see-through (255 is solid)
#define TATL_LOWER_LAG 1.5f         // the lower wings follow a little behind, in frames
#define TATL_BODY_FORWARD 2.0f      // her glow sits just in front of the wings' hinges
#define TATL_LIFT 9.0f              // her middle, above the point the game gives her (as Boomer's)
#define TATL_BOB 2.0f               // she bobs up and down this far...
#define TATL_BOB_FRAMES 90.0f       // ...every 1.5 seconds
#define ICON_3D_SIZE 0.6f           // the game draws world icons at 60% of their pixel size (iconGX)
#define ICON_FLIP_X 0x4
#define ICON_FLIP_Y 0x8
#define ICON_OVERLAY 0x10    // drawn as a screen overlay (in front of menus): never wanted here
#define TWO_PI 6.2831853f

#define MARIO_PIXL_AXES 0x1364      // MarioWork: the three axes Pixl offsets are along (fairy_disp_callback)
#define FAIRY_DRAW_OFFSET 0xa4      // FairyEntry: the model's offset from its position, along those axes

static u32 sSpriteFrame = 0;
static u32 sTatlDrawnFrame = 0;   // the frame her model was last to be drawn (+1, so 0 is never)
static wii::mtx::Vec3 sTatlPosition;

static void (*fairyDispReal)(s32 cameraId, void * fairy);
static void fairyDispHook(s32 cameraId, void * fairy)
{
    auto * entry = static_cast<spm::fairy::FairyEntry *>(fairy);
    if (entry->itemId != TATL)
    {
        fairyDispReal(cameraId, fairy);
        return;
    }
    // Where the game draws a Pixl's model: its position, moved by its offset along Mario's axes
    auto * marioBytes = reinterpret_cast<u8 *>(spm::mario::marioGetPtr());
    const f32 * axes = reinterpret_cast<const f32 *>(marioBytes + MARIO_PIXL_AXES);
    const f32 * offset = reinterpret_cast<const f32 *>(reinterpret_cast<u8 *>(entry) + FAIRY_DRAW_OFFSET);
    sTatlPosition = entry->position;
    for (s32 a = 0; a < 3; a++)
    {
        sTatlPosition.x += axes[a * 3 + 0] * offset[a];
        sTatlPosition.y += axes[a * 3 + 1] * offset[a];
        sTatlPosition.z += axes[a * 3 + 2] * offset[a];
    }
    sTatlDrawnFrame = sSpriteFrame + 1;
}

static const char * const SPRITE_NAMES[] = {"ap_tatl_body", "ap_tatl_wing0", "ap_tatl_wing1", "ap_tatl_wing2",
                                            "ap_tatl_wing3"};

static spm::icondrv::IconEntry * spritePart(const char * name, s32 icon)
{
    spm::icondrv::IconEntry * entry = spm::icondrv::iconNameToPtr(name);
    if (entry == nullptr)
    {
        spm::icondrv::iconEntry(name, icon);
        entry = spm::icondrv::iconNameToPtr(name);
    }
    return entry;
}

static void removeSprite()
{
    for (const char * name : SPRITE_NAMES)
        if (spm::icondrv::iconNameToPtr(name) != nullptr)
            spm::icondrv::iconDelete(name);
}

// How far the wings are swung back (0 open, 1 fully back) `lag` frames ago.
static f32 flap(f32 lag)
{
    f32 t = static_cast<f32>(sSpriteFrame) - lag;
    return 0.5f - 0.5f * static_cast<f32>(msl::math::cos(TWO_PI * t / TATL_FLAP_FRAMES));
}

static void spriteTick()
{
    bool shown = sTatlDrawnFrame != 0 && sTatlDrawnFrame + 1 >= sSpriteFrame;
    sSpriteFrame++;
    if (!shown)
    {
        removeSprite();
        return;
    }
    f32 camAngle = 0.0f;
    spm::camdrv::CamEntry * cam = spm::camdrv::camGetPtr(spm::camdrv::CAM_ID_3D);
    if (cam != nullptr)
        camAngle = cam->targetAngle * TWO_PI / 360.0f;
    // the camera's right, and the way towards it, in the world (iconDisp faces icons to it)
    f32 rightX = static_cast<f32>(msl::math::cos(camAngle)), rightZ = static_cast<f32>(msl::math::sin(camAngle));
    f32 towardX = -rightZ, towardZ = rightX;
    f32 unit = ICON_3D_SIZE * TATL_ICON_SCALE;  // world units per pixel
    // Her middle: where her model would be drawn, bobbing
    f32 bob = static_cast<f32>(msl::math::sin(TWO_PI * static_cast<f32>(sSpriteFrame) / TATL_BOB_FRAMES));
    f32 middleY = sTatlPosition.y + TATL_LIFT + TATL_BOB * bob;
    for (s32 i = 0; i < 4; i++)
    {
        bool lower = i >= 2, right = (i & 1) != 0;
        spm::icondrv::IconEntry * wing = spritePart(SPRITE_NAMES[1 + i],
                                                    lower ? TATL_WING_LOWER_ICON : TATL_WING_UPPER_ICON);
        if (wing == nullptr)
            continue;
        f32 across = (lower ? TATL_LOWER_HINGE_X : TATL_UPPER_HINGE_X) * unit * (right ? 1.0f : -1.0f);
        f32 up = (lower ? TATL_LOWER_HINGE_Y : TATL_UPPER_HINGE_Y) * unit;
        // (the lower wing's picture is stored upside down: flipped, it hangs down from its hinge)
        wing->position.x = sTatlPosition.x + rightX * across;
        wing->position.y = middleY + up;
        wing->position.z = sTatlPosition.z + rightZ * across;
        wing->scale = TATL_ICON_SCALE;
        wing->flags = (wing->flags & ~(ICON_FLIP_X | ICON_FLIP_Y | ICON_OVERLAY)) | (right ? ICON_FLIP_X : 0) |
                      (lower ? ICON_FLIP_Y : 0);
        // Flat flaps: turned round the hinge in the picture's plane, all four the same way (down). The game
        // mirrors a picture after turning it, so the lower wings (flipped upside down) turn the other way round.
        wing->rotation.y = 0.0f;
        f32 angle = TATL_FLAP_DEGREES * flap(lower ? TATL_LOWER_LAG : 0.0f);
        wing->rotation.z = lower ? TATL_LOWER_TILT - angle : angle;
        wing->alpha = TATL_WING_ALPHA;  // (iconMain sets the drawn colour's alpha from this each frame)
    }
    // her glow made after the wings, so it's drawn over them
    spm::icondrv::IconEntry * body = spritePart(SPRITE_NAMES[0], TATL_BODY_ICON);
    if (body != nullptr)
    {
        body->position.x = sTatlPosition.x + towardX * TATL_BODY_FORWARD;
        body->position.y = middleY - TATL_BODY_HEIGHT * unit / 2;
        body->position.z = sTatlPosition.z + towardZ * TATL_BODY_FORWARD;
        body->scale = TATL_ICON_SCALE;
        body->flags &= ~ICON_OVERLAY;
    }
}

#define FLEEP_DRAW_SOUND "SFX_F_MEKURI_DRAW1"  // Fleep's line draw, as her pointer starts

bool mutesSound(const char * name)
{
    return msl::string::strcmp(name, FLEEP_DRAW_SOUND) == 0 && spm::mario_pouch::pouchGetCurPixl() == TATL;
}

void tick()
{
    spriteTick();
    spm::mario::MarioWork * mario = spm::mario::marioGetPtr();
    bool pointing = mario->motionId == MOT_FLEEP && spm::mario_pouch::pouchGetCurPixl() == TATL;
    if (pointing && !sWasPointing)
        sound_effect_shuffle::playArchiveSound(SOUND_TATL_CALL);
    sWasPointing = pointing;
    freezeNpcs(pointing);
    holdFlipTimer(sFrozeNpcs);
    if (!pointing || mario->subMotionId != FLEEP_STAGE_USE)
        return;
    mario->subMotionId = FLEEP_STAGE_END;  // no flip: straight to putting her away
    auto * tatl = static_cast<spm::fairy::FairyEntry *>(game_addresses::fairy_work_by_id(TATL));
    if (tatl == nullptr)
        return;
    spm::npcdrv::NPCEntry * npc = npcAtTatl(tatl->position);
    if (npc == nullptr)
    {
        wii::os::OSReport("[spmap] tattle: nothing at Tatl (%d %d)\n", static_cast<s32>(tatl->position.x),
                          static_cast<s32>(tatl->position.y));
        return;
    }
    // Her text: Tippi's tattle (which also sends the check, above), without its search-window tag
    const char * text = game_addresses::searchGetNpcMsg(npc);
    if (text == nullptr)
        return;
    const char * tag = "<gsearch>\n";
    u32 tagLength = msl::string::strlen(tag);
    if (msl::string::strncmp(text, tag, tagLength) == 0)
        text += tagLength;
    msl::string::strncpy(sTattleText, text, sizeof(sTattleText) - 1);
    sTattleText[sizeof(sTattleText) - 1] = '\0';
    sTattleEvtId = spm::evtmgr::evtEntry(ap_tatl_tattle_evt, 0, 0)->id;
    sound_effect_shuffle::playArchiveSound(SOUND_TATL_TATTLE);
    wii::os::OSReport("[spmap] tattle: Tatl tattled %s (tribe %d)\n", npc->name, npc->tribeId);
}

void init()
{
    spm::item_data::ItemData & tatl = spm::item_data::itemDataTable[TATL];
    game_mode::set(&tatl.nameMsg, static_cast<const char *>(TATL_NAME));
    game_mode::set(&tatl.descMsg, static_cast<const char *>(TATL_DESC));
    for (auto * entry = game_addresses::pixl_ability_table; entry->pixl != 0; entry++)
        if (entry->pixl == TATL)
            game_mode::set(&entry->use, &tatlAbility);
    searchGetNpcMsgReal = game_mode::hook(game_addresses::searchGetNpcMsg, searchGetNpcMsgHook);
    fairyChangeAnimReal = game_mode::hook(game_addresses::fairy_change_anim, fairyChangeAnimHook);
    fairyDispReal = game_mode::hook(game_addresses::fairy_disp_callback, fairyDispHook);
    npcFleepedReal = game_mode::hook(spm::npcdrv::npcFleeped, npcFleepedHook);
    if (*game_addresses::fleep_motion_check_3d >> 26 == 18)  // a "bl"
        game_mode::writeBranch(game_addresses::fleep_motion_check_3d, reinterpret_cast<void *>(fleepMotionCheck3d), true);
    else
        wii::os::OSReport("[spmap] tattle: Fleep's 3D test isn't what was expected (%08x)\n",
                          *game_addresses::fleep_motion_check_3d);
    u32 * loads[] = {game_addresses::fleep_motion_pixl_id_load, game_addresses::fleep_end_pixl_id_load};
    for (u32 * at : loads)
    {
        if (*at != LI_R3_FLEEP)
        {
            wii::os::OSReport("[spmap] tattle: Fleep's motion isn't what was expected (%08x)\n", *at);
            continue;
        }
        game_mode::writeBranch(at, reinterpret_cast<void *>(fleepMotionPixl), true);
    }
    wii::os::OSReport("[spmap] tattle: Tatl set up\n");
}

const char * message(const char * msgName)
{
    if (msl::string::strcmp(msgName, TATL_NAME) == 0)
        return "Tatl";
    if (msl::string::strcmp(msgName, TATL_DESC) == 0)
        return "Press <icon PAD_1 0.67 0 2 2> and move Tatl with the arrow buttons.\n"
               "Press <icon PAD_1 0.67 0 2 2> again over an enemy to learn about it.";
    if (msl::string::strcmp(msgName, TATL_TATTLE) == 0)
        return sTattleText;
    return nullptr;
}

}
