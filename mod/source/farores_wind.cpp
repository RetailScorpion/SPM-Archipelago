#include <common.h>
#include <evt_cmd.h>
#include <msl/math.h>
#include <msl/string.h>
#include <spm/camdrv.h>
#include <spm/evt_msg.h>
#include <spm/evtmgr.h>
#include <spm/evtmgr_cmd.h>
#include <spm/hitdrv.h>
#include <spm/icondrv.h>
#include <spm/item_data.h>
#include <spm/item_event_data.h>
#include <spm/mario.h>
#include <spm/mario_pouch.h>
#include <spm/pausewin.h>
#include <spm/seqdrv.h>
#include <spm/spmario.h>
#include <spm/spmario_snd.h>
#include <wii/mtx.h>
#include <wii/os.h>

#include "farores_wind.h"
#include "game_addresses.h"
#include "game_mode.h"
#include "key_item_storage.h"
#include "save_data.h"

namespace mod::farores_wind {

#define FARORE_ICON 411  // its own picture (RetailScorpion's), added by the patcher (tools/wicon.py)
#define WARP_COST 25

#define NAME_MSG "ap_farore_name"
#define DESC_MSG "ap_farore_desc"
#define ASK_MSG "ap_farore_ask"
#define OPTIONS_MSG "ap_farore_options"
#define COINS_MSG "ap_farore_coins"
#define HERE_MSG "ap_farore_here"
#define NOW_MSG "ap_farore_now"
#define SET_MSG "ap_farore_set"
#define SET_ASK_MSG "ap_farore_set_ask"
#define SET_OPTIONS_MSG "ap_farore_set_options"
#define DISPELLED_MSG "ap_farore_dispelled"

// The pause menu's "can use the Return Pipe" flags (PausewinWork 0x39 and 0x3a, as the Return Pipe's
// menu check at 0x801883e0 reads them), and the motions it can't be used in (0x1f-0x21)
#define PAUSE_CAN_USE_HERE 0x39
#define PAUSE_CAN_USE_NOW 0x3a
#define BLOCKED_MOTION_FIRST 0x1f
#define BLOCKED_MOTION_LAST 0x21

// Arriving, as in Ocarina of Time: Mario appears a little over the point, rises, and falls back onto it. His
// height is set every frame (so the map's entrance can't move him) until he's back down. If something solid
// is over the point, he's just held on it for ARRIVE_FRAMES.
#define ARRIVE_FRAMES 30
#define HOP_START 15.0f    // appears this far over the point...
#define HOP_SPEED 4.0f     // ...going up this fast (units a frame)...
#define HOP_GRAVITY 0.2f   // ...slowing by this much each frame: up to about 55 over the point, ~43 frames in all
#define HOP_TOP (HOP_START + HOP_SPEED * HOP_SPEED / (2 * HOP_GRAVITY))

// What the menu chose, for the use script
#define MODE_NONE 0
#define MODE_SET 1
#define MODE_RETURN 2
static s32 sMode = MODE_NONE;

// A return under way: the map change hasn't started yet, or the new map's first frames
static bool sReturning = false;
static bool sMapChangeSeen = false;
static s32 sArriveFrames = 0;
static bool sHop = false;
static f32 sHopY = 0.0f;
static f32 sHopSpeed = 0.0f;

// ---- The warp point, in the save ----

static bool pointSet()
{
    return save_data::getGswByte(AP_GSW_FARORE) != 0;
}

static void pointMap(char * out)
{
    for (s32 i = 0; i < FARORE_MAP_LENGTH; i++)
        out[i] = static_cast<char>(save_data::getGswByte(AP_GSW_FARORE_MAP + i));
    out[FARORE_MAP_LENGTH] = '\0';
}

static f32 pointCoord(s32 axis)
{
    s32 at = AP_GSW_FARORE_POS + axis * 4;
    u32 bits = (static_cast<u32>(save_data::getGswU16(at)) << 16) | save_data::getGswU16(at + 2);
    f32 value;
    msl::string::memcpy(&value, &bits, sizeof(value));
    return value;
}

static void setPointCoord(s32 axis, f32 value)
{
    u32 bits;
    msl::string::memcpy(&bits, &value, sizeof(bits));
    s32 at = AP_GSW_FARORE_POS + axis * 4;
    save_data::setGswU16(at, static_cast<u16>(bits >> 16));
    save_data::setGswU16(at + 2, static_cast<u16>(bits));
}

// Whether the map's name fits in the save's 8 bytes (every game map's does).
static bool mapNameFits()
{
    return msl::string::strlen(spm::spmario::gp->mapName) <= FARORE_MAP_LENGTH;
}

static void setPoint()
{
    const char * map = spm::spmario::gp->mapName;
    s32 length = msl::string::strlen(map);
    for (s32 i = 0; i < FARORE_MAP_LENGTH; i++)
        save_data::setGswByte(AP_GSW_FARORE_MAP + i, i < length ? static_cast<u8>(map[i]) : 0);
    wii::mtx::Vec3 & at = spm::mario::marioGetPtr()->position;
    setPointCoord(0, at.x);
    setPointCoord(1, at.y);
    setPointCoord(2, at.z);
    save_data::setGswByte(AP_GSW_FARORE, 1);
    wii::os::OSReport("[spmap] farore: warp point set in %s at %d %d %d\n", map, static_cast<s32>(at.x),
                      static_cast<s32>(at.y), static_cast<s32>(at.z));
}

// ---- The Key Items menu ----

// Where it can't be used now, as the Return Pipe: 1 not here, 2 not now, 0 it can.
static s32 blockedReason()
{
    const u8 * pause = reinterpret_cast<const u8 *>(spm::pausewin::pausewin_wp);
    if (pause[PAUSE_CAN_USE_HERE] == 0 || !mapNameFits())
        return 1;
    u16 motion = spm::mario::marioGetPtr()->motionId;
    if (pause[PAUSE_CAN_USE_NOW] == 0 || (motion >= BLOCKED_MOTION_FIRST && motion <= BLOCKED_MOTION_LAST))
        return 2;
    return 0;
}

// ap_farore_state(&state): 0 can't be used here, 3 not now, 1 no warp point, 2 a warp point is set.
static EVT_DEFINE_USER_FUNC(ap_farore_state)
{
    (void) isFirstCall;
    s32 blocked = blockedReason();
    s32 state = blocked == 1 ? 0 : blocked == 2 ? 3 : pointSet() ? 2 : 1;
    spm::evtmgr_cmd::evtSetValue(evt, evt->pCurData[0], state);
    return 2;
}
static constexpr s32 ap_farore_state_parameter_count = 1;

// ap_farore_choose(mode): closes the menu to use Farore's Wind (MODE_SET or MODE_RETURN).
static EVT_DEFINE_USER_FUNC(ap_farore_choose)
{
    (void) isFirstCall;
    sMode = spm::evtmgr_cmd::evtGetValue(evt, evt->pCurData[0]);
    spm::pausewin::pausewin_pluswinWp->selectedItemId = FARORE_KEY_ITEM;
    return 2;
}
static constexpr s32 ap_farore_choose_parameter_count = 1;

// ap_farore_can_pay(&canPay): whether Mario has the coins to warp.
static EVT_DEFINE_USER_FUNC(ap_farore_can_pay)
{
    (void) isFirstCall;
    spm::evtmgr_cmd::evtSetValue(evt, evt->pCurData[0], spm::mario_pouch::pouchGetCoin() >= WARP_COST);
    return 2;
}
static constexpr s32 ap_farore_can_pay_parameter_count = 1;

// ap_farore_dispel(): forgets the warp point.
static EVT_DEFINE_USER_FUNC(ap_farore_dispel)
{
    (void) evt;
    (void) isFirstCall;
    save_data::setGswByte(AP_GSW_FARORE, 0);
    wii::os::OSReport("[spmap] farore: warp point dispelled\n");
    return 2;
}
static constexpr s32 ap_farore_dispel_parameter_count = 0;

// Runs in the Key Items menu when A is pressed on Farore's Wind (as the Return Pipe's and the Floro
// Sprout's menu scripts do, its prompts are shown in the menu).
EVT_BEGIN(ap_farore_menu)
    USER_FUNC(ap_farore_state, LW(0))
    SWITCH(LW(0))
        CASE_EQUAL(0)
            USER_FUNC(spm::evt_msg::evt_msg_print, 0, PTR(HERE_MSG), 0, 0)
        CASE_EQUAL(3)
            USER_FUNC(spm::evt_msg::evt_msg_print, 0, PTR(NOW_MSG), 0, 0)
        CASE_EQUAL(1)
            USER_FUNC(spm::evt_msg::evt_msg_print, 0, PTR(SET_ASK_MSG), 0, 0)
            USER_FUNC(spm::evt_msg::evt_msg_select, 0, PTR(SET_OPTIONS_MSG))
            USER_FUNC(spm::evt_msg::evt_msg_continue)
            IF_EQUAL(LW(0), 0)
                USER_FUNC(ap_farore_choose, MODE_SET)
            END_IF()
        CASE_EQUAL(2)
            USER_FUNC(spm::evt_msg::evt_msg_print, 0, PTR(ASK_MSG), 0, 0)
            USER_FUNC(spm::evt_msg::evt_msg_select, 0, PTR(OPTIONS_MSG))
            USER_FUNC(spm::evt_msg::evt_msg_continue)
            SWITCH(LW(0))
                CASE_EQUAL(0)
                    USER_FUNC(ap_farore_can_pay, LW(1))
                    IF_EQUAL(LW(1), 0)
                        USER_FUNC(spm::evt_msg::evt_msg_print, 0, PTR(COINS_MSG), 0, 0)
                    ELSE()
                        USER_FUNC(ap_farore_choose, MODE_RETURN)
                    END_IF()
                CASE_EQUAL(1)
                    USER_FUNC(ap_farore_dispel)
                    USER_FUNC(spm::evt_msg::evt_msg_print, 0, PTR(DISPELLED_MSG), 0, 0)
            END_SWITCH()
    END_SWITCH()
    RETURN()
EVT_END()

// Runs instead of pluswinKeyItemMain's "bl pouchGetPtr" after A is pressed on a key item: with
// Farore's Wind selected, starts its menu script (the game then does nothing more for this item).
static spm::mario_pouch::MarioPouchWork * keyItemUseGetPouch()
{
    spm::mario_pouch::MarioPouchWork * pouch = spm::mario_pouch::pouchGetPtr();
    spm::pausewin::PluswinWork * menu = spm::pausewin::pausewin_pluswinWp;
    s32 slot = menu->submenuSelectedButton;
    if (slot < 0 || slot >= POUCH_KEY_ITEM_MAX || pouch->keyItem[slot] != FARORE_KEY_ITEM)
        return pouch;
    spm::spmario_snd::spsndSFXOn("SFX_SYS_MENU_DESIDE1");
    sMode = MODE_NONE;
    spm::evtmgr::EvtEntry * script = spm::evtmgr::evtEntryType(ap_farore_menu, 0, 0, 0);
    menu->keyItemEvt = script;
    menu->keyItemEvtId = script->id;
    return pouch;
}

// ---- Using it, once the menu has closed ----

// ap_farore_mode(&mode): what the menu chose.
static EVT_DEFINE_USER_FUNC(ap_farore_mode)
{
    (void) isFirstCall;
    spm::evtmgr_cmd::evtSetValue(evt, evt->pCurData[0], sMode);
    return 2;
}
static constexpr s32 ap_farore_mode_parameter_count = 1;

// ap_farore_set(): sets the warp point where Mario stands.
static EVT_DEFINE_USER_FUNC(ap_farore_set)
{
    (void) evt;
    (void) isFirstCall;
    setPoint();
    sMode = MODE_NONE;
    return 2;
}
static constexpr s32 ap_farore_set_parameter_count = 0;

// ap_farore_pay(): takes the warp's coins (as Mario starts spinning, so the counter goes down in view).
static EVT_DEFINE_USER_FUNC(ap_farore_pay)
{
    (void) evt;
    (void) isFirstCall;
    spm::mario_pouch::pouchSetCoin(spm::mario_pouch::pouchGetCoin() - WARP_COST);
    return 2;
}
static constexpr s32 ap_farore_pay_parameter_count = 0;

// ap_farore_return(): changes map to the warp point; tick() puts Mario there.
static EVT_DEFINE_USER_FUNC(ap_farore_return)
{
    (void) evt;
    (void) isFirstCall;
    sMode = MODE_NONE;
    static char map[FARORE_MAP_LENGTH + 1];
    pointMap(map);
    sReturning = true;
    sMapChangeSeen = false;
    sArriveFrames = 0;
    wii::os::OSReport("[spmap] farore: returning to %s\n", map);
    spm::seqdrv::seqSetSeq(spm::seqdrv::SEQ_MAPCHANGE, map, nullptr);
    return 2;
}
static constexpr s32 ap_farore_return_parameter_count = 0;

// The Return Pipe's spin before it warps, copied from its use script at init (it calls game functions
// that have no names): the spin-up loop, then the freeze, then RETURN
#define SPIN_START 0x124
#define SPIN_END 0x204
#define FREEZE_START 0x2b8
#define FREEZE_END 0x344
#define SPIN_WORDS ((SPIN_END - SPIN_START + FREEZE_END - FREEZE_START) / 4 + 2)
static s32 sSpinScript[SPIN_WORDS];

static void copySpinScript()
{
    const u8 * from = reinterpret_cast<const u8 *>(game_addresses::return_pipe_use_script);
    u8 * to = reinterpret_cast<u8 *>(sSpinScript);
    msl::string::memcpy(to, from + SPIN_START, SPIN_END - SPIN_START);
    to += SPIN_END - SPIN_START;
    msl::string::memcpy(to, from + FREEZE_START, FREEZE_END - FREEZE_START);
    sSpinScript[SPIN_WORDS - 2] = 0x2;  // RETURN()
    sSpinScript[SPIN_WORDS - 1] = 0x1;  // end
}

EVT_BEGIN(ap_farore_use)
    // Mario holds it up, as with every item (LW(5) is the item, set by the pause menu)
    SET(LW(0), 1)
    RUN_CHILD_EVT(PTR(game_addresses::item_hold_up_script))
    USER_FUNC(ap_farore_mode, LW(0))
    IF_EQUAL(LW(0), MODE_SET)
        USER_FUNC(ap_farore_set)
        USER_FUNC(spm::evt_msg::evt_msg_print, 0, PTR(SET_MSG), 0, 0)
    END_IF()
    IF_EQUAL(LW(0), MODE_RETURN)
        // spins like the Return Pipe, then warps
        USER_FUNC(ap_farore_pay)
        RUN_CHILD_EVT(PTR(sSpinScript))
        USER_FUNC(ap_farore_return)
    END_IF()
    RETURN()
EVT_END()

// The pause menu's item use: Farore's Wind's script, the game's for everything else.
static spm::evtmgr::EvtScriptCode * (*getItemUseEvtReal)(s32 itemId);
static spm::evtmgr::EvtScriptCode * getItemUseEvtHook(s32 itemId)
{
    if (itemId == FARORE_KEY_ITEM)
        return const_cast<spm::evtmgr::EvtScriptCode *>(ap_farore_use);
    return getItemUseEvtReal(itemId);
}

// ---- Arriving ----

// ---- The warp point's marker ----
// Two glows (RetailScorpion's pictures, icons 412 and 413, added by tools/wicon.py) drawn over each other
// above the point whenever Mario is in its room, as the game's world icon objects (as items lying
// about use): both pulse together, and turn slowly opposite ways.
#define MARKER_RAYS_ICON 412
#define MARKER_STAR_ICON 413
#define ICON_3D_SIZE 0.6f           // the game draws world icons at 60% of their pixel size (iconGX)
#define MARKER_ICON_SIZE 100.0f      // the pictures' size in pixels (icons are drawn up from their bottom middle)
#define MARKER_SCALE 0.24f           // so about 14 units across (100 x 0.6 x 0.24)
#define MARKER_HEIGHT 50.0f          // its middle, above the point (over Mario's head)
#define MARKER_PULSE 0.06f           // grows and shrinks by 6%...
#define MARKER_PULSE_FRAMES 150.0f   // ...every 2.5 seconds
#define MARKER_TURN_FRAMES 900.0f    // a full turn every 15 seconds
#define TWO_PI 6.2831853f

static u32 sMarkerFrame = 0;

static bool markerShown()
{
    if (!pointSet() || spm::seqdrv::seqGetSeq() != spm::seqdrv::SEQ_GAME)
        return false;
    char map[FARORE_MAP_LENGTH + 1];
    pointMap(map);
    return msl::string::strcmp(spm::spmario::gp->mapName, map) == 0;
}

// One glow: the game's world icon object `name` (made the first time), placed and turned this frame.
static void placeGlow(const char * name, s32 icon, f32 scale, f32 degrees)
{
    spm::icondrv::IconEntry * entry = spm::icondrv::iconNameToPtr(name);
    if (entry == nullptr)
    {
        spm::icondrv::iconEntry(name, icon);
        entry = spm::icondrv::iconNameToPtr(name);
        if (entry == nullptr)
            return;
    }
    // The game turns an icon round its bottom middle, so that point is moved round the marker's middle the
    // opposite way: half the picture's height, turned by the icon's angle, across the camera's view (its
    // right is the world's x turned by minus the camera's angle, as iconDisp faces icons to it)
    f32 half = MARKER_ICON_SIZE * ICON_3D_SIZE * scale / 2;
    f32 turn = degrees * TWO_PI / 360.0f;
    f32 across = half * static_cast<f32>(msl::math::sin(turn));
    f32 camAngle = 0.0f;
    spm::camdrv::CamEntry * cam = spm::camdrv::camGetPtr(spm::camdrv::CAM_ID_3D);
    if (cam != nullptr)
        camAngle = cam->targetAngle * TWO_PI / 360.0f;
    entry->position.x = pointCoord(0) + across * static_cast<f32>(msl::math::cos(camAngle));
    entry->position.y = pointCoord(1) + MARKER_HEIGHT - half * static_cast<f32>(msl::math::cos(turn));
    entry->position.z = pointCoord(2) + across * static_cast<f32>(msl::math::sin(camAngle));
    entry->scale = scale;
    entry->rotation.z = degrees;
}

static void removeGlow(const char * name)
{
    if (spm::icondrv::iconNameToPtr(name) != nullptr)
        spm::icondrv::iconDelete(name);
}

#define MARKER_RAYS_NAME "ap_farore_rays"
#define MARKER_STAR_NAME "ap_farore_star"

static void markerTick()
{
    if (!markerShown())
    {
        removeGlow(MARKER_RAYS_NAME);
        removeGlow(MARKER_STAR_NAME);
        return;
    }
    sMarkerFrame++;
    f32 t = static_cast<f32>(sMarkerFrame);
    f32 scale = MARKER_SCALE * (1.0f + MARKER_PULSE * static_cast<f32>(msl::math::sin(TWO_PI * t / MARKER_PULSE_FRAMES)));
    f32 degrees = 360.0f * t / MARKER_TURN_FRAMES;
    placeGlow(MARKER_RAYS_NAME, MARKER_RAYS_ICON, scale, degrees);
    placeGlow(MARKER_STAR_NAME, MARKER_STAR_ICON, scale, -degrees);
}

// Whether Mario can hop over the point: nothing solid (a floor he'd land on, a ceiling) between the hop's
// top and the point's floor.
static bool canHop()
{
    f32 x = pointCoord(0), y = pointCoord(1), z = pointCoord(2);
    f32 top = y + HOP_TOP;
    f32 hitX, hitY, hitZ, normalX, normalY, normalZ;
    f32 distance = HOP_TOP - 1.0f;  // stops just short of the point's own floor
    if (spm::hitdrv::hitCheckFilter(x, top, z, 0.0f, -1.0f, 0.0f, game_addresses::mario_hit_filter, &hitX, &hitY,
                                    &hitZ, &distance, &normalX, &normalY, &normalZ))
    {
        wii::os::OSReport("[spmap] farore: something at %d over the point, no hop\n", static_cast<s32>(hitY));
        return false;
    }
    return true;
}

// The map change has started (tick only runs while playing, so it never sees the map change itself)
void onMapChange()
{
    if (sReturning)
        sMapChangeSeen = true;
}

void tick()
{
    markerTick();
    if (!sReturning)
        return;
    if (!sMapChangeSeen || spm::seqdrv::seqGetSeq() != spm::seqdrv::SEQ_GAME)
        return;
    char map[FARORE_MAP_LENGTH + 1];
    pointMap(map);
    if (msl::string::strcmp(spm::spmario::gp->mapName, map) != 0)
    {
        sReturning = false;  // another map (a file loaded, a warp): not the return any more
        return;
    }
    if (sArriveFrames == 0)
    {
        sHop = canHop();
        sHopY = HOP_START;
        sHopSpeed = HOP_SPEED;
    }
    ++sArriveFrames;
    wii::mtx::Vec3 & at = spm::mario::marioGetPtr()->position;
    at.x = pointCoord(0);
    at.z = pointCoord(2);
    bool done;
    if (sHop)
    {
        sHopY += sHopSpeed;
        sHopSpeed -= HOP_GRAVITY;
        done = sHopY <= 0.0f;
        at.y = pointCoord(1) + (done ? 0.0f : sHopY);
    }
    else
    {
        at.y = pointCoord(1);
        done = sArriveFrames >= ARRIVE_FRAMES;
    }
    if (done)
    {
        sReturning = false;
        wii::os::OSReport("[spmap] farore: arrived at the warp point\n");
    }
}

// ---- Giving it ----

void give()
{
    u16 * slots = spm::mario_pouch::pouchGetPtr()->keyItem;
    for (s32 i = 0; i < POUCH_KEY_ITEM_MAX; i++)
    {
        if (slots[i] == FARORE_KEY_ITEM)
            return;
    }
    for (s32 i = 0; i < POUCH_KEY_ITEM_MAX; i++)
    {
        if (slots[i] != 0)
            continue;
        slots[i] = FARORE_KEY_ITEM;
        key_item_storage::orderKeyItems();
        wii::os::OSReport("[spmap] farore: Farore's Wind added to key items\n");
        return;
    }
    key_item_storage::store(FARORE_KEY_ITEM);
}

const char * message(const char * msgName)
{
    if (msl::string::strncmp(msgName, "ap_farore_", 10) != 0)
        return nullptr;
    if (msl::string::strcmp(msgName, NAME_MSG) == 0)
        return "Farore's Wind";
    if (msl::string::strcmp(msgName, DESC_MSG) == 0)
        return "Sets a warp point where you stand.\nWarping back to it costs 25 coins.";
    if (msl::string::strcmp(msgName, ASK_MSG) == 0)
        return "<system>\nThere is a warp point set.\nWarping to it costs 25 coins.\n<o>";
    if (msl::string::strcmp(msgName, OPTIONS_MSG) == 0)
        return "<select 0 2 380 40>\nReturn to the Warp Point\nDispel the Warp Point\nExit";
    if (msl::string::strcmp(msgName, COINS_MSG) == 0)
        return "<system>\nYou need 25 coins to warp!\n<k>";
    if (msl::string::strcmp(msgName, HERE_MSG) == 0)
        return "<system>\nYou can't use Farore's Wind\nhere!\n<k>";
    if (msl::string::strcmp(msgName, NOW_MSG) == 0)
        return "<system>\nYou can't use Farore's Wind\nnow!\n<k>";
    if (msl::string::strcmp(msgName, SET_ASK_MSG) == 0)
        return "<system>\nDo you want to set a warp\npoint here?\n<o>";
    if (msl::string::strcmp(msgName, SET_OPTIONS_MSG) == 0)
        return "<select 0 1 300 40>\nSet a Warp Point\nCancel";
    if (msl::string::strcmp(msgName, SET_MSG) == 0)
        return "<system>\nA warp point was set here!\n<k>";
    if (msl::string::strcmp(msgName, DISPELLED_MSG) == 0)
        return "<system>\nThe warp point was dispelled.\n<k>";
    return nullptr;
}

void init()
{
    spm::item_data::ItemData & item = spm::item_data::itemDataTable[FARORE_KEY_ITEM];
    game_mode::set(&item.nameMsg, static_cast<const char *>(NAME_MSG));
    game_mode::set(&item.descMsg, static_cast<const char *>(DESC_MSG));
    game_mode::writeHalf(&item.iconId, FARORE_ICON);
    copySpinScript();
    getItemUseEvtReal = game_mode::hook(game_addresses::item_use_evt, getItemUseEvtHook);
    if (*game_addresses::key_item_use_get_pouch >> 26 == 18)  // a "bl"
        game_mode::writeBranch(game_addresses::key_item_use_get_pouch, reinterpret_cast<void *>(keyItemUseGetPouch),
                               true);
    wii::os::OSReport("[spmap] farore: Farore's Wind set up\n");
}

}
