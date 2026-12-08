#include "network.h"
#include "game.h"
#include "map.h"
#include "monster.h"
#include "player.h"
#include <cassert>
#include <cstdio>

static void ResetWorld()
{
    g_game = {};
    g_net = {};
    g_localPlayerIdx = 0;
    for (auto& player : g_allPlayers) player = {};
    g_monsters = {};
    g_game.stage = 2;
    InitMap2();
}

static void TestWingLoss()
{
    ResetWorld();
    InitAngelTurtles();
    g_game.isMulti = g_game.gameStart = g_net.isHost = true;
    g_game.cameraX = 400;
    const AngelTurtle& first = g_monsters.angelTurtles[0];
    g_player.mario.x = first.x - static_cast<int>(g_game.cameraX);
    // A fast fall can cross more than ten pixels past the top in one frame.
    g_player.mario.y = first.y - TILE_SIZE - g_player.mario.height + PLAYER_GRAVITY_MAX - 1;
    g_player.mario.vy = PLAYER_GRAVITY_MAX;
    HandleMarioAngelTurtleCollision();
    assert(!first.isAlive && !first.active && g_player.mario.vy < 0);
    assert(g_monsters.turtleCount == 1 && g_monsters.turtles[0].x == first.x);

    const AngelTurtle& second = g_monsters.angelTurtles[1];
    Player& remote = g_allPlayers[1].mario;
    remote.x = second.x;
    remote.y = second.y - TILE_SIZE - remote.height - 5;
    const MonsterHitData stomp = { MON_ANGEL_TURTLE, 1, HIT_STOMP };
    HandleMonsterHit(1, stomp);
    HandleMonsterHit(1, stomp);
    assert(!second.isAlive && g_monsters.turtleCount == 2);

    // Losing its wings, the turtle drops straight down. Stage 2 has a pit under both
    // angel turtles, so give the first one ground to land on and let the second fall through.
    const Turtle& lander = g_monsters.turtles[0];
    const Turtle& faller = g_monsters.turtles[1];
    const int landColumn = (lander.x + TILE_SIZE / 2) / TILE_SIZE;
    currentMap[10][landColumn] = 13;
    const int startX[2] = { lander.x, faller.x };
    for (int tick = 0; tick < 120 && (lander.isFalling || faller.isAlive); ++tick)
    {
        if (lander.isFalling) assert(lander.x == startX[0]);
        if (faller.isAlive) assert(faller.x == startX[1]);
        UpdateTurtles();
    }
    assert(lander.isAlive && lander.active && !lander.isDead && !lander.isFalling);
    assert(lander.turtleState == NORMAL && lander.vx == -1);
    assert(lander.y == 9 * TILE_SIZE);
    assert(!faller.isAlive && !faller.active);
    g_game.isMulti = false;
    const Turtle& walker = g_monsters.turtles[0];
    SendMonsterHit(MON_TURTLE, 0, HIT_STOMP);
    assert(walker.turtleState == SHELL && !walker.vx);
    SendMonsterHit(MON_TURTLE, 0, HIT_STOMP);
    assert(walker.turtleState == SPINNING && walker.vx == -8);
}

static void TestWingLossSnapshot()
{
    ResetWorld();
    InitAngelTurtles();
    MonsterEntry entry = {};
    entry.slot = 5;
    entry.x = 840;
    entry.y = 200;
    entry.width = entry.height = 20;
    entry.vx = -5;
    entry.flags = MON_FLAG_ALIVE | MON_FLAG_ACTIVE | MON_FLAG_FALLING | MON_FLAG_FACING_LEFT;
    std::vector<uint8_t> packet;
    assert(BuildMonsterStatePacket(MON_TURTLE, { entry }, packet));
    ApplyMonsterSnapshot(packet);
    assert(BuildMonsterStatePacket(MON_ANGEL_TURTLE, {}, packet));
    ApplyMonsterSnapshot(packet);
    assert(g_monsters.angelTurtleCount == 0 && !g_monsters.angelTurtles[0].isAlive);
    assert(g_monsters.turtleCount == 6);
    const Turtle& turtle = g_monsters.turtles[5];
    assert(turtle.isAlive && turtle.active && turtle.isFalling && turtle.turtleState == NORMAL);
    assert(turtle.x == entry.x && turtle.y == entry.y && turtle.vx == entry.vx);
}

static void TestStarContact(bool fromAbove)
{
    ResetWorld();
    InitMonsters(2);
    InitTurtles(2);
    InitAngelTurtles();
    g_game.cameraX = 400;
    Player& player = g_player.mario;
    player.star = true;
    player.vy = fromAbove ? 4 : 0;
    const auto placePlayer = [&](const Entity& enemy, int head) {
        player.x = enemy.x - static_cast<int>(g_game.cameraX);
        player.y = enemy.y - (fromAbove ? head + player.height : 0);
    };
    Monster& monster = g_monsters.monsters[0];
    placePlayer(monster, 0);
    HandleMarioMonsterCollision();
    assert(monster.isDead && monster.isFalling);
    for (int i = 0; i < 3; ++i)
    {
        Turtle& turtle = g_monsters.turtles[i];
        turtle.turtleState = static_cast<TurtleState>(i);
        turtle.damage = true;
        placePlayer(turtle, turtle.turtleState == NORMAL ? TILE_SIZE : 0);
        HandleMarioTurtleCollision();
        assert(turtle.isDead && turtle.isFalling);
    }
    AngelTurtle& angel = g_monsters.angelTurtles[0];
    placePlayer(angel, TILE_SIZE);
    HandleMarioAngelTurtleCollision();
    assert(angel.isDead && angel.isFalling && g_monsters.turtleCount == 5);
    assert(!player.isDead && player.star);
    for (int tick = 0; tick < 160; ++tick)
    {
        UpdateTurtles();
        UpdateAngelTurtles();
    }
    assert(!angel.isAlive && !g_monsters.turtles[SPINNING].isAlive);
}

static void TestShellHits()
{
    ResetWorld();
    g_game.stage = CASTLE_STAGE;
    g_game.isMulti = g_game.gameStart = g_net.isHost = true;
    InitMap3();
    InitTurtles(3);
    Turtle& shell = g_monsters.turtles[0];
    shell.turtleState = SPINNING;
    shell.vx = 8;
    Bowser& boss = g_monsters.bowser;
    boss.isAlive = true;
    boss.x = shell.x + 8;
    boss.y = shell.y - 80;
    boss.width = boss.height = 120;
    boss.hp = 100;
    AngelTurtle& angel = g_monsters.angelTurtles[0];
    g_monsters.angelTurtleCount = 1;
    angel.x = boss.x;
    angel.y = shell.y + TILE_SIZE;
    angel.width = 40;
    angel.height = 60;
    angel.isAlive = true;
    g_monsters.turtleCount = 3;
    for (int i = 1; i < 3; ++i)
    {
        Turtle& target = g_monsters.turtles[i];
        target = shell;
        target.x = boss.x;
        target.vx = 0;
        target.turtleState = i == 1 ? NORMAL : SHELL;
        target.shellTimer = GetTickCount();
    }
    UpdateTurtles();
    assert(angel.isDead && g_monsters.turtles[1].isDead && g_monsters.turtles[2].isDead);
    assert(!shell.isDead && boss.hp == 99);
    for (int tick = 0; tick < 5; ++tick) UpdateTurtles();
    assert(boss.hp == 99);
    shell.x = boss.x + boss.width;
    UpdateTurtles();
    shell.vx = -8;
    UpdateTurtles();
    UpdateTurtles();
    assert(boss.hp == 98);
    g_net.isHost = false;
    assert(!ApplyBowserHit(HIT_SHELL) && boss.hp == 98);
}

int main()
{
    TestWingLoss();
    TestWingLossSnapshot();
    TestStarContact(false);
    TestStarContact(true);
    TestShellHits();
    puts("Monster behavior tests passed");
}
