#include <common.h>
#include <spm/camdrv.h>
#include <spm/dispdrv.h>
#include <spm/gxsub.h>
#include <spm/mario.h>
#include <spm/npcdrv.h>
#include <spm/seqdrv.h>
#include <wii/gx.h>
#include <wii/mtx.h>

#include "boss_health_bars.h"
#include "options_menu.h"

namespace mod::boss_health_bars {

using spm::npcdrv::NPCEntry;

#define NPC_ACTIVE 0x1             // NPCEntry flag8
#define NPC_HIDDEN 0x20000         // NPCEntry flag46C: hidden (and frozen)
#define NPC_OTHER_PANE 0x40000     // NPCEntry flag46C: on the other side of a flip from Mario
#define PARKED_BELOW (-500.0f)     // scenes park NPCs at y -1000 to hide them

#define BAR_WIDTH 48.0f
#define BAR_HEIGHT 5.0f
#define BORDER 1.5f
#define ABOVE_HEAD 10.0f           // gap between the boss's top and the bar
#define MAX_HEIGHT 160.0f          // a taller boss's bar goes this high (Big Blooper's height is 450)

// The bosses and mini-bosses (spm-headers' NPCTribeId names; projectiles, clones and parts left out)
static const s32 sBossTribes[] = {
    270, 271, 272, 273,       // O'Chunks: 1-3, 5-2, 5-4, 8
    280, 282, 284,            // Mimi: 2-4, 6, 8
    286, 289, 292,            // Dimentio: 3, 5, 8
    295, 296, 300,            // Mr. L, Brobot, Brobot L-type
    305, 309,                 // Count Bleck, Super Dimentio
    313, 314,                 // Fracktail, Wracktail
    315, 316,                 // Bowser: 3-1, 7
    317, 318, 319,            // Big Blooper, Francis, King Croacus
    324, 325, 326,            // Underchomp's heads
    327,                      // Bonechill
    330, 331, 332, 333,       // the Pits' Shadoo fights: Dark Mario, Luigi, Peach, Bowser
    499, 500, 501,            // Underchomp's heads (second set)
};

static const wii::gx::GXColor BORDER_COLOUR = {0, 0, 0, 220};
static const wii::gx::GXColor HEALTH_COLOUR = {40, 220, 60, 255};
static const wii::gx::GXColor DAMAGE_COLOUR = {220, 30, 30, 255};

static bool isBoss(const NPCEntry & npc)
{
    for (s32 tribe : sBossTribes)
    {
        if (npc.tribeId == tribe)
            return true;
    }
    return false;
}

// Whether this NPC gets a bar now.
static bool showBar(const NPCEntry & npc)
{
    return (npc.flag8 & NPC_ACTIVE) && isBoss(npc) && npc.maxHp > 1 && npc.hp > 0 &&
           !(npc.flag46C & (NPC_HIDDEN | NPC_OTHER_PANE)) && npc.position.y > PARKED_BELOW;
}

// A quad `width` x `height` centred at `centre`, facing the camera (`facing`: the camera's rotation
// undone, so the quad's x runs along the screen's x).
static void quad(wii::mtx::Mtx34 facing, const wii::mtx::Vec3 & centre, f32 width, f32 height,
                 const wii::gx::GXColor & colour)
{
    wii::mtx::Mtx34 m;
    for (s32 r = 0; r < 3; r++)
    {
        for (s32 c = 0; c < 3; c++)
            m[r][c] = facing[r][c];
    }
    m[0][3] = centre.x;
    m[1][3] = centre.y;
    m[2][3] = centre.z;
    spm::gxsub::gxsubDrawQuadMtx(m, width, height, &colour);
}

static void draw(s32 cameraId, void * param)
{
    (void) param;
    spm::camdrv::CamEntry * cam = spm::camdrv::camGetPtr(cameraId);
    if (cam == nullptr)
        return;
    spm::gxsub::gxsubInit_Cam(cam);

    // The view's rotation turned round (its transpose), so the bars face the camera, flipped or not
    wii::mtx::Mtx34 facing;
    for (s32 r = 0; r < 3; r++)
    {
        for (s32 c = 0; c < 3; c++)
            facing[r][c] = cam->viewMtx[c][r];
        facing[r][3] = 0.0f;
    }
    // The screen's x direction in the world (the first column of `facing`)
    f32 rightX = facing[0][0], rightY = facing[1][0], rightZ = facing[2][0];

    spm::npcdrv::NPCWork * work = spm::npcdrv::npcGetWorkPtr();
    for (s32 i = 0; i < work->num; i++)
    {
        NPCEntry & npc = work->entries[i];
        if (!showBar(npc))
            continue;
        f32 height = npc.tribeField0xE;
        if (height > MAX_HEIGHT)
            height = MAX_HEIGHT;
        wii::mtx::Vec3 centre = {npc.position.x, npc.position.y + height + ABOVE_HEAD + BAR_HEIGHT / 2,
                                 npc.position.z};
        f32 health = static_cast<f32>(npc.hp) / static_cast<f32>(npc.maxHp);
        if (health > 1.0f)
            health = 1.0f;

        quad(facing, centre, BAR_WIDTH + 2 * BORDER, BAR_HEIGHT + 2 * BORDER, BORDER_COLOUR);
        quad(facing, centre, BAR_WIDTH, BAR_HEIGHT, DAMAGE_COLOUR);
        // The green part: from the left end, `health` of the way along
        f32 width = BAR_WIDTH * health;
        f32 shift = (width - BAR_WIDTH) / 2;
        wii::mtx::Vec3 left = {centre.x + rightX * shift, centre.y + rightY * shift, centre.z + rightZ * shift};
        quad(facing, left, width, BAR_HEIGHT, HEALTH_COLOUR);
    }
}

void tick()
{
    if (!options_menu::get(options_menu::OPTION_BOSS_HEALTH_BARS) ||
        spm::seqdrv::seqGetSeq() != spm::seqdrv::SEQ_GAME ||
        spm::mario::marioCtrlOffChk() || spm::mario::marioKeyOffChk())
        return;
    spm::dispdrv::dispEntry(spm::camdrv::CAM_ID_3D, 2, 0.0f, draw, nullptr);
}

}
