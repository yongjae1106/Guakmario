#include "network.h"
#include "game.h"
#include "input.h"
#include "item.h"
#include "map.h"
#include "player.h"
#include <cassert>
#include <cstdio>

static int testMap[MAP_HEIGHT][MAP_WIDTH] = {};

static void ResetPlayers(int localId = 0)
{
    currentMap = testMap;
    g_game = {};
    g_game.isMulti = true;
    g_game.gameStart = true;
    g_game.cameraX = 500;
    g_net = {};
    g_net.isHost = localId == 0;
    g_net.myPlayerId = g_localPlayerIdx = localId;
    g_net.connectedCount = 3;
    g_net.lobbyMask = 0x07;
    g_net.hostSocket = INVALID_SOCKET;
    for (SOCKET& socket : g_net.clientSockets) socket = INVALID_SOCKET;
    for (PlayerContext& context : g_allPlayers) context = {};

    Player& player = g_player.mario;
    player.x = 400;
    player.y = 275;
    player.vy = 8;
    player.isFlying = true;
    Player& other = g_allPlayers[(localId + 1) % 3].mario;
    other.x = 900;
    other.y = 320;
}

static void TestTeammateBounce()
{
    // Cross two heads in one tick. Resolve the higher one once, even at a later slot.
    ResetPlayers(1);
    g_allPlayers[0].mario.x = 920;
    g_allPlayers[0].mario.y = 322;
    Player& player = g_player.mario;
    UpdatePlayer();
    assert(player.y + player.height == 320);
    assert(player.vy == TEAMMATE_BOUNCE_VY && player.vy < PLAYER_JUMP_VY);
    assert(player.isJumping && player.isFlying);
    assert(g_allPlayers[2].mario.y == 320 && g_allPlayers[2].mario.vy == 0);
    UpdatePlayer();
    assert(player.vy == TEAMMATE_BOUNCE_VY + 1);

    ResetPlayers();
    g_player.mario.height = 80;
    g_player.mario.y = 235;
    UpdatePlayer();
    assert(g_player.mario.y == 240 && g_player.mario.vy == TEAMMATE_BOUNCE_VY);
}

static void TestMisses()
{
    auto expectFall = [] {
        UpdatePlayer();
        assert(g_player.mario.vy == 9 && g_player.mario.y == 284);
    };
    ResetPlayers();
    g_game.isMulti = false;
    expectFall();
    ResetPlayers();
    g_game.isRenderTest = true;
    expectFall();
    ResetPlayers();
    g_net.lobbyMask = 0x05;
    expectFall();
    ResetPlayers();
    g_allPlayers[1].mario.isDead = true;
    expectFall();
    ResetPlayers();
    g_allPlayers[1].mario.isTransforming = true;
    expectFall();
    ResetPlayers();
    g_allPlayers[1].mario.x = 940; // Touching edges only.
    expectFall();
    ResetPlayers();
    g_allPlayers[1].mario.y = 314; // Already alongside the other player.
    expectFall();
    ResetPlayers();
    g_player.mario.y = 289;
    g_player.mario.vy = -10;
    UpdatePlayer();
    assert(g_player.mario.vy == -9 && g_player.mario.y == 280);

    ResetPlayers();
    testMap[8][22] = TILE_GROUND;
    UpdatePlayer();
    assert(g_player.mario.vy == 0 && !g_player.mario.isJumping);
    testMap[8][22] = TILE_EMPTY;
}

static void TestFlowerFire()
{
    ResetPlayers();
    g_game.isMulti = false;
    g_player.mario.form = FORM_FLOWER;
    g_player.mario.direction = DIR_LEFT;
    HandleGameKeyDown(VK_SPACE);
    assert(fireball[0].active && fireball[0].x == 900 && fireball[0].vx < 0);
    assert(g_player.mario.fire_motion && g_player.mario.motion_timer == FLOWER_FIRE_MOTION_FRAMES);
    Sleep(FLOWER_FIRE_COOLDOWN_MS + 20);
    HandleGameKeyDown(VK_SPACE); // Key repeat after cooldown.
    HandleGameKeyUp(VK_SPACE);
    assert(!fireball[1].active);
    HandleGameKeyDown(VK_SPACE);
    assert(fireball[1].active);
    HandleGameKeyUp(VK_SPACE);

    g_player.mario.form = FORM_TINO;
    HandleGameKeyDown(VK_SPACE);
    assert(g_player.mario.tino_motion && !fireball[2].active);
    HandleGameKeyUp(VK_SPACE);
    HandleGameChar('z');
    assert(tinofire[0].active);
}

int main()
{
    TestTeammateBounce();
    TestMisses();
    TestFlowerFire();
    puts("Player action tests passed");
}
