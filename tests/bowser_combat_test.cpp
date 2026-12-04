#include "network.h"
#include "game.h"
#include "map.h"
#include "monster.h"
#include "player.h"
#include "sound.h"
#include <cassert>
#include <cstdio>

static void ResetCombat()
{
    g_game = {};
    g_game.isMulti = true;
    g_game.gameStart = true;
    g_game.stage = CASTLE_STAGE;
    g_game.cameraX = 500;
    g_net = {};
    g_net.isHost = true;
    g_net.hostSocket = INVALID_SOCKET;
    for (SOCKET& socket : g_net.clientSockets) socket = INVALID_SOCKET;
    g_net.myPlayerId = g_localPlayerIdx = 0;
    for (PlayerContext& player : g_allPlayers) player = {};
    for (Shot& shot : fireball) shot = {};
    for (Shot& shot : tinofire) shot = {};
    for (RemoteShots& pool : remoteShots) pool = {};
    g_monsters = {};
    Bowser& bowser = g_monsters.bowser;
    bowser.isAlive = true;
    bowser.hp = 100;
    bowser.x = 5000;
    bowser.y = 360;
    bowser.width = bowser.height = 120;
}

static void PutShotOnBowser(Shot& shot)
{
    shot = {};
    shot.x = g_monsters.bowser.x + 10;
    shot.y = g_monsters.bowser.y + 10;
    shot.width = shot.height = 10;
    shot.active = true;
}

static void StartBite(Player& player, int x, Direction direction)
{
    player.form = FORM_TINO;
    player.direction = direction;
    player.x = x;
    player.y = g_monsters.bowser.y;
    player.tino_motion = true;
    ++player.tinoBiteId;
}

static void TestProjectileDamage()
{
    ResetCombat();
    PutShotOnBowser(fireball[0]);
    PutShotOnBowser(tinofire[0]);
    HandleShotCollisions();
    assert(g_monsters.bowser.hp == 94 && !fireball[0].active);
    assert(tinofire[0].active && tinofire[0].hitBowser);
    HandleShotCollisions();
    assert(g_monsters.bowser.hp == 94);
    PutShotOnBowser(remoteShots[1].fireballs[0]);
    PutShotOnBowser(remoteShots[2].tinoFires[0]);
    HandleShotCollisions();
    assert(g_monsters.bowser.hp == 88 && !remoteShots[1].fireballs[0].active);
    assert(remoteShots[2].tinoFires[0].hitBowser);
    HandleShotCollisions();
    assert(g_monsters.bowser.hp == 88);

    ResetCombat();
    g_net.isHost = false;
    g_net.myPlayerId = g_localPlayerIdx = 1;
    PutShotOnBowser(fireball[0]);
    PutShotOnBowser(tinofire[0]);
    HandleShotCollisions();
    assert(g_monsters.bowser.hp == 100);
    assert(fireball[0].active && !tinofire[0].hitBowser);
    assert(!ApplyBowserHit(HIT_FIREBALL));
}

static void TestReusedTinoShot()
{
    ResetCombat();
    Bowser& boss = g_monsters.bowser;
    for (int i = 0; i <= MAX_SHOT; ++i)
    {
        // Only the first and last shots overlap the boss. They share a slot.
        SpawnTinoFire(i % MAX_SHOT == 0 ? boss.x : 100, boss.y);
        HandleShotCollisions();
        HandleShotCollisions();
        assert(boss.hp == (i == MAX_SHOT ? 90 : 95));
    }
}

static void TestRemoteFireball()
{
    ResetCombat();
    Player& shooter = g_allPlayers[1].mario;
    shooter.form = FORM_FLOWER;
    shooter.x = 640;
    shooter.y = 160;
    ShotSpawnData spawn = { SHOT_FIREBALL, 2, DIR_RIGHT, 640, 160, 7, 0, 10, 10, 41 };
    assert(ApplyShotSpawn(1, spawn));
    g_monsters.monsterCount = 2;
    for (int i = 0; i < 2; ++i)
    {
        Monster& m = g_monsters.monsters[i];
        m.active = m.isAlive = true;
        m.x = shooter.x;
        m.y = shooter.y;
        m.width = m.height = TILE_SIZE;
    }
    // No hit request yet. The host must still consume this fireball exactly once.
    HandleShotCollisions();
    assert(!remoteShots[1].fireballs[2].active);
    assert(g_monsters.monsters[0].isDead && !g_monsters.monsters[1].isDead);
    HandleMonsterHit(1, { MON_NORMAL, 1, HIT_FIREBALL, 41 });
    assert(!g_monsters.monsters[1].isDead);

    // An old despawn must not cancel a new shot in the same slot.
    g_net.isHost = false;
    g_net.myPlayerId = g_localPlayerIdx = 2;
    spawn.spawnId = 42;
    assert(ApplyShotSpawn(1, spawn));
    ApplyFireballDespawn(1, 41);
    HandleShotCollisions();
    assert(FindActivePlayerShot(1, SHOT_FIREBALL, 42));
    ApplyFireballDespawn(1, 42);
    assert(!FindActivePlayerShot(1, SHOT_FIREBALL, 42));
}

static void TestPlayerAttacks()
{
    ResetCombat();
    Player& host = g_allPlayers[0].mario;
    Player& distantClient = g_allPlayers[1].mario;
    Player& closeClient = g_allPlayers[2].mario;
    StartBite(host, 4450, DIR_RIGHT);
    StartBite(distantClient, 4450, DIR_RIGHT);
    StartBite(closeClient, 5130, DIR_LEFT);
    closeClient.isTransforming = true;
    HandleBowserPlayerAttacks();
    assert(g_monsters.bowser.hp == 90);

    closeClient.isTransforming = false;
    HandleBowserPlayerAttacks();
    assert(g_monsters.bowser.hp == 80);
    StartBite(closeClient, 5130, DIR_LEFT);
    HandleBowserPlayerAttacks();
    assert(g_monsters.bowser.hp == 70);
    HandleBowserPlayerAttacks();
    assert(g_monsters.bowser.hp == 70);

    distantClient.x = 5010;
    distantClient.star = true;
    HandleBowserPlayerAttacks();
    assert(g_monsters.bowser.hp == 0 && g_monsters.bowser.vy == -15);
    assert(!ApplyBowserHit(HIT_TINOFIRE));
}

int main()
{
    TestProjectileDamage();
    TestReusedTinoShot();
    TestRemoteFireball();
    TestPlayerAttacks();
    puts("Bowser combat tests passed");
}
