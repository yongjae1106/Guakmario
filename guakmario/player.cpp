#include "network.h" // Winsock must precede windows.h.
#include <tchar.h>
#include "data.h"
#include "image.h"
#include "item.h"
#include "sound.h"
#include "monster.h"
#include "map.h"
#include "player.h"
#include "game.h"
#include "map.h"
#include "collision.h"
#include "config.h"
#include <cmath>

using namespace Gdiplus;

void movePlayer()
{
    if (g_player.keyState[VK_LEFT] && !g_player.keyState[VK_RIGHT])
    {
        g_player.mario.vx = -PLAYER_WALK_SPEED;
        g_player.mario.direction = DIR_LEFT;
    }
    else if (g_player.keyState[VK_RIGHT] && !g_player.keyState[VK_LEFT])
    { 
        g_player.mario.vx = PLAYER_WALK_SPEED;
        g_player.mario.direction = DIR_RIGHT;
    }
    else if (g_player.keyState[VK_LEFT] && g_player.keyState[VK_RIGHT])
    {
        // 둘 다 눌린 경우 마지막 방향 유지
        g_player.mario.vx = (g_player.mario.direction == DIR_LEFT ? -PLAYER_WALK_SPEED : PLAYER_WALK_SPEED);
    }
    else 
    {
        g_player.mario.isWalking = false;
        g_player.mario.vx = 0;
        g_player.mario.walk_motion = 0;
    }
}

// 물리엔진

static void tick_motion(bool& flag, int& timer)
{
    if (flag)
    {
        if (timer > 0) timer--;
        else flag = false;
    }
}

void UpdateMario_motion()
{
    tick_motion(g_player.mario.fire_motion,      g_player.mario.motion_timer);
    tick_motion(g_player.mario.tino_motion,      g_player.mario.motion_timer);
    tick_motion(g_player.mario.tino_fire_motion, g_player.mario.motion_timer);
}

static int TileColumnAt(int worldX)
{
    return worldX < 0 ? -1 : worldX / TILE_SIZE;
}

static int PlayerCollisionTile(int row, int column)
{
    if (!currentMap || row < 0 || row >= MAP_HEIGHT || column < 0 || column >= MAP_WIDTH)
        return TILE_EMPTY;
    return currentMap[row][column];
}

int CameraXForPlayer(int worldX)
{
    const int desired = worldX - SCREEN_WIDTH / 2;
    constexpr int rightEdge = MAP_WIDTH * TILE_SIZE - SCREEN_WIDTH;
    if (desired < 0) return 0;
    if (desired > rightEdge) return rightEdge;
    return desired;
}

static void SetBlockTile(int row, int col, TileType tile, int hitterId)
{
    currentMap[row][col] = tile;
    if (g_game.isMulti && !g_game.isRenderTest && g_net.isHost)
    {
        struct Packet { PacketHeader header; TileChangeData change; };
        static_assert(sizeof(Packet) == sizeof(PacketHeader) + sizeof(TileChangeData));
        const Packet packet = {
            { sizeof(Packet), PKT_TILE_CHANGE, static_cast<uint8_t>(hitterId) },
            { static_cast<uint8_t>(row), static_cast<uint8_t>(col), static_cast<uint16_t>(tile) }
        };
        SendToAll(&packet, sizeof(packet));
    }
}

static void SendTileRequest(int row, int col)
{
    struct Packet { PacketHeader header; BlockHitData hit; };
    static_assert(sizeof(Packet) == sizeof(PacketHeader) + sizeof(BlockHitData));
    const Packet request = {
        { sizeof(Packet), PKT_BLOCK_HIT, static_cast<uint8_t>(g_net.myPlayerId) },
        { static_cast<uint8_t>(row), static_cast<uint8_t>(col) }
    };
    SendToHost(&request, sizeof(request));
}

void CollectMapCoin(int row, int col, int collectorId)
{
    if (row < 0 || row >= MAP_HEIGHT || col < 0 || col >= MAP_WIDTH ||
        currentMap[row][col] != TILE_COIN) return;
    if (g_game.isMulti && !g_game.isRenderTest && !g_net.isHost)
    {
        SendTileRequest(row, col);
        return;
    }
    SetBlockTile(row, col, TILE_EMPTY, collectorId);
    if (collectorId == g_localPlayerIdx)
    {
        PlaySoundBuffer(coin_Sound);
        ++g_player.mario.coin;
    }
}

void HandleBlockHit(int row, int col, int hitterId)
{
    if (row < 0 || row >= MAP_HEIGHT || col < 0 || col >= MAP_WIDTH) return;

    void (*spawn)(int, int) = nullptr;
    switch (currentMap[row][col])
    {
    case TILE_MYSTERY:         spawn = SpawnItem_mushroom; break;
    case TILE_BOX_STAR:
    case TILE_BOX_STAR_HIDDEN: spawn = SpawnItem_star; break;
    case TILE_BOX_FLOWER:      spawn = SpawnItem_flower; break;
    case TILE_BOX_TINO:        spawn = SpawnItem_tino; break;
    case TILE_BOX_UPMUSH:      spawn = SpawnItem_up_mushroom; break;
    case TILE_BOX_COIN:        break;
    default: return;
    }

    const bool online = g_game.isMulti && !g_game.isRenderTest;
    if (online && !g_net.isHost)
    {
        SendTileRequest(row, col);
        return;
    }

    PlaySoundBuffer(spawn ? powerup_appears_Sound : coin_Sound);
    if (row > 0) CollectMapCoin(row - 1, col, hitterId);
    SetBlockTile(row, col, TILE_USED_BLOCK, hitterId);
    if (spawn) spawn(col * TILE_SIZE, row * TILE_SIZE);
    else if (hitterId == g_localPlayerIdx) ++g_player.mario.coin;
}

static void BounceOnTeammate()
{
    Player& player = g_player.mario;
    if (!IsMultiplayerGame() || !g_game.gameStart || g_game.gameState != GAME_RUNNING ||
        g_game.multiplayerArrived || player.isDead || player.gameover || player.isTransforming ||
        player.vy <= 0) return;

    // 원격 플레이어는 월드 좌표로 저장된다. 이번 틱에 발이 통과한 첫 머리만 밟는다.
    const int worldX = player.x + static_cast<int>(g_game.cameraX);
    const int feet = player.y + player.height;
    const int previousFeet = feet - player.vy;
    const Player* landing = nullptr;
    for (int id = 0; id < 3; ++id)
    {
        if (id == g_localPlayerIdx || !NetIsPlayerConnected(id)) continue;
        const Player& other = g_allPlayers[id].mario;
        if (other.isDead || other.gameover || other.isTransforming ||
            worldX >= other.x + other.width || worldX + player.width <= other.x ||
            previousFeet > other.y || feet < other.y) continue;
        if (!landing || other.y < landing->y) landing = &other;
    }
    if (!landing) return;

    player.y = landing->y - player.height;
    player.vy = TEAMMATE_BOUNCE_VY;
    player.isJumping = true;
    player.isFlying = true;
    PlaySoundBuffer(stomp_Sound);
}

void UpdatePlayer()
{
    if(g_game.gameState != GAME_VICTORY && g_game.gameState != GAME_CLEAR)
    {
        movePlayer();
    }
    // 수평 이동
    g_player.mario.x += g_player.mario.vx;

    // 좌우 충돌 처리
    int left = TileColumnAt(g_player.mario.x + g_game.cameraX);
    int right = TileColumnAt(g_player.mario.x + g_player.mario.width - 1 + g_game.cameraX);
    int top = g_player.mario.y / TILE_SIZE;
    int bottom = (g_player.mario.y + g_player.mario.height - 1) / TILE_SIZE;
    int middle = (g_player.mario.y + g_player.mario.height / 2 - 1) / TILE_SIZE;

    // 블럭 왼쪽 벽 충돌
    if (!(g_player.mario.y < 0) && g_player.mario.vx < 0 &&
        (isSolidTile(PlayerCollisionTile(top, left)) ||
         isSolidTile(PlayerCollisionTile(bottom, left)) ||
         isSolidTile(PlayerCollisionTile(middle, left))))
    {
        g_player.mario.x = left * TILE_SIZE - g_game.cameraX + TILE_SIZE;
    }

    // 블럭 오른쪽 벽 충돌
    if (!(g_player.mario.y < 0) && g_player.mario.vx > 0 &&
        (isSolidTile(PlayerCollisionTile(top, right)) ||
         isSolidTile(PlayerCollisionTile(bottom, right)) ||
         isSolidTile(PlayerCollisionTile(middle, right))))
    {
        g_player.mario.x = right * TILE_SIZE - g_game.cameraX - g_player.mario.width;
    }

    // 중력 적용
    g_player.mario.isFlying = true;
    g_player.mario.vy += 1;
    if (g_player.mario.vy > PLAYER_GRAVITY_MAX) g_player.mario.vy = PLAYER_GRAVITY_MAX;
    g_player.mario.y += g_player.mario.vy;

    // y축 충돌 다시 계산
    left = TileColumnAt(g_player.mario.x + g_game.cameraX);
    right = TileColumnAt(g_player.mario.x + g_player.mario.width - 1 + g_game.cameraX);
    top = g_player.mario.y / TILE_SIZE;
    bottom = (g_player.mario.y + g_player.mario.height - 1) / TILE_SIZE;

    // 아래 충돌
    const int floorLeft = PlayerCollisionTile(bottom, left);
    const int floorRight = PlayerCollisionTile(bottom, right);
    if (!(g_player.mario.y < 0) && g_player.mario.vy > 0 && (isSolidTile(floorLeft) || isSolidTile(floorRight)))
    {
        if (floorLeft == TILE_LAVA_HEAD || floorRight == TILE_LAVA_HEAD ||
            floorLeft == TILE_LAVA_BODY || floorRight == TILE_LAVA_BODY)
        {
            dead();
        }
        g_player.mario.y = bottom * TILE_SIZE - g_player.mario.height;
        g_player.mario.vy = 0;
        g_player.mario.isJumping = false;
        g_player.mario.isFlying = false;
    }
    // 위 충돌
    else if (!(g_player.mario.y < 0) && g_player.mario.vy < 0 &&
        (isSolidTile(PlayerCollisionTile(top, left)) || isSolidTile(PlayerCollisionTile(top, right))))
    {
        // 마리오가 정통으로 친 블럭 찾기
        int centerX = g_player.mario.x + TILE_SIZE / 2 + g_game.cameraX;
        int blockX = TileColumnAt(centerX);

        g_player.mario.y = (top + 1) * TILE_SIZE;
        g_player.mario.vy = 0;

        HandleBlockHit(top, blockX, g_localPlayerIdx);

    }


    BounceOnTeammate();

    // 벽 충돌로 보정된 월드 위치를 유지하면서 카메라를 이동한다.
    int worldX = g_player.mario.x + static_cast<int>(g_game.cameraX);
    const int rightEdge = MAP_WIDTH * TILE_SIZE - g_player.mario.width;
    if (worldX < 0) worldX = 0;
    if (worldX > rightEdge) worldX = rightEdge;
    const int cameraX = CameraXForPlayer(worldX);
    g_game.cameraX = cameraX;
    g_player.mario.x = worldX - cameraX;

    if (g_player.mario.y > PLAYER_FALL_DEATH_Y)
    {
        dead();
    }
}
void UpdateDeadMotion()
{
    g_player.mario.y += g_player.mario.vy;
    g_player.mario.vy += 1;
    if (g_player.mario.vy > PLAYER_GRAVITY_MAX) g_player.mario.vy = PLAYER_GRAVITY_MAX;
}


void dead()
{
    const bool online = IsMultiplayerGame();
    Player& player = g_player.mario;
    if (online && (player.isDead || g_game.gameState != GAME_RUNNING || g_game.multiplayerArrived)) return;

    if (!online && g_pBGMBuffer) g_pBGMBuffer->Stop();
    PlaySoundBuffer(die_Sound);
    player.isDead = true;
    player.isTransforming = false;
    player.form = FORM_SMALL;
    g_game.deadStartTime = GetTickCount();

    if (online)
    {
        g_game.multiplayerDeathMotionStarted = false;
        ReportMultiplayerDeath();
        return;
    }

    g_game.stage_time = STAGE_TIME_LIMIT;
    g_game.gameState = GAME_OVER;
    --player.life;
}
void resurrection()
{
    if (IsMultiplayerGame())
    {
        if (g_player.mario.star) SetStage_BGM();
        g_game.cameraX = 0;
        ResetMario(g_sharedLives, g_player.mario.coin);
        g_game.multiplayerDeathMotionStarted = false;
        return;
    }

    ResetItems();
    ResetMonsters();
    LoadStage();
    g_game.cameraX = 0;
    g_game.gameState = GAME_RUNNING;
    ResetMario(g_player.mario.life, g_player.mario.coin);
}

void ResetMario(int life, int coin)
{
    const CharacterType charType = g_game.isMulti ? g_player.mario.charType : CHAR_MARIO;
    const uint32_t tinoBiteId = g_player.mario.tinoBiteId;
    g_player.mario = {};
    g_player.mario.charType = charType;
    g_player.mario.tinoBiteId = tinoBiteId;
    g_player.mario.x = 100;
    g_player.mario.y = 300;
    g_player.mario.life = life;
    g_player.mario.coin = coin;
    g_player.mario.width = 40;
    g_player.mario.height = 40;
    g_player.mario.direction = DIR_RIGHT;
}

MarioRenderData BuildMarioRenderData()
{
    return BuildMarioRenderDataFor(g_localPlayerIdx);
}

// ── 다른 플레이어 표시 보정 ──
// 판정은 수신한 p.x/p.y 그대로 쓰고, 그리는 위치만 따로 부드럽게 따라간다.
struct RemoteSmoothing {
    bool  valid = false;
    float drawX = 0, drawY = 0;  // 렌더링 좌표 (월드)
    float velX = 0, velY = 0;    // 수신 위치로 추정한 틱당 이동량
    int   lastX = 0, lastY = 0;  // 직전 보정 틱에서 본 수신 위치
    int   packets = 0;           // 직전 보정 이후 받은 상태 패킷 수
    int   missedTicks = 0;       // 패킷 없이 지난 틱 수
};
static RemoteSmoothing g_remoteSmooth[3];

constexpr int   REMOTE_PREDICT_TICKS = 4;       // 패킷이 끊겨도 이 틱 수까지는 예측 이동
constexpr float REMOTE_MAX_SPEED     = 30.0f;   // 틱당 추정 속도 상한 (px)
constexpr float REMOTE_SNAP_DISTANCE = 120.0f;  // 이보다 멀면 보정 없이 바로 이동 (리스폰·스테이지 이동)
constexpr float REMOTE_BLEND         = 0.35f;   // 틱마다 실제 위치 쪽으로 당기는 비율

static float ClampSpeed(float v)
{
    if (v >  REMOTE_MAX_SPEED) return  REMOTE_MAX_SPEED;
    if (v < -REMOTE_MAX_SPEED) return -REMOTE_MAX_SPEED;
    return v;
}

static void SnapRemoteSmoothing(RemoteSmoothing& s, const Player& p)
{
    s = {};
    s.valid = true;
    s.drawX = (float)p.x;
    s.drawY = (float)p.y;
    s.lastX = p.x;
    s.lastY = p.y;
}

void ResetRemotePlayerSmoothing()
{
    for (auto& s : g_remoteSmooth) s = {};
}

void UpdateRemotePlayerSmoothing()
{
    for (int id = 0; id < 3; id++)
    {
        if (id == g_localPlayerIdx) continue;
        const Player& p = g_allPlayers[id].mario;
        RemoteSmoothing& s = g_remoteSmooth[id];
        if (!s.valid) { SnapRemoteSmoothing(s, p); continue; }

        if (s.packets > 0)
        {
            // 한 틱에 여러 개가 몰려 와도 패킷 하나 = 송신 측 한 틱
            s.velX = ClampSpeed((p.x - s.lastX) / (float)s.packets);
            s.velY = ClampSpeed((p.y - s.lastY) / (float)s.packets);
            s.lastX = p.x;
            s.lastY = p.y;
            s.packets = 0;
            s.missedTicks = 0;
        }
        else if (s.missedTicks <= REMOTE_PREDICT_TICKS)
        {
            s.missedTicks++;
        }

        const bool predicting = s.missedTicks <= REMOTE_PREDICT_TICKS;
        const int  ahead = predicting ? s.missedTicks : REMOTE_PREDICT_TICKS;
        const float targetX = p.x + s.velX * ahead;
        const float targetY = p.y + s.velY * ahead;

        if (fabsf(targetX - s.drawX) > REMOTE_SNAP_DISTANCE || fabsf(targetY - s.drawY) > REMOTE_SNAP_DISTANCE)
        {
            SnapRemoteSmoothing(s, p);
            continue;
        }

        if (predicting)
        {
            s.drawX += s.velX;
            s.drawY += s.velY;
        }
        s.drawX += (targetX - s.drawX) * REMOTE_BLEND;
        s.drawY += (targetY - s.drawY) * REMOTE_BLEND;
    }
}

static MarioRenderData BuildMarioRenderDataRaw(const Player& m);

MarioRenderData BuildMarioRenderDataFor(int idx)
{
    const Player& m = g_allPlayers[idx].mario;
    if (idx != g_localPlayerIdx && g_remoteSmooth[idx].valid)
    {
        MarioRenderData data = BuildMarioRenderDataRaw(m);
        data.x = (int)floorf(g_remoteSmooth[idx].drawX + 0.5f);
        data.y = (int)floorf(g_remoteSmooth[idx].drawY + 0.5f);
        return data;
    }
    return BuildMarioRenderDataRaw(m);
}

static MarioRenderData BuildMarioRenderDataRaw(const Player& m)
{
    return {
        m.x, m.y, m.width, m.height, m.direction,
        m.form, m.charType,
        m.isWalking, m.isJumping, m.isFlying, m.isDead,
        m.star, m.fire_motion, m.tino_motion, m.tino_fire_motion,
        m.walk_motion, m.motion_timer,
        m.life, m.coin,
        m.tino_cooldown_z, m.tino_cooldown_space,
        m.isTransforming, m.transformTarget
    };
}

bool ApplyRemotePlayerState(int playerId, const PlayerStateData& state)
{
    if (playerId < 0 || playerId >= 3 || playerId == g_localPlayerIdx)
        return false;
    if (state.form > FORM_TINO || state.charType > CHAR_TOAD ||
        state.transformTarget > FORM_TINO || state.width == 0 || state.height == 0)
        return false;

    Player& p  = g_allPlayers[playerId].mario;
    p.x = state.worldX;  // 다른 플레이어는 월드 좌표로 보관
    p.y = state.y;
    p.vx = state.vx;
    p.vy = state.vy;
    p.coin = state.coin;
    p.life = IsMultiplayerGame() ? g_sharedLives : state.life;
    p.form = (MarioForm)state.form;
    p.charType = (CharacterType)state.charType;
    p.width = state.width;
    p.height = state.height;
    p.walk_motion = state.walkMotion;
    p.motion_timer = state.motionTimer;
    p.tino_cooldown_z = state.tinoCooldownZ;
    p.tino_cooldown_space = state.tinoCooldownSpace;
    p.tinoBiteId = state.tinoBiteId;
    p.direction = (state.flags & FLAG_FACING_RIGHT) ? DIR_RIGHT : DIR_LEFT;
    p.isJumping = (state.flags & FLAG_JUMPING)          != 0;
    p.isFlying = (state.flags & FLAG_FLYING)           != 0;
    p.isWalking = (state.flags & FLAG_WALKING)          != 0;
    p.isDead = (state.flags & FLAG_DEAD)     != 0;
    p.gameover = (state.flags & FLAG_GAMEOVER)         != 0;
    p.star = (state.flags & FLAG_STAR)     != 0;
    p.god = (state.flags & FLAG_INVINCIBLE)       != 0;
    p.supergod = (state.flags & FLAG_SUPERGOD)         != 0;
    p.fire_motion = (state.flags & FLAG_FIRE_MOTION)      != 0;
    p.tino_motion = (state.flags & FLAG_TINO_MOTION)      != 0;
    p.tino_fire_motion = (state.flags & FLAG_TINO_FIRE_MOTION) != 0;
    p.isTransforming = (state.flags & FLAG_TRANSFORMING) != 0;
    p.transformTarget = static_cast<MarioForm>(state.transformTarget);
    g_remoteSmooth[playerId].packets++;
    return true;
}
