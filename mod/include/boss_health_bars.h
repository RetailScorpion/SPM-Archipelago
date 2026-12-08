#pragma once

/*
    Boss health bars (Options: "Boss health bars"; user, 2026-12-06): a bar over each boss's and
    mini-boss's head (O'Chunks, Bowser and the like too) showing its health: green for what's left,
    red for the damage taken.

    Which enemies count: their NPCTribe ids (spm-headers' npcdrv.h names them), listed in the .cpp.
    The health is the NPC's own hp / maxHp (NPCEntry +0x4F0 / +0x4EC). A boss whose fight keeps its
    health somewhere else (in a script) shows a full bar the whole fight; none is known yet, untested.

    The bar is drawn in the 3D scene (CAM_ID_3D) with the game's gxsubDrawQuadMtx, turned to face the
    camera, just above the boss: its NPCTribe field 0xE (NPCEntry +0x39C) is about its height (20 for a
    Goomba, 80 for O'Chunks, 32 for Mr. L), capped so a huge boss's bar stays on screen. It isn't drawn
    while a scene has Mario's controls off, for a boss hidden or moved out of the way (scenes park NPCs
    far below the room), or one on the other side of a flip (the other dimension).
*/

namespace mod::boss_health_bars {

// Draws the bars this frame if the setting is on. Call every frame.
void tick();

}
