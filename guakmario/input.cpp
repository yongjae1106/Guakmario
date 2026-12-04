#include "input.h"
#include "player.h"
#include "game.h"
#include "item.h"
#include "sound.h"
#include "config.h"

static bool IsMultiplayerInputBlocked()
{
    return IsMultiplayerGame() &&
        (g_game.gameState != GAME_RUNNING || g_player.mario.isDead || g_game.multiplayerArrived);
}

void HandleGameKeyDown(WPARAM wParam)
{
    if (g_game.gameState == GAME_OVER || g_game.gameState == GAME_VICTORY || g_game.gameState == GAME_CLEAR) return;
    if (IsMultiplayerInputBlocked()) return;
    const bool wasPressed = g_player.keyState[wParam];
    g_player.keyState[wParam] = true;
    if (g_player.mario.isTransforming) return;
    g_player.mario.isWalking = true;
    switch (wParam)
    {
    case VK_UP:
    {
        if (!g_player.mario.isJumping && !g_player.mario.isFlying)
        {
            if (g_player.mario.form == FORM_BIG || g_player.mario.form == FORM_FLOWER)
                PlaySoundBuffer(jump_big_Sound);
            else
                PlaySoundBuffer(jump_small_Sound);
            g_player.mario.vy = PLAYER_JUMP_VY;
            g_player.mario.isJumping = true;
        }
        break;
    }
    case VK_SPACE:
    {
        if (g_player.mario.form == FORM_FLOWER)
        {
            if (wasPressed || g_game.gameState != GAME_RUNNING) break;
            const DWORD now = GetTickCount();
            static DWORD lastShot = now - FLOWER_FIRE_COOLDOWN_MS;
            if (now - lastShot < FLOWER_FIRE_COOLDOWN_MS) break;
            lastShot = now;
            PlaySoundBuffer(fireball_Sound);
            SpawnFireball(g_player.mario.x + static_cast<int>(g_game.cameraX), g_player.mario.y);
            g_player.mario.fire_motion = true;
            g_player.mario.motion_timer = FLOWER_FIRE_MOTION_FRAMES;
        }
        else if (g_player.mario.form == FORM_TINO)
        {
            if (g_player.mario.tino_cooldown_space > 0) break;
            if (++g_player.mario.tinoBiteId == 0) ++g_player.mario.tinoBiteId;
            g_player.mario.tino_motion = true;
            g_player.mario.motion_timer = TINO_BITE_MOTION_FRAMES;
            g_player.mario.god = true;
            if (!g_player.mario.supergod) g_player.mario.godStartTime = GetTickCount();
            g_player.mario.tino_cooldown_space = TINO_BITE_COOLDOWN;
        }
        break;
    }
    }
}

void HandleGameKeyUp(WPARAM wParam)
{
    g_player.keyState[wParam] = false;
}

void HandleGameChar(WPARAM wParam)
{
    if (g_player.mario.isTransforming || IsMultiplayerInputBlocked()) return;
    switch (wParam)
    {
    case ('z'):
    {
        if (g_player.mario.form == FORM_TINO)
        {
            if (g_player.mario.tino_cooldown_z > 0) break;
            PlaySoundBuffer(bowserfire_Sound);
            g_player.mario.tino_fire_motion = true;
            g_player.mario.motion_timer = TINO_FIRE_MOTION_FRAMES;
            SpawnTinoFire(g_player.mario.x + g_game.cameraX, g_player.mario.y);
            g_player.mario.tino_cooldown_z = TINO_FIRE_COOLDOWN;
        }
        break;
    }
    }
}

void TickCooldowns()
{
    if (g_player.mario.tino_cooldown_z > 0)
        g_player.mario.tino_cooldown_z--;
    if (g_player.mario.tino_cooldown_space > 0)
        g_player.mario.tino_cooldown_space--;
}
