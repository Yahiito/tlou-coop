// tlou-coop v2 for The Last of Us Part I (PC, Steam build "t1xfinal-pc-1.1.5", tlou-i.exe PE timestamp 0x685BEBE1)
// Loaded by Declan7's mod loader as <game>\tlou-coop.asi.
//
// 1. Hides XInput pad 2 (user index 1) from the game, so only pad 1 drives Joel.
// 2. Every AI frame, if pad 2's left stick is pushed, asks the game to move the
//    companion NPC (default "ellie") in that direction, using the game's own
//    script command npc-move-in-direction.
// All addresses below were found by static analysis of that exact build; the plugin
// refuses to patch anything if the exe is a different build.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <ctype.h>

#define EXPECTED_TIMESTAMP 0x685BEBE1u

// RVAs in tlou-i.exe 1.1.5
// AI skill vtables (all derive from the same Skill base); slot 12 = Eval(skill, Npc*)
// vtable slot RVAs verified to hold <Name>Skill::Eval (via the function-name strings inside each Eval):
// HeelFollow, Explore, Melee, Mourn, Script, StickDrive. Expected Eval RVAs are checked before patching.
static const uint32_t SKILL_SLOTS[]  = { 0x2D215D8, 0x2D20988, 0x30D7E50, 0x30D7F18, 0x30DB648, 0x30DDEE0 };
static const uint32_t SKILL_EVALS[]  = { 0x15FD4F8, 0x15E9808, 0x1624B3C, 0x162714C, 0x16338A0, 0x164D6FC };
static const char *SKILL_NAMES[]     = { "HeelFollow", "Explore", "Melee", "Mourn", "Script", "StickDrive" };
#define N_SKILLS (sizeof SKILL_SLOTS / sizeof SKILL_SLOTS[0])
#define EVAL_SLOT 12
#define RVA_NATIVE_MOVE_IN_DIR     0x1539228  // native npc-move-in-direction
#define RVA_NATIVE_NPC_STOP        0x1543C94  // native npc-stop (npc)
#define RVA_NATIVE_NPC_MOVE_TO     0x1539AB0  // native npc-move-to (npc, BoundFrame*, int speed, ...) -> path-following, uses climb/jump action packs
#define RVA_NATIVE_MOVE_TO         0x1539AB0  // native npc-move-to (npc, BoundFrame*, int motion, int, symbol, bool, bool, symbol)
#define RVA_NATIVE_BUDDY_THROW_AT  0x1529D40  // native npc-buddy-request-throw-at-point (npc, point*, item symbol, float 10..30, bool)
#define RVA_NPC_UPDATE             0x1413CB4  // void Npc::Update(Npc *this): runs every frame for every NPC
#define RVA_RENDERCAM_SETUP        0x1F0DAD4  // RenderCamera::SetupCamera(rc, const Point *pos, const Quat *rot, ..., stack floats)
#define RVA_RENDER_VIEW_MODE       0x38DA770  // render settings: view mode int (1 normal; 2-5 use the 2nd screen camera)
#define RVA_RENDER_MAIN_FN_LO      0x11E0A40  // function that sets up the main view's render cameras
#define RVA_RENDER_MAIN_FN_HI      0x11E1400
static const uint8_t RENDERCAM_PROLOGUE[15] = { 0x48,0x8b,0xc4, 0x48,0x89,0x58,0x08, 0x48,0x89,0x68,0x10, 0x48,0x89,0x70,0x18 };
#define RVA_CAM_GET_TARGET         0x16B0AEC  // Character* CameraControl::GetTarget(cam, bool fallbackToPlayer): handle at cam+0x1A8
#define RVA_CAM_TARGET_TYPEBIT     0x362F218  // u32 type-bit index the camera requires on its target
#define RVA_PLAY_TASK_RAW 0x1362748   // smoke-test "play-task <menu> <task>" (navigates Tasks|Play Task|menu|task)
static char g_taskCmd[256];
static volatile LONG g_taskPending;
static uint64_t g_rsbSid; static int g_rsbVal; static volatile LONG g_rsbPending;
   // render setting bool to set on the game thread
#define RVA_SET_RENDER_CAMERA 0x1F0D9E0  // SetRenderCamera(screenIndex, RenderCamera*)
#define RVA_RENDERCAM_UPDATE  0x1F0B070  // RenderCamera::UpdateMatrices(cam, Point* origin or NULL)
static const uint8_t SETRC_PROLOGUE[15] = { 0x48,0x89,0x5c,0x24,0x08, 0x48,0x89,0x6c,0x24,0x10, 0x48,0x89,0x74,0x24,0x18 };
static const uint8_t CAM_TARGET_PROLOGUE[15] = { 0x40,0x53, 0x48,0x83,0xec,0x20, 0x8a,0xda, 0x48,0x81,0xc1,0xa8,0x01,0x00,0x00 };
static const uint8_t NPC_UPDATE_PROLOGUE[14] = { 0x48,0x8b,0xc4, 0x48,0x89,0x58,0x10, 0x48,0x89,0x70,0x18, 0x57, 0x41,0x54 };
#define RVA_NPC_LOOKUP             0x13C1828  // Npc* lookup(mgr, StringId64)
#define RVA_NPC_LOOKUP_MGR         0x6433180  // global pointer passed to lookup
#define RVA_CAMERA_MGR             0x6433100  // camera manager; vtbl[0xD8/8]() -> current camera, locator at +0x180 (pos) / +0x190 (quat xyzw)

typedef struct { WORD wButtons; BYTE bLeftTrigger, bRightTrigger; SHORT sThumbLX, sThumbLY, sThumbRX, sThumbRY; } XGAMEPAD;
typedef struct { DWORD dwPacketNumber; XGAMEPAD Gamepad; } XSTATE;
typedef DWORD (WINAPI *XInputGetState_t)(DWORD, XSTATE *);
typedef uint64_t (*SkillEval_t)(void *skill, void *npc, void *a3, void *a4);
typedef uint64_t *(*Native_t)(uint64_t *ret, int argc, uint64_t *argv, void *ctx);
typedef void *(*NpcLookup_t)(void *mgr, uint64_t sid, unsigned flags);

static XInputGetState_t real_XInputGetState;
static SkillEval_t real_Eval[N_SKILLS];
static volatile LONG eval_by_skill[N_SKILLS], buddy_by_skill[N_SKILLS];
static LARGE_INTEGER g_qpf, g_lastMove;
static Native_t native_move_in_dir;
static NpcLookup_t npc_lookup;
static uint8_t *g_base;

static char g_dir[MAX_PATH];
static int g_hideUser = 1, g_driveUser = 1, g_enableDrive = 1, g_relative = 0;
static char g_buddy[64] = "ellie";
static char g_buddyList[256] = "ellie,tess,bill,henry,sam,tommy,marlene,david,riley";
static uint64_t g_buddySid;
static float g_deadzone = 0.25f, g_runThreshold = 0.75f;
static float g_pathDist = 3.0f;
static int g_cameraRelative = 1, g_localSpace = 0, g_minIntervalMs = 0, g_stopOnGrab = 1, g_stopOnRelease = 1, g_moveMode = 0, g_pathIntervalMs = 250;
static float g_pathDistance = 4.0f;

static volatile LONG xi_calls[4];
static XSTATE pad2;            // last state of the driving pad (real, unfiltered)
static XSTATE vpad;            // virtual pad 2 (test harness), active until vpadUntil
static volatile LONGLONG vpadUntil;
static volatile LONG pad2_ok;

static volatile LONG eval_calls, buddy_matches, moves_sent;
#define MAX_SEEN 32
static void *seen_npc[MAX_SEEN];
static int seen_count;

static void *volatile g_lastBuddy;
typedef void (*NpcUpdate_t)(void *npc);
typedef void *(*CamTarget_t)(void *cam, char fallback);
static CamTarget_t cam_target_tramp;
static volatile float g_buddyPos[4], g_playerPos[4];
static volatile LONG g_posValid;
static volatile LONGLONG g_posStamp;      // QPC time of the last good position update
void *g_rcTramp;                         // used by the asm thunk
static volatile LONG rc_calls, rc_shifted;
static uintptr_t rc_callers[16]; static volatile LONG rc_callerCount[16];
static volatile LONG g_camOnBuddy;       // toggled by pad 2 BACK/SHARE
static volatile float g_camYaw;          // (old) extra yaw of the companion camera, kept for the log
static volatile float g_p2Yaw, g_p2Pitch; // player 2's own camera angles (world yaw = atan2(x, z), pitch up > 0)
static float g_joelLook[2] = { 0, 1 };   // Joel's horizontal look direction (x, z)
static float g_lookSign = 1.f;           // +1 if the render camera's +0x330 vector is the look direction, else -1
// Joel's camera sits behind him: the look direction is the one that points from the camera towards Joel
static void measure_joel_look(const uint8_t *cam) {
    const float *b2 = (const float *)(cam + 0x330), *cp = (const float *)(cam + 0x340);
    float tx = g_playerPos[0] - cp[0], tz = g_playerPos[2] - cp[2];
    if (tx * tx + tz * tz < 0.04f) return;
    g_lookSign = (b2[0] * tx + b2[2] * tz) >= 0 ? 1.f : -1.f;
    float lx = g_lookSign * b2[0], lz = g_lookSign * b2[2], l = sqrtf(lx * lx + lz * lz);
    if (l > 1e-3f) { g_joelLook[0] = lx / l; g_joelLook[1] = lz / l; }
}
static float g_p2Dist = 2.4f, g_p2Height = 1.30f, g_camPitchSpeed = 1.8f, g_p2InvertY = 0;
static void p2cam_reset(void) { g_p2Yaw = atan2f(g_joelLook[0], g_joelLook[1]); g_p2Pitch = -0.18f; }
static volatile LONG g_altFrames;        // every other frame rendered from the companion camera
extern volatile LONG g_splitCompose, g_splitPhase, g_splitLive, g_splitLayout, g_splitD, g_p2Aim;
LONG split_presents(void);
void split_relayout(void);
static volatile LONG g_splitLat = 0;     // presents between camera setup and display (measured)
int split_install(void);
void split_stats(LONG *calls, LONG *composed);
static volatile LONG g_splitInstallReq;
void coop_log(const char *fmt, ...);
static int g_splitMode;                  // ini SplitScreen=1: pad 2 BACK toggles the split screen instead of the full camera swap
static volatile LONG g_splitOn;
#define RVA_TAA_ENABLE 0x38DB514         // render settings bool "Enable Temporal AA" (off also turns DLSS off)
static void split_set(int on) {         // game thread
    g_splitOn = on;
    *(volatile uint8_t *)(g_base + RVA_TAA_ENABLE) = on ? 0 : 1;   // temporal AA mixes the two views
    if (on) p2cam_reset();
    g_altFrames = on;
    if (on) g_splitInstallReq = 1; else g_splitCompose = 0;
    coop_log("split screen %s", on ? "ON" : "OFF");
}
static float g_camYawSpeed = 2.5f;
static int g_setrcHooked;
static int g_devGitPush;
static int g_camForce = 0;               // ignore the camera's player-type check (ini CamForceSwap)
static volatile LONG cam_target_calls, cam_target_swaps;
static int obj_has_typebit(void *obj, uint32_t bit) {
    if (!obj) return 0;
    uint8_t *types = *(uint8_t **)((uint8_t *)obj + 0x50);
    if (!types) return 0;
    uint64_t w = *(uint64_t *)(types + 0x28 + (bit >> 6) * 8);
    return (int)((w >> (bit & 63)) & 1);
}
static void *hk_CamTarget(void *cam, char fallback) {
    InterlockedIncrement(&cam_target_calls);
    void *t = cam_target_tramp(cam, fallback);
    if (g_camOnBuddy && g_camForce) {   // only the old (crashing) target swap needs this; off by default
        void *b = g_lastBuddy;
        uint32_t bit = *(uint32_t *)(g_base + RVA_CAM_TARGET_TYPEBIT);
        if (b && (g_camForce || obj_has_typebit(b, bit))) { InterlockedIncrement(&cam_target_swaps); return b; }
    }
    return t;
}
static NpcUpdate_t npc_update_tramp;
static volatile LONG update_calls, update_buddy;
static XInputGetState_t xi_direct;   // real XInputGetState, for our own polling

void coop_log(const char *fmt, ...);
static void *find_buddy(void);
static void drive_buddy(void *npc);

static int g_driveAfter = 1;
static char g_throwRT[32] = "brick", g_throwRB[32] = "bottle";
static char g_crouchDem[32] = "crouch";   // ini CrouchDemeanor: demeanor set by L3 (untested guess: crouch / sneak / stealth)
// companion's own bag: RT and RB throws use it up (the game itself never runs out); BagMax in the .ini, 0 = unlimited
static int g_bagMax = 5, g_bagRT = 5, g_bagRB = 5;
static int camera_basis(float *fwd, float *right);
static int pad2_get(XSTATE *out);
static uint64_t sid64(const char *s);
static char g_disableList[256] = "follow,explore,lead,wander,heel";
static void *g_maskFor;          // buddy pointer the mask was built for
static uint64_t g_disableMask;   // skill bits to clear on the buddy every frame
static uint64_t g_actionMask;    // her combat skills (close range, buddy combat, throw): off, except for a moment after an X / RT / RB press
static LONGLONG g_actionUntil;   // QPC time until which the action skills stay on

static int name_matches_list(const char *name) {
    char lname[96]; int i = 0;
    for (; name[i] && i < 95; i++) lname[i] = (char)tolower((unsigned char)name[i]);
    lname[i] = 0;
    char list[256]; strncpy(list, g_disableList, sizeof list - 1); list[sizeof list - 1] = 0;
    for (char *tok = strtok(list, ", "); tok; tok = strtok(NULL, ", "))
        if (*tok && strstr(lname, tok)) return 1;
    return 0;
}

// Build the set of the buddy's autonomous-movement skills (registry at npc+0x30F0: +8 -> array of skill
// descriptors, name string at +0x70; npc-disable-skill accepts indices 0..0x39).
static void build_disable_mask(void *npc) {
    g_maskFor = npc; g_disableMask = 0; g_actionMask = 0;
    void *reg = *(void **)((uint8_t *)npc + 0x30F0);
    if (!reg) return;
    void **arr = *(void ***)((uint8_t *)reg + 8);
    if (!arr) return;
    char line[2048]; int n = 0;
    for (int i = 0; i < 0x3A && i < 64; i++) {
        void *d = arr[i]; if (!d) continue;
        const char *name = *(const char **)((uint8_t *)d + 0x70);
        if (!name) continue;
        int dis = name_matches_list(name);
        char ln[96]; int k = 0; for (; name[k] && k < 95; k++) ln[k] = (char)tolower((unsigned char)name[k]); ln[k] = 0;
        int act = !dis && (strstr(ln, "closerange") || strstr(ln, "buddycombat") || strstr(ln, "buddythrow"));
        if (act) g_actionMask |= 1ull << i;
        if (dis) g_disableMask |= 1ull << i;
        n += snprintf(line + n, sizeof line - n, " %d:%s%s", i, name, dis ? "*" : act ? "+" : "");
        if (n > 1900) break;
    }
    coop_log("buddy skills (* = disabled while coop is on, + = only right after X / RT / RB):%s", line);
}

// Follow/Explore/Lead bits that were on before coop cleared them (put back for the AI follow mode)
static void *g_origFor; static uint64_t g_origBits;
static void suppress_buddy_ai(void *npc) {
    if (npc != g_maskFor) build_disable_mask(npc);
    void *en = *(void **)((uint8_t *)npc + 0x3110);
    if (!en || !(g_disableMask | g_actionMask)) return;
    uint64_t *bits = (uint64_t *)((uint8_t *)en + 8);
    if (npc != g_origFor) { g_origFor = npc; g_origBits = *bits & g_disableMask; if (!g_origBits) g_origBits = g_disableMask; }
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    if (t.QuadPart < g_actionUntil) *bits = (*bits & ~g_disableMask) | g_actionMask;   // she may fight / throw now
    else *bits &= ~(g_disableMask | g_actionMask);
}
// Y / Triangle: give the companion back to her own follow AI (she walks to Joel the game's way,
// water and scripted passages included) until player 2 touches the left stick again.
static volatile int g_aiFollow;
static LONGLONG g_aiFollowAt;   // when Triangle turned it on: the stick is ignored for a moment (a resting stick or drift cancelled it at once)
static void restore_buddy_ai(void *npc) {
    void *en = *(void **)((uint8_t *)npc + 0x3110);
    if (en && npc == g_origFor) *(uint64_t *)((uint8_t *)en + 8) |= g_origBits;
}
static void ai_follow_tick(void *npc, int *keep) {
    XSTATE P; *keep = 1;
    if (!pad2_get(&P)) return;
    float x = P.Gamepad.sThumbLX / 32767.0f, y = P.Gamepad.sThumbLY / 32767.0f;
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    float need = g_deadzone > 0.5f ? g_deadzone : 0.5f;   // a clear push, not drift
    if (t.QuadPart - g_aiFollowAt > g_qpf.QuadPart / 2 && sqrtf(x * x + y * y) >= need) { g_aiFollow = 0; *keep = 0; coop_log("AI follow off: player 2 took the stick back"); return; }
    restore_buddy_ai(npc);
}

// --- every NPC seen by Npc::Update this second (game thread only)
#define MAXNPC 96
typedef struct { void *npc; uint64_t sid; float pos[3]; uint8_t faction; LONGLONG seen; } NpcSeen;
static NpcSeen g_npcs[MAXNPC];
static void npc_seen(void *npc) {
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    int slot = -1;
    for (int i = 0; i < MAXNPC; i++) {
        if (g_npcs[i].npc == npc) { slot = i; break; }
        if (slot < 0 && (!g_npcs[i].npc || t.QuadPart - g_npcs[i].seen > g_qpf.QuadPart)) slot = i;
    }
    if (slot < 0) return;
    const float *p = (const float *)((uint8_t *)npc + 0x1B0);
    NpcSeen *e = &g_npcs[slot];
    e->npc = npc; e->sid = *(uint64_t *)((uint8_t *)npc + 0xB8); e->faction = *(uint8_t *)((uint8_t *)npc + 0x288);
    e->pos[0] = p[0]; e->pos[1] = p[1]; e->pos[2] = p[2]; e->seen = t.QuadPart;
}
static int npc_is_dead(void *npc) {   // Npc vtable +0xE08 (used by npc-alive?)
    typedef char (*IsDead_t)(void *);
    return ((IsDead_t)((*(void ***)npc)[0xE08 / 8]))(npc) != 0;
}
// nearest living NPC of another faction than the companion, within maxDist metres (game thread)
static NpcSeen *nearest_enemy(void *buddy, float maxDist) {
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    uint8_t bf = *(uint8_t *)((uint8_t *)buddy + 0x288);
    const float *bp = (const float *)((uint8_t *)buddy + 0x1B0);
    NpcSeen *best = NULL; float bestD = maxDist * maxDist;
    for (int i = 0; i < MAXNPC; i++) {
        NpcSeen *e = &g_npcs[i];
        if (!e->npc || e->npc == buddy || t.QuadPart - e->seen > g_qpf.QuadPart / 2) continue;
        if (e->faction == bf || !e->sid) continue;
        float dx = e->pos[0] - bp[0], dy = e->pos[1] - bp[1], dz = e->pos[2] - bp[2], d = dx * dx + dy * dy + dz * dz;
        if (d < bestD && !npc_is_dead(e->npc)) { bestD = d; best = e; }
    }
    return best;
}
// --- pickups near the companion (process manager walk, like count-ammo-pickups-within-region)
#define RVA_PROC_ITERATE   0x1F5D2A8   // (procMgr, root, callback(proc, ctx) -> bool, ctx, byte)
#define RVA_PROC_MGR       0x6433198
#define RVA_IS_KIND_OF     0x1FE9930   // (type bitset = *(proc+0x50), sid) -> bool
#define RVA_AS_PICKUP      0x170E7EC   // (proc) -> pickup object or NULL
#define RVA_BF_WORLD_LOC   0x1F120AC   // (BoundFrame*, Locator* out) -> Locator*
#define RVA_NATIVE_APPLY_PICKUP 0x19CB32C   // player-apply-pickup (pickup)
typedef struct { float c[3]; float r2; void *found[8]; uint64_t sids[8]; int n; uint64_t kind; } PickScan;
static char pick_cb(void *proc, PickScan *ps) {
    if (ps->n >= 8) return 0;
    if (!((char (*)(void *, uint64_t))(g_base + RVA_IS_KIND_OF))(*(void **)((uint8_t *)proc + 0x50), ps->kind)) return 1;
    void *pk = ((void *(*)(void *))(g_base + RVA_AS_PICKUP))(proc);
    if (!pk) return 1;
    __attribute__((aligned(16))) float loc[8];
    float *w = ((float *(*)(void *, float *))(g_base + RVA_BF_WORLD_LOC))((uint8_t *)pk + 0x180, loc);
    float dx = w[0] - ps->c[0], dy = w[1] - ps->c[1], dz = w[2] - ps->c[2];
    if (dx * dx + dy * dy + dz * dz <= ps->r2) { ps->found[ps->n] = proc; ps->sids[ps->n] = *(uint64_t *)((uint8_t *)proc + 0xB8); ps->n++; }
    return 1;
}
static void buddy_pickup_for_player(void *buddy) {   // game thread
    void *mgr = *(void **)(g_base + RVA_PROC_MGR);
    if (!mgr) return;
    const float *bp = (const float *)((uint8_t *)buddy + 0x1B0);
    PickScan ps; memset(&ps, 0, sizeof ps);
    ps.c[0] = bp[0]; ps.c[1] = bp[1]; ps.c[2] = bp[2]; ps.r2 = 2.5f * 2.5f; ps.kind = sid64("ProcessPickup");
    ((void (*)(void *, void *, void *, void *, char))(g_base + RVA_PROC_ITERATE))(mgr, *(void **)((uint8_t *)mgr + 0x1C0), (void *)pick_cb, &ps, 0);
    coop_log("pickup scan: %d pickup(s) within 2.5 m of the companion", ps.n);
    // same steps as player-apply-pickup, but with the object pointer (most pickups have no name)
    void *pl = ((void *(*)(void *))(g_base + 0x3D5F10))(g_base + 0x5ECAA80);
    if (!pl) return;
    for (int i = 0; i < ps.n; i++) {
        uint8_t *obj = ps.found[i];
        void **owner = *(void ***)(obj + 0x5A8);
        if (owner) {   // tell the pickup's owner who took it
            __attribute__((aligned(16))) uint8_t h[16];
            ((void *(*)(void *, void *))(g_base + 0x3EFA10))(h, pl);
            ((void (*)(void *, void *))((*(void ***)owner)[0xD0 / 8]))(owner, h);
        }
        void **inv = *(void ***)((uint8_t *)pl + 0x31B8);
        if (inv) ((void (*)(void *, void *, void *, void *, void *, char, char))((*(void ***)inv)[0x1C0 / 8]))(inv, obj, NULL, NULL, NULL, 0, 0);
        coop_log("  given to Joel: pickup %p sid %016llx", (void *)obj, (unsigned long long)ps.sids[i]);
    }
}
#define RVA_NATIVE_THROW_AT_NPC 0x1529B08   // npc-buddy-request-throw-at-npc (npc, target npc, item, float 10..30, bool, bool)
#define RVA_NATIVE_MELEE_TEST   0x152BD20   // npc-debug-only-buddy-melee-test (npc, target npc): sets the buddy melee target
// enemy closest to player 2's camera direction (within 35 degrees and maxDist metres); NULL if none
static NpcSeen *aimed_enemy(void *buddy, float maxDist) {
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    uint8_t bf = *(uint8_t *)((uint8_t *)buddy + 0x288);
    const float *bp = (const float *)((uint8_t *)buddy + 0x1B0);
    float fx = sinf(g_p2Yaw), fz = cosf(g_p2Yaw);   // world yaw = atan2(x, z)
    NpcSeen *best = NULL; float bestCos = cosf(35.0f * 3.14159265f / 180.0f);
    for (int i = 0; i < MAXNPC; i++) {
        NpcSeen *e = &g_npcs[i];
        if (!e->npc || e->npc == buddy || t.QuadPart - e->seen > g_qpf.QuadPart / 2) continue;
        if (e->faction == bf || !e->sid) continue;
        float dx = e->pos[0] - bp[0], dz = e->pos[2] - bp[2], d = sqrtf(dx * dx + dz * dz);
        if (d < 0.5f || d > maxDist) continue;
        float c = (dx * fx + dz * fz) / d;
        if (c > bestCos && !npc_is_dead(e->npc)) { bestCos = c; best = e; }
    }
    return best;
}
static void buddy_throw(void *npc, const char *item) {
    { LARGE_INTEGER t; QueryPerformanceCounter(&t); g_actionUntil = t.QuadPart + g_qpf.QuadPart * 4; }   // her throw skill runs it
    int *bag = item == g_throwRT ? &g_bagRT : &g_bagRB;
    if (g_bagMax > 0 && *bag <= 0) { coop_log("throw %s: bag empty", item); return; }
    // LT / L2 held: throw where player 2's camera looks, else at the nearest enemy
    XSTATE P; int aim = pad2_get(&P) && P.Gamepad.bLeftTrigger > 100;
    NpcSeen *en = aim ? aimed_enemy(npc, 25.0f) : nearest_enemy(npc, 25.0f);
    if (g_bagMax > 0 && en) { (*bag)--; coop_log("bag: %s %d left", item, *bag); }   // point throws do nothing out of combat: free
    if (en) {
        float dist = 20.0f; uint32_t distBits; memcpy(&distBits, &dist, 4);
        uint64_t argv[6] = { g_buddySid, en->sid, sid64(item), distBits, 0, 0 }, ret = 0;
        ((Native_t)(g_base + RVA_NATIVE_THROW_AT_NPC))(&ret, 6, argv, NULL);
        coop_log("throw %s at enemy %016llx (faction %d) ret=%llu", item, (unsigned long long)en->sid, en->faction, ret);
        return;
    }
    float fwd[3], right[3];
    const float *pos = (const float *)((uint8_t *)npc + 0x1B0);
    __attribute__((aligned(16))) float target[4] = { pos[0], pos[1], pos[2], 1.0f };
    if (camera_basis(fwd, right)) { target[0] += fwd[0] * 12.0f; target[2] += fwd[2] * 12.0f; }
    else { target[2] += 12.0f; }
    float dist = 20.0f; uint32_t distBits; memcpy(&distBits, &dist, 4);
    uint64_t argv[5] = { g_buddySid, (uint64_t)(uintptr_t)target, sid64(item), distBits, 0 }, ret = 0;
    ((Native_t)(g_base + RVA_NATIVE_BUDDY_THROW_AT))(&ret, 5, argv, NULL);
    coop_log("throw %s at (%.1f %.1f %.1f) ret=%llu", item, target[0], target[1], target[2], ret);
}

static void buddy_actions(void *npc) {
    static WORD prevButtons; static BYTE prevRT;
    XSTATE P; if (!pad2_get(&P)) return;
    WORD b = P.Gamepad.wButtons; BYTE rt = P.Gamepad.bRightTrigger;
    g_p2Aim = P.Gamepad.bLeftTrigger > 100;   // LT / L2: aim throws with the camera (cross drawn by the compositor)
    if (rt > 160 && prevRT <= 160) buddy_throw(npc, g_throwRT);
    if ((b & 0x0200) && !(prevButtons & 0x0200)) buddy_throw(npc, g_throwRB);   // RB / R1
    if ((b & 0x2000) && !(prevButtons & 0x2000)) buddy_pickup_for_player(npc);   // B / Circle: pick up nearby items for Joel
    if ((b & 0x0040) && !(prevButtons & 0x0040)) {   // L3 (left stick click): crouch on/off via her demeanor
        // npc-get-demeanor 0x1530EC4 (npc) / npc-set-demeanor 0x153F754 (npc, demeanor symbol)
        static int crouched; static uint64_t before;
        uint64_t ret = 0, argv[2] = { g_buddySid, 0 };
        if (!crouched) { ((Native_t)(g_base + 0x1530EC4))(&before, 1, argv, NULL); argv[1] = sid64(g_crouchDem); }
        else argv[1] = before ? before : sid64("ambient");
        ((Native_t)(g_base + 0x153F754))(&ret, 2, argv, NULL);
        crouched = !crouched;
        coop_log("crouch %s (demeanor %s, previous %016llx) ret=%llu", crouched ? "ON" : "off", crouched ? g_crouchDem : "previous", (unsigned long long)before, (unsigned long long)ret);
    }
    if ((b & 0x8000) && !(prevButtons & 0x8000)) {                              // Y / Triangle: her AI walks to Joel
        g_aiFollow = !g_aiFollow;
        if (g_aiFollow) { LARGE_INTEGER t; QueryPerformanceCounter(&t); g_aiFollowAt = t.QuadPart; restore_buddy_ai(npc); }
        coop_log("AI follow %s (Triangle)", g_aiFollow ? "ON: she walks to Joel" : "off");
    }
    if ((b & 0x4000) && !(prevButtons & 0x4000)) {                              // X / Square: jump on the nearest enemy
        { LARGE_INTEGER t; QueryPerformanceCounter(&t); g_actionUntil = t.QuadPart + g_qpf.QuadPart * 4; }   // her melee skills run it
        NpcSeen *en = nearest_enemy(npc, 6.0f);
        if (en) {
            uint64_t argv[2] = { g_buddySid, en->sid }, ret = 0;
            ((Native_t)(g_base + RVA_NATIVE_MELEE_TEST))(&ret, 2, argv, NULL);
            coop_log("melee target -> %016llx (faction %d)", (unsigned long long)en->sid, en->faction);
        } else coop_log("melee: no enemy within 6 m");
    }
    if ((b & 0x0020) && !(prevButtons & 0x0020) && g_splitMode) {               // BACK / SHARE: split screen on/off
        split_set(!g_splitOn);
    } else if ((b & 0x0020) && !(prevButtons & 0x0020)) {                       // BACK / SHARE: camera on companion
        g_camOnBuddy = !g_camOnBuddy;
        if (g_camOnBuddy) p2cam_reset();
        uint32_t bit = *(uint32_t *)(g_base + RVA_CAM_TARGET_TYPEBIT);
        coop_log("camera on companion: %s (companion passes camera type check: %d)", g_camOnBuddy ? "ON" : "OFF", obj_has_typebit(npc, bit));
    }
    if (g_camOnBuddy || g_altFrames) {   // right stick of pad 2 turns the companion's camera
        static LARGE_INTEGER last; LARGE_INTEGER now; QueryPerformanceCounter(&now);
        float dt = last.QuadPart ? (float)(now.QuadPart - last.QuadPart) / (float)g_qpf.QuadPart : 0.f;
        if (dt > 0.1f) dt = 0.1f;
        last = now;
        float rx = P.Gamepad.sThumbRX / 32768.0f, ry = P.Gamepad.sThumbRY / 32768.0f;
        if (fabsf(rx) > g_deadzone) g_p2Yaw = g_p2Yaw - rx * g_camYawSpeed * dt;
        if (fabsf(ry) > g_deadzone) {
            float p = g_p2Pitch + (g_p2InvertY ? -ry : ry) * g_camPitchSpeed * dt;
            if (p > 0.95f) p = 0.95f;
            if (p < -1.10f) p = -1.10f;
            g_p2Pitch = p;
        }
    }
    prevButtons = b; prevRT = rt;
}

static volatile LONG g_dumpReq;
static void split_dump(void) {
    uint8_t *b = g_base;
    { LARGE_INTEGER t; QueryPerformanceCounter(&t);
      for (int i = 0; i < MAXNPC; i++) if (g_npcs[i].npc && t.QuadPart - g_npcs[i].seen < g_qpf.QuadPart)
        coop_log("  npc %p sid %016llx faction %d pos (%.1f %.1f %.1f)%s", g_npcs[i].npc, (unsigned long long)g_npcs[i].sid, g_npcs[i].faction,
                 g_npcs[i].pos[0], g_npcs[i].pos[1], g_npcs[i].pos[2], g_npcs[i].npc == g_lastBuddy ? " <- companion" : ""); }
    int *mode = (int *)(b + 0x38DA770);
    coop_log("split dump: mode=%d override=%d configured=%d splitflag(+e0)=%d hackcam(+270)=%d", mode[0], mode[1], mode[2], *(int *)(b + 0x38DA850), *(uint8_t *)(b + 0x38DA9E0));
    for (int i = 0; i < 2; i++) {
        uint64_t *cm = (uint64_t *)(b + 0x4729AA8 + i * 16);
        uint64_t *ph = (uint64_t *)(b + 0x5ECAA80 + i * 16);
        void *cmo = (cm[0] && cm[1]) ? *(void **)(cm[0] + 8) : NULL;
        typedef void *(*GetPlayer_t)(void *);
        void *pl = ((GetPlayer_t)(b + 0x3D5F10))(ph);
        float *sv = (float *)(b + 0x3BD7710 + i * 0x420 + 0x340);
        coop_log("  screen %d: cammgr handle=%llx/%llx obj=%p | player handle=%llx/%llx obj=%p | view cam pos=(%.2f %.2f %.2f)",
                 i, cm[0], cm[1], cmo, ph[0], ph[1], pl, sv[0], sv[1], sv[2]);
    }
}
static void hk_NpcUpdate(void *npc) {
    if (g_dumpReq) { g_dumpReq = 0; split_dump(); }
    npc_seen(npc);
    InterlockedIncrement(&update_calls);
    if (g_driveAfter) npc_update_tramp(npc);   // let the AI decide first, then override it
    if (g_enableDrive) {
        // refresh the buddy pointer from the game's NPC manager twice a second (same context as the
        // script natives we call, which do the same lookup); otherwise compare only
        static LARGE_INTEGER lastLookup;
        LARGE_INTEGER t; QueryPerformanceCounter(&t);
        if ((t.QuadPart - lastLookup.QuadPart) * 1000 / g_qpf.QuadPart >= 500) {
            lastLookup = t;
            void *mgr = *(void **)(g_base + RVA_NPC_LOOKUP_MGR);
            if (mgr) {
                // first companion of the list that exists right now
                char list[256]; strncpy(list, g_buddyList, sizeof list - 1); list[sizeof list - 1] = 0;
                void *found = NULL; uint64_t foundSid = 0; const char *foundName = NULL;
                for (char *tok = strtok(list, ", "); tok && !found; tok = strtok(NULL, ", ")) {
                    uint64_t sid = sid64(tok);
                    void *p2 = npc_lookup(mgr, sid, 0);
                    if (p2) { found = p2; foundSid = sid; foundName = tok; }
                }
                if (found && foundSid != g_buddySid) {
                    g_buddySid = foundSid; strncpy(g_buddy, foundName, sizeof g_buddy - 1);
                    coop_log("player 2 now controls: %s", g_buddy);
                }
                g_lastBuddy = found;
                if (!found) g_posValid = 0;
            }
        }
        void *buddy = g_lastBuddy;
        if (buddy && buddy == npc) {
            typedef void *(*GetPlayer_t)(void *);
            void *pl = ((GetPlayer_t)(g_base + 0x3D5F10))(g_base + 0x5ECAA80);
            const float *bp = (const float *)((uint8_t *)npc + 0x1B0);
            if (pl) {
                const float *pp = (const float *)((uint8_t *)pl + 0x1B0);
                int ok = 1;
                for (int i = 0; i < 3; i++) if (!isfinite(bp[i]) || !isfinite(pp[i]) || fabsf(bp[i]) > 20000.f || fabsf(pp[i]) > 20000.f) ok = 0;
                if (ok) {
                    for (int i = 0; i < 3; i++) { g_buddyPos[i] = bp[i]; g_playerPos[i] = pp[i]; }
                    LARGE_INTEGER t2; QueryPerformanceCounter(&t2); g_posStamp = t2.QuadPart; g_posValid = 1;
                } else g_posValid = 0;
            }
            InterlockedIncrement(&update_buddy); int keep = 0; if (g_aiFollow) ai_follow_tick(npc, &keep); if (!keep) { suppress_buddy_ai(npc); drive_buddy(npc); } buddy_actions(npc); }
    }
    if (!g_driveAfter) npc_update_tramp(npc);
}

// 14-byte absolute jump: jmp [rip+0]; dq target
static void write_absjmp(uint8_t *at, void *target) {
    at[0] = 0xFF; at[1] = 0x25; *(uint32_t *)(at + 2) = 0; *(uint64_t *)(at + 6) = (uint64_t)(uintptr_t)target;
}

// Called by the asm thunk with the original args; returns the position pointer SetupCamera should use.
static __attribute__((aligned(16))) float rc_buf[16][4];
static volatile LONG rc_bufIdx;
const float *rc_adjust(void *rc, const float *pos, uintptr_t ret) {
    (void)rc;
    InterlockedIncrement(&rc_calls);
    uintptr_t rva = ret - (uintptr_t)g_base;
    for (int i = 0; i < 16; i++) {
        if (rc_callers[i] == rva) { InterlockedIncrement(&rc_callerCount[i]); break; }
        if (!rc_callers[i]) { rc_callers[i] = rva; rc_callerCount[i] = 1; break; }
    }
    if (!g_camOnBuddy || !g_posValid || g_camForce) return pos;
    if (rva < RVA_RENDER_MAIN_FN_LO || rva >= RVA_RENDER_MAIN_FN_HI) return pos;
    LONG k = InterlockedIncrement(&rc_bufIdx) & 15;
    float *o = rc_buf[k];
    o[0] = pos[0] + (g_buddyPos[0] - g_playerPos[0]);
    o[1] = pos[1] + (g_buddyPos[1] - g_playerPos[1]);
    o[2] = pos[2] + (g_buddyPos[2] - g_playerPos[2]);
    o[3] = pos[3];
    InterlockedIncrement(&rc_shifted);
    return o;
}
extern void rc_thunk(void);
__asm__(
    ".globl rc_thunk\n"
    "rc_thunk:\n"
    "  push %rcx\n  push %rdx\n  push %r8\n  push %r9\n"
    "  sub $0x28, %rsp\n"
    "  mov 0x48(%rsp), %r8\n"            /* original return address */
    "  call rc_adjust\n"
    "  add $0x28, %rsp\n"
    "  pop %r9\n  pop %r8\n  pop %rdx\n  pop %rcx\n"
    "  mov %rax, %rdx\n"
    "  jmp *g_rcTramp(%rip)\n");

__attribute__((unused)) static int hook_rendercam(void) {
    uint8_t *fn = g_base + RVA_RENDERCAM_SETUP;
    if (memcmp(fn, RENDERCAM_PROLOGUE, 15)) return 0;
    uint8_t *tramp = VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tramp) return 0;
    memcpy(tramp, fn, 15);
    write_absjmp(tramp + 15, fn + 15);
    g_rcTramp = tramp;
    DWORD old;
    VirtualProtect(fn, 15, PAGE_EXECUTE_READWRITE, &old);
    write_absjmp(fn, (void *)rc_thunk);
    fn[14] = 0x90;
    VirtualProtect(fn, 15, old, &old);
    FlushInstructionCache(GetCurrentProcess(), fn, 15);
    return 1;
}


// --- camera on the companion: the main view's render camera (screen 0) is moved to the companion just
// before the engine installs it, keeping the camera's offset from Joel and adding a yaw the player 2
// controls with the right stick.
typedef uint64_t (*SetRC_t)(unsigned idx, void *cam);
static SetRC_t setrc_tramp;
static __attribute__((aligned(64))) uint8_t g_rcCopy[0x400];
static volatile LONG setrc_calls, setrc_moved;
static void rot_y(float *v, float c, float s) { float x = v[0], z = v[2]; v[0] = x * c + z * s; v[2] = -x * s + z * c; }
static __attribute__((aligned(64))) uint8_t g_rcMain[0x400], g_rcCopy1[0x400];
static volatile LONG g_haveMain, g_splitCam, setrc_idx1;
// player 2's camera: its own yaw / pitch (right stick of pad 2), orbiting behind the companion's shoulders.
// Built from a copy of Joel's render camera (projection, near/far...) with the orientation and position replaced.
static void rot_axis(float *v, const float *k, float c, float s_) {   // Rodrigues, k unit
    float kv[3] = { k[1]*v[2] - k[2]*v[1], k[2]*v[0] - k[0]*v[2], k[0]*v[1] - k[1]*v[0] };
    float d = k[0]*v[0] + k[1]*v[1] + k[2]*v[2];
    for (int i = 0; i < 3; i++) v[i] = v[i]*c + kv[i]*s_ + k[i]*d*(1 - c);
}
static void make_buddy_cam(const void *src, uint8_t *dst) {
    memcpy(dst, src, 0x3d0);
    float *b[3] = { (float *)(dst + 0x310), (float *)(dst + 0x320), (float *)(dst + 0x330) };
    float sg = g_lookSign;   // which way +0x330 points (measured on Joel's camera)
    float L[3] = { sg * b[2][0], sg * b[2][1], sg * b[2][2] };
    float yawJ = atan2f(L[0], L[2]);
    float ly = L[1] > 1 ? 1 : (L[1] < -1 ? -1 : L[1]);
    float pitchJ = asinf(ly);
    // 1. pitch: rotate around the horizontal axis perpendicular to the look direction
    float hl = sqrtf(L[0]*L[0] + L[2]*L[2]);
    if (hl > 1e-4f) {
        float A[3] = { L[2] / hl, 0, -L[0] / hl };
        float dp = g_p2Pitch - pitchJ;
        float t[3] = { L[0], L[1], L[2] };
        rot_axis(t, A, cosf(dp), sinf(dp));
        float want = g_p2Pitch, got = asinf(t[1] > 1 ? 1 : (t[1] < -1 ? -1 : t[1]));
        if (fabsf(got - want) > 0.05f) dp = -dp;   // axis handedness: rotate the other way
        float c = cosf(dp), sn = sinf(dp);
        for (int i = 0; i < 3; i++) rot_axis(b[i], A, c, sn);
    }
    // 2. yaw around world up
    float dy = g_p2Yaw - yawJ, c = cosf(dy), sn = sinf(dy);
    for (int i = 0; i < 3; i++) rot_y(b[i], c, sn);
    L[0] = sg * b[2][0]; L[1] = sg * b[2][1]; L[2] = sg * b[2][2];
    float *pos = (float *)(dst + 0x340);
    pos[0] = g_buddyPos[0] - L[0] * g_p2Dist;
    pos[1] = g_buddyPos[1] + g_p2Height - L[1] * g_p2Dist;
    pos[2] = g_buddyPos[2] - L[2] * g_p2Dist;
    ((void (*)(void *, void *))(g_base + RVA_RENDERCAM_UPDATE))(dst, NULL);
}
static int pos_fresh(void) {
    if (!g_posValid) return 0;
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    return (t.QuadPart - g_posStamp) < g_qpf.QuadPart / 4;   // updated in the last 250 ms
}
// --- DLSS history reset while frames alternate between two cameras (Streamline slSetConstants)
#define RVA_SL_SETCONSTANTS_PTR 0x48D8710   // game's pointer to sl.interposer!slSetConstants
typedef int (*SlSetConstants_t)(void *constants, void *frame, void *viewport);
static SlSetConstants_t sl_orig;
static volatile LONG sl_calls, sl_resets;
static int g_slResetOff = 447;   // sl::Constants::reset (char) — checked against the log dump
static int sl_wrap(void *c, void *frame, void *vp) {
    LONG n = InterlockedIncrement(&sl_calls);
    if (n == 30 && c) {   // one dump to check the layout
        uint8_t *b = c; char hex[128]; int q = 0;
        for (int i = 436; i < 456; i++) q += snprintf(hex + q, sizeof hex - q, "%02x ", b[i]);
        coop_log("sl constants @436: %s (size field %llu)", hex, (unsigned long long)*(uint64_t *)(b + 24));
    }
    if (g_altFrames && c && g_slResetOff > 0) { ((uint8_t *)c)[g_slResetOff] = 1; InterlockedIncrement(&sl_resets); }
    return sl_orig(c, frame, vp);
}
static void sl_install(void) {
    void **pp = (void **)(g_base + RVA_SL_SETCONSTANTS_PTR);
    if (*pp && *pp != (void *)sl_wrap) { sl_orig = (SlSetConstants_t)*pp; *pp = (void *)sl_wrap; coop_log("slSetConstants wrapped (orig %p)", sl_orig); }
}
// --- wider field of view in split screen (each half shows the centre of a full frame)
// RenderCamera+0x350..0x35C feed the projection (RenderCamera::UpdateMatrices -> 0x1F0B500). The field that is
// the vertical FOV (radians) is +0x354; FOVOFF forces another field.
static float g_splitFov = 1.70f;        // ini SplitFov (x100), command FOV n
static int g_fovOff = -1;               // -1 = auto
static int fov_field(const uint8_t *cam) {
    if (g_fovOff >= 0) return g_fovOff;
    static int logged;
    const float *f = (const float *)(cam + 0x350);
    if (logged < 3) { logged++; coop_log("camera 0x350..0x35C = %.4f %.4f %.4f %.4f", f[0], f[1], f[2], f[3]); }
    // measured 05/12: 0x350 = 1/aspect (0.5625), 0x354 = vertical FOV in radians (1.3032), 0x358 = near, 0x35C = far
    return (f[1] > 0.2f && f[1] < 2.6f) ? 0x354 : 0;
}
static void widen_fov(uint8_t *cam) {
    if (g_splitFov == 1.0f) return;
    int off = fov_field(cam); if (!off) return;
    float *v = (float *)(cam + off);
    float t = tanf(*v * 0.5f) * g_splitFov;           // widen the half-angle tangent
    *v = 2.0f * atanf(t);
    ((void (*)(void *, void *))(g_base + RVA_RENDERCAM_UPDATE))(cam, NULL);
}
static __attribute__((aligned(64))) uint8_t g_rcJoel[0x400];
static volatile LONG g_syncDup, g_syncSkip;
static uint64_t hk_SetRenderCamera(unsigned idx, void *cam) {
    InterlockedIncrement(&setrc_calls);
    if (idx == 0) sl_install();
    if (idx == 0 && g_splitInstallReq) { g_splitInstallReq = 0; if (split_install()) g_splitCompose = 1; }
    if (idx == 0 && g_rsbPending) {   // SetRenderSettingBool(unused, sid, value)
        g_rsbPending = 0;
        ((void (*)(void *, uint64_t, int))(g_base + 0x1F02EA8))(NULL, g_rsbSid, g_rsbVal);
        coop_log("render setting %016llx = %d", (unsigned long long)g_rsbSid, g_rsbVal);
    }
    if (idx == 0 && g_taskPending) {   // frame setup runs every frame, also on menus
        g_taskPending = 0;
        void **st = (void **)(g_base + 0x480AD68);   // smoke-test state, not allocated in the retail game
        if (!*st) *st = VirtualAlloc(NULL, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        uint8_t *dm = *(uint8_t **)(g_base + 0x475D678);   // dev menu
        void *root = dm ? *(void **)(dm + 0xB0) : NULL;
        coop_log("play task: %s (state %p, menu root %p)", g_taskCmd, *st, root);
        if (*st && root) ((void (*)(const char *, int))(g_base + RVA_PLAY_TASK_RAW))(g_taskCmd, 0);
    }
    if (idx == 0 && cam) { memcpy(g_rcMain, cam, 0x3d0); g_haveMain = 1; if (g_posValid) measure_joel_look(cam); }
    if (idx == 1) InterlockedIncrement(&setrc_idx1);
    // which view this frame is: tied to the Present counter (+ the render latency in presents), so the compositor
    // and the camera always agree, even after pauses or loading screens
    static int view;
    if (idx == 0) {
        // frame sync diagnostics: how often two frames are prepared between two Presents, or none
        static LONG lastC; static int tidLogged; LONG c = split_presents();
        if (g_splitLive) { if (c == lastC) InterlockedIncrement(&g_syncDup); else if (c > lastC + 1) InterlockedAdd(&g_syncSkip, c - lastC - 1); }
        lastC = c;
        if (!tidLogged && g_splitLive) { tidLogged = 1; coop_log("frame sync: SetRenderCamera thread %lu", GetCurrentThreadId()); }
        g_splitLive = g_altFrames && pos_fresh();
        // strict alternation per prepared frame (k); the compositor finds which frame it is showing from the
        // usual gap d between the Present counter and k (most frequent value of the last 32 frames), so a
        // late or early Present no longer sends a frame to the wrong half
        static LONG k, ring[32]; static int ri;
        k++;
        ring[ri++ & 31] = c - k;
        { LONG best = ring[0]; int bestN = 0;
          for (int i = 0; i < 32; i++) { int nn = 0; for (int j = 0; j < 32; j++) nn += ring[j] == ring[i]; if (nn > bestN) { bestN = nn; best = ring[i]; } }
          if (best != g_splitD - g_splitLat) { static int nlog; if (nlog++ < 40) coop_log("frame sync: gap now %ld (seen %d/32)", best, bestN); }
          g_splitD = best + g_splitLat; }
        view = g_splitLive ? (int)(k & 1) : 0;
    }
    if (idx == 0 && cam && g_splitLive && view) {   // every other frame from the companion
        make_buddy_cam(cam, g_rcCopy);
        if (!g_splitLayout) widen_fov(g_rcCopy);
        cam = g_rcCopy;
    } else if (idx == 0 && cam && g_splitLive && !g_splitLayout && g_splitFov != 1.0f) {   // Joel's frame, wider
        typedef void (*RcCopy_t)(void *dst, const void *src);
        ((RcCopy_t)(g_base + 0x11D9410))(g_rcJoel, cam);
        widen_fov(g_rcJoel);
        cam = g_rcJoel;
    } else if (idx == 0 && cam && g_camOnBuddy && pos_fresh() && !g_camForce) {
        make_buddy_cam(cam, g_rcCopy);
        InterlockedIncrement(&setrc_moved);
        cam = g_rcCopy;
    } else if (idx == 1 && g_splitCam && g_haveMain && pos_fresh()) {
        make_buddy_cam(g_rcMain, g_rcCopy1);     // screen 1 = the companion
        cam = g_rcCopy1;
    }
    uint64_t r = setrc_tramp(idx, cam);
    if (idx == 0 && cam && g_splitLive) {
        // per-view history: the engine just copied the other view's camera into s_prevRenderCamera[0];
        // put back this view's own previous camera so motion vectors stay small
        static __attribute__((aligned(64))) uint8_t last[2][0x400];
        static int have[2];
        int v = view;
        typedef void (*RcCopy_t)(void *dst, const void *src);
        RcCopy_t rccopy = (RcCopy_t)(g_base + 0x11D9410);
        if (have[v]) rccopy(g_base + 0x65821E0, last[v]);
        rccopy(last[v], cam); have[v] = 1;
    }
    return r;
}
static int hook_setrendercam(void) {
    uint8_t *fn = g_base + RVA_SET_RENDER_CAMERA;
    if (memcmp(fn, SETRC_PROLOGUE, 15)) return 0;
    uint8_t *tramp = VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tramp) return 0;
    memcpy(tramp, fn, 15);
    write_absjmp(tramp + 15, fn + 15);
    setrc_tramp = (SetRC_t)tramp; g_setrcHooked = 1;
    DWORD old;
    VirtualProtect(fn, 15, PAGE_EXECUTE_READWRITE, &old);
    write_absjmp(fn, (void *)hk_SetRenderCamera);
    fn[14] = 0x90;
    VirtualProtect(fn, 15, old, &old);
    FlushInstructionCache(GetCurrentProcess(), fn, 15);
    return 1;
}

static int hook_cam_target(void) {
    uint8_t *fn = g_base + RVA_CAM_GET_TARGET;
    if (memcmp(fn, CAM_TARGET_PROLOGUE, 15)) return 0;
    uint8_t *tramp = VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tramp) return 0;
    memcpy(tramp, fn, 15);
    write_absjmp(tramp + 15, fn + 15);
    cam_target_tramp = (CamTarget_t)tramp;
    DWORD old;
    VirtualProtect(fn, 15, PAGE_EXECUTE_READWRITE, &old);
    write_absjmp(fn, (void *)hk_CamTarget);
    fn[14] = 0x90;                          // pad the 15th byte
    VirtualProtect(fn, 15, old, &old);
    FlushInstructionCache(GetCurrentProcess(), fn, 15);
    return 1;
}

static int hook_npc_update(void) {
    uint8_t *fn = g_base + RVA_NPC_UPDATE;
    if (memcmp(fn, NPC_UPDATE_PROLOGUE, 14)) return 0;
    uint8_t *tramp = VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tramp) return 0;
    memcpy(tramp, fn, 14);                 // relocated prologue (position independent)
    write_absjmp(tramp + 14, fn + 14);     // back into the original
    npc_update_tramp = (NpcUpdate_t)tramp;
    DWORD old;
    VirtualProtect(fn, 14, PAGE_EXECUTE_READWRITE, &old);
    write_absjmp(fn, (void *)hk_NpcUpdate);
    VirtualProtect(fn, 14, old, &old);
    FlushInstructionCache(GetCurrentProcess(), fn, 14);
    return 1;
}

void coop_log(const char *fmt, ...) {
    char path[MAX_PATH]; snprintf(path, sizeof path, "%s\\tlou-coop.log", g_dir);
    FILE *f = fopen(path, "a"); if (!f) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(f, "%02d:%02d:%02d.%03d [t%lu] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, GetCurrentThreadId());
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f); fclose(f);
}

static uint64_t sid64(const char *s) {  // StringId64 = FNV-1a 64
    uint64_t h = 0xcbf29ce484222325ull;
    for (; *s; s++) { h ^= (uint8_t)*s; h *= 0x100000001b3ull; }
    return h;
}

static DWORD WINAPI hk_XInputGetState(DWORD user, XSTATE *st) {
    DWORD r = real_XInputGetState(user, st);
    if (user < 4) InterlockedIncrement(&xi_calls[user]);
    if ((int)user == g_driveUser) {
        if (r == ERROR_SUCCESS) { pad2 = *st; pad2_ok = 1; } else pad2_ok = 0;
    }
    if ((int)user == g_hideUser) { if (st) memset(st, 0, sizeof *st); return ERROR_DEVICE_NOT_CONNECTED; }
    return r;
}

static void *find_buddy(void) {
    void *mgr = *(void **)(g_base + RVA_NPC_LOOKUP_MGR);
    if (!mgr) return NULL;
    return npc_lookup(mgr, g_buddySid, 0);
}

static void quat_rotate(const float *q, const float *v, float *out) {
    // out = v + 2*cross(q.xyz, cross(q.xyz, v) + w*v)
    float tx = q[1]*v[2] - q[2]*v[1] + q[3]*v[0];
    float ty = q[2]*v[0] - q[0]*v[2] + q[3]*v[1];
    float tz = q[0]*v[1] - q[1]*v[0] + q[3]*v[2];
    out[0] = v[0] + 2.0f * (q[1]*tz - q[2]*ty);
    out[1] = v[1] + 2.0f * (q[2]*tx - q[0]*tz);
    out[2] = v[2] + 2.0f * (q[0]*ty - q[1]*tx);
}

static void *volatile g_lastCam;
__attribute__((unused)) static void dump_floats(const char *tag, const void *p, int from, int count) {
    if (!p) return;
    char buf[1024]; int n = 0;
    for (int i = 0; i < count && n < 1000; i++) {
        if (i % 4 == 0) n += snprintf(buf + n, sizeof buf - n, " |+%03x", from + i * 4);
        n += snprintf(buf + n, sizeof buf - n, " %.3f", ((const float *)((const uint8_t *)p + from))[i]);
    }
    coop_log("%s %p:%s", tag, p, buf);
}
// Camera direction, as computed by the script command camera-get-dir-through-reticle:
//   player = GetPlayer(&g_playerHandle); v = DirThroughReticle(*(player+0x3380), &out)
#define RVA_GET_PLAYER        0x3D5F10
#define RVA_PLAYER_HANDLE     0x5ECAA80
#define RVA_DIR_THRU_RETICLE  0x19A31E4
static int camera_basis(float *fwd, float *right) {
    typedef void *(*GetPlayer_t)(void *);
    typedef float *(*Dir_t)(void *, float *);
    void *player = ((GetPlayer_t)(g_base + RVA_GET_PLAYER))(g_base + RVA_PLAYER_HANDLE);
    if (!player) return 0;
    void *aim = *(void **)((uint8_t *)player + 0x3380);
    if (!aim) return 0;
    __attribute__((aligned(16))) float out[4] = {0};
    float *v = ((Dir_t)(g_base + RVA_DIR_THRU_RETICLE))(aim, out);
    if (!v) return 0;
    fwd[0] = v[0]; fwd[1] = 0; fwd[2] = v[2];
    float lf = sqrtf(fwd[0]*fwd[0] + fwd[2]*fwd[2]);
    if (lf < 1e-3f) return 0;
    fwd[0] /= lf; fwd[2] /= lf;
    if ((g_camOnBuddy || g_altFrames) && g_setrcHooked) { fwd[0] = sinf(g_p2Yaw); fwd[2] = cosf(g_p2Yaw); }
    g_lastCam = player;
    right[0] = -fwd[2]; right[1] = 0; right[2] = fwd[0];   // y-up; sign checked at runtime (FlipX)
    return 1;
}

static int pad2_get(XSTATE *out) {
    LARGE_INTEGER now; QueryPerformanceCounter(&now);
    if (now.QuadPart < vpadUntil) { *out = vpad; return 1; }
    if (!pad2_ok) return 0;
    *out = pad2; return 1;
}

static void drive_buddy(void *npc) {
    XSTATE P; if (!pad2_get(&P)) return;
    LARGE_INTEGER now; QueryPerformanceCounter(&now);
    if ((now.QuadPart - g_lastMove.QuadPart) * 1000 / g_qpf.QuadPart < g_minIntervalMs) return;
    g_lastMove = now;
    float x = P.Gamepad.sThumbLX / 32767.0f, y = P.Gamepad.sThumbLY / 32767.0f;
    float m = sqrtf(x * x + y * y);
    static int wasActive;
    if (m < g_deadzone) {
        if (wasActive && g_stopOnRelease) {
            // stick released: stop her where she is (move-in-direction keeps going otherwise)
            uint64_t sargv[1] = { g_buddySid }, sret = 0;
            ((Native_t)(g_base + RVA_NATIVE_NPC_STOP))(&sret, 1, sargv, NULL);
            coop_log("npc-stop sent (stick released) ret=%llu", sret);
        }
        wasActive = 0;
        return;
    }
    if (!wasActive && g_stopOnGrab) {
        // first frame the stick leaves its rest position: cancel whatever move her AI is doing
        uint64_t sargv[1] = { g_buddySid }, sret = 0;
        ((Native_t)(g_base + RVA_NATIVE_NPC_STOP))(&sret, 1, sargv, NULL);
        coop_log("npc-stop sent (stick grabbed) ret=%llu", sret);
    }
    wasActive = 1;
    if (m > 1.0f) { x /= m; y /= m; m = 1.0f; }
    if (g_relative) x = -x;                       // FlipX in ini
    __attribute__((aligned(16))) float dir[4] = { x * 3.0f, 0.0f, y * 3.0f, 0.0f };
    float fwd[3], right[3];
    int cam = g_cameraRelative && camera_basis(fwd, right);
    if (cam) {
        dir[0] = (right[0] * x + fwd[0] * y) * 3.0f;
        dir[2] = (right[2] * x + fwd[2] * y) * 3.0f;
    }
    if (g_localSpace) {
        // npc-move-in-direction rotates its vector by the NPC's own orientation (quat at npc+0x1A0),
        // so convert the wanted world direction into Ellie's local frame (rotate by the conjugate).
        const float *q = (const float *)((uint8_t *)npc + 0x1C0);
        float qc[4] = { -q[0], -q[1], -q[2], q[3] };
        float w[3] = { dir[0], 0.0f, dir[2] }, l[3];
        quat_rotate(qc, w, l);
        dir[0] = l[0]; dir[1] = 0.0f; dir[2] = l[2];
    }
    if (g_moveMode == 1 || (P.Gamepad.wButtons & 0x0100)) {   // path mode: ini MoveMode=1 or hold LB (L1)
        // path mode: walk to a point ahead with the game's path-finding (climbs / jumps via traversal action packs)
        static LARGE_INTEGER lastPath;
        if ((now.QuadPart - lastPath.QuadPart) * 1000 / g_qpf.QuadPart < g_pathIntervalMs) return;
        lastPath = now;
        __attribute__((aligned(16))) uint8_t bf[0x60];
        memcpy(bf, (uint8_t *)npc + 0x180, sizeof bf);          // the NPC's own BoundFrame
        float *ppos = (float *)(bf + 0x30);                     // parent locator position (world)
        float len = sqrtf(dir[0]*dir[0] + dir[2]*dir[2]);
        if (len < 1e-3f) return;
        ppos[0] += dir[0] / len * g_pathDistance;
        ppos[2] += dir[2] / len * g_pathDistance;
        uint64_t margv[8] = { g_buddySid, (uint64_t)(uintptr_t)bf, (uint64_t)(m >= g_runThreshold ? 1 : 0), 0, 0, 0, 0, 0 }, mret = 0;
        ((Native_t)(g_base + RVA_NATIVE_MOVE_TO))(&mret, 8, margv, NULL);
        LONG n = InterlockedIncrement(&moves_sent);
        if (n <= 5 || n % 40 == 0) coop_log("move-to #%ld target=(%.1f %.1f %.1f) ret=%llu", n, ppos[0], ppos[1], ppos[2], mret);
        return;
    }
    // (auto path mode on "stuck" removed: it took control away for 2 s again and again, and never got her through water)
    if (P.Gamepad.wButtons & 0x1000) {   // A / Cross held: path mode
        static LARGE_INTEGER lastPath;
        if ((now.QuadPart - lastPath.QuadPart) * 1000 / g_qpf.QuadPart < 250) return;
        lastPath = now;
        // BoundFrame: copy the companion's own (magic 0x7fcccccc x2, binding, local loc, parent loc at +0x30)
        // and put the destination in the parent position.
        static __attribute__((aligned(16))) uint8_t bf[0x50];
        memcpy(bf, (uint8_t *)npc + 0x180, sizeof bf);
        if (*(uint32_t *)bf != 0x7fccccccu) { coop_log("path mode: unexpected BoundFrame layout, skipped"); return; }
        float *tp = (float *)(bf + 0x30);
        float len = sqrtf(dir[0]*dir[0] + dir[2]*dir[2]); if (len < 1e-3f) return;
        tp[0] += dir[0] / len * g_pathDist; tp[2] += dir[2] / len * g_pathDist;
        uint64_t pargv[3] = { g_buddySid, (uint64_t)(uintptr_t)bf, (uint64_t)(m >= g_runThreshold ? 1 : 0) }, pret = 0;
        ((Native_t)(g_base + RVA_NATIVE_NPC_MOVE_TO))(&pret, 3, pargv, NULL);
        static int nlog; if (nlog++ < 10) coop_log("move-to (path mode) target=(%.1f %.1f %.1f) ret=%llu", tp[0], tp[1], tp[2], pret);
        return;
    }
    uint64_t argv[6];
    argv[0] = g_buddySid;
    argv[1] = (uint64_t)(uintptr_t)dir;
    argv[2] = m >= g_runThreshold ? 1 : 0;        // int32 speed: 0 walk?, 1 run
    argv[3] = 0; argv[4] = 0; argv[5] = 0;
    uint64_t ret = 0;
    native_move_in_dir(&ret, 6, argv, NULL);
    LONG n = InterlockedIncrement(&moves_sent);
    if (n <= 5 || n % 300 == 0)
        coop_log("move-in-direction #%ld stick=(%.2f,%.2f) cam=%d fwd=(%.2f,%.2f) local=%d dir=(%.2f, %.2f) speed=%llu ret=%llu q=(%.2f %.2f %.2f %.2f)",
                 n, x, y, cam, cam ? fwd[0] : 0.f, cam ? fwd[2] : 0.f, g_localSpace, dir[0], dir[2], argv[2], ret,
                 ((float *)((uint8_t *)npc + 0x1C0))[0], ((float *)((uint8_t *)npc + 0x1C0))[1],
                 ((float *)((uint8_t *)npc + 0x1C0))[2], ((float *)((uint8_t *)npc + 0x1C0))[3]);
}

static uint64_t hk_Eval(void *skill, void *npc, void *a3, void *a4);
static int skill_index(void *skill) {
    // The patched slot lies inside the object's own vtable: pick the skill whose slot is closest after the vtable start.
    uint8_t *vt = *(uint8_t **)skill;
    int best = -1; intptr_t bestOff = 0x400;
    for (unsigned i = 0; i < N_SKILLS; i++) {
        intptr_t off = (g_base + SKILL_SLOTS[i]) - vt;
        if (off >= 0 && off < bestOff && (off & 7) == 0 && *(void **)(vt + off) == (void *)hk_Eval) { best = (int)i; bestOff = off; }
    }
    return best;
}

static uint64_t hk_Eval(void *skill, void *npc, void *a3, void *a4) {
    int k = skill_index(skill);
    InterlockedIncrement(&eval_calls);
    if (k >= 0) InterlockedIncrement(&eval_by_skill[k]);
    int known = 0;
    for (int i = 0; i < seen_count; i++) if (seen_npc[i] == npc) { known = 1; break; }
    if (!known && seen_count < MAX_SEEN) { seen_npc[seen_count++] = npc; coop_log("skill %d Eval sees npc %p", k, npc); }
    if (g_enableDrive) {
        void *buddy = find_buddy();
        g_lastBuddy = buddy;
        if (buddy && buddy == npc) {
            InterlockedIncrement(&buddy_matches);
            if (k >= 0) InterlockedIncrement(&buddy_by_skill[k]);
            (void)g_lastMove;
        }
    }
    if (k < 0) { coop_log("FATAL: Eval hook reached from unknown vtable %p", *(void **)skill); return 0; }
    return real_Eval[k](skill, npc, a3, a4);
}

static void *patch_iat(HMODULE mod, const char *dll, const char *fn, WORD ord, void *hook) {
    BYTE *base = (BYTE *)mod;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    IMAGE_DATA_DIRECTORY d = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    for (IMAGE_IMPORT_DESCRIPTOR *imp = (IMAGE_IMPORT_DESCRIPTOR *)(base + d.VirtualAddress); imp->Name; imp++) {
        if (_stricmp((char *)(base + imp->Name), dll)) continue;
        IMAGE_THUNK_DATA *orig = (IMAGE_THUNK_DATA *)(base + imp->OriginalFirstThunk);
        IMAGE_THUNK_DATA *thunk = (IMAGE_THUNK_DATA *)(base + imp->FirstThunk);
        for (; orig->u1.AddressOfData; orig++, thunk++) {
            int match;
            if (IMAGE_SNAP_BY_ORDINAL(orig->u1.Ordinal)) match = fn == NULL && IMAGE_ORDINAL(orig->u1.Ordinal) == ord;
            else match = fn && !strcmp((char *)((IMAGE_IMPORT_BY_NAME *)(base + orig->u1.AddressOfData))->Name, fn);
            if (!match) continue;
            DWORD old; void *prev = (void *)thunk->u1.Function;
            VirtualProtect(&thunk->u1.Function, sizeof(void *), PAGE_READWRITE, &old);
            thunk->u1.Function = (ULONG_PTR)hook;
            VirtualProtect(&thunk->u1.Function, sizeof(void *), old, &old);
            return prev;
        }
    }
    return NULL;
}

static void *patch_ptr(void **slot, void *hook) {
    DWORD old; void *prev = *slot;
    VirtualProtect(slot, sizeof(void *), PAGE_READWRITE, &old);
    *slot = hook;
    VirtualProtect(slot, sizeof(void *), old, &old);
    return prev;
}

static DWORD WINAPI report_thread(LPVOID p) {
    (void)p;
    for (;;) {
        Sleep(3000);
        void *mgr = *(void **)(g_base + RVA_NPC_LOOKUP_MGR);
        void *buddy = g_lastBuddy;  // only looked up on the game thread
        char per[256]; int n = 0;
        for (unsigned i = 0; i < N_SKILLS; i++) n += snprintf(per + n, sizeof per - n, " %s=%ld/%ld", SKILL_NAMES[i], eval_by_skill[i], buddy_by_skill[i]);
        coop_log("skills (evals/buddy):%s | buddy %s=%p | Npc::Update calls=%ld buddy=%ld | cam target calls=%ld swaps=%ld camOnBuddy=%ld",
                 per, g_buddy, buddy, update_calls, update_buddy, cam_target_calls, cam_target_swaps, g_camOnBuddy);
        // (buddy memory is not read from this thread: the pointer can be stale during a load)
        {
            char rcs[512]; int q = 0; rcs[0] = 0;
            for (int i = 0; i < 16 && rc_callers[i]; i++) q += snprintf(rcs + q, sizeof rcs - q, " %llx:%ld", (unsigned long long)rc_callers[i], rc_callerCount[i]);
            { LONG pc, pcc; split_stats(&pc, &pcc); coop_log("present calls=%ld composed=%ld | frame sync: 2 frames between presents=%ld, presents without a new frame=%ld", pc, pcc, g_syncDup, g_syncSkip); }
            coop_log("render cam: sl calls=%ld resets=%ld | setrc calls=%ld idx1=%ld split=%ld moved=%ld yaw=%.2f | calls=%ld shifted=%ld view mode=%d callers:%s", sl_calls, sl_resets, setrc_calls, setrc_idx1, g_splitCam, setrc_moved, g_camYaw, rc_calls, rc_shifted, *(volatile int *)(g_base + RVA_RENDER_VIEW_MODE), rcs);
        }
        if (xi_direct) for (DWORD u = 0; u < 4; u++) {
            XSTATE st; DWORD r = xi_direct(u, &st);
            if (r == ERROR_SUCCESS) coop_log("  direct pad %lu: pkt=%lu buttons=%04x LX=%d LY=%d RX=%d RY=%d", u, st.dwPacketNumber,
                                             st.Gamepad.wButtons, st.Gamepad.sThumbLX, st.Gamepad.sThumbLY, st.Gamepad.sThumbRX, st.Gamepad.sThumbRY);
        }
        coop_log("status: pad2 %s LX=%d LY=%d | xinput calls u0=%ld u1=%ld | Eval calls=%ld npcs=%d buddy-matches=%ld moves=%ld | lookup mgr=%p",
                 pad2_ok ? "connected" : "absent", pad2.Gamepad.sThumbLX, pad2.Gamepad.sThumbLY, xi_calls[0], xi_calls[1],
                 eval_calls, seen_count, buddy_matches, moves_sent, mgr);
    }
    return 0;
}

// Test harness: <game>\tlou-coop-cmd.txt = "LX LY BUTTONS RT MS" (ints). Applies a virtual pad 2 for MS ms, then the file is emptied.
static DWORD WINAPI cmd_thread(LPVOID p) {
    (void)p;
    char path[MAX_PATH]; snprintf(path, sizeof path, "%s\\tlou-coop-cmd.txt", g_dir);
    for (;;) {
        Sleep(100);
        FILE *f = fopen(path, "r"); if (!f) continue;
        int lx = 0, ly = 0, btn = 0, rt = 0, ms = 0;
        char word[16] = {0};
        long pos0 = ftell(f);
        if (fscanf(f, "%15s %d", word, &lx) == 2 && !strcmp(word, "MODE")) {
            g_moveMode = lx; coop_log("move mode -> %d", g_moveMode);
            fclose(f); f = fopen(path, "w"); if (f) fclose(f); continue;
        }
        if (!strcmp(word, "POKE8") || !strcmp(word, "POKE32")) {   // POKEx <hex rva> <value>, render settings only
            fseek(f, pos0, SEEK_SET);
            char w2[16]; unsigned rva = 0; int val = 0;
            if (fscanf(f, "%15s %x %d", w2, &rva, &val) == 3 && rva >= 0x38DA770 && rva < 0x38DC000) {
                if (word[4] == '8') *(volatile uint8_t *)(g_base + rva) = (uint8_t)val; else *(volatile int *)(g_base + rva) = val;
                coop_log("poke %s %x = %d", word, rva, val);
            } else coop_log("poke refused");
            fclose(f); f = fopen(path, "w"); if (f) fclose(f); continue;
        }
        if (!strcmp(word, "SPLITSCREEN")) {   // SPLITSCREEN 1: Joel left / companion right (needs ALT 1), 0: off
            if (lx) g_splitInstallReq = 1; else g_splitCompose = 0;
            coop_log("split screen compose -> %d", lx); fclose(f); f = fopen(path, "w"); if (f) fclose(f); continue;
        }
        if (!strcmp(word, "LAT")) { g_splitLat = lx; coop_log("split latency -> %d", lx); fclose(f); f = fopen(path, "w"); if (f) fclose(f); continue; }
        if (!strcmp(word, "LAYOUT")) { g_splitLayout = lx; split_relayout(); coop_log("split layout -> %d", lx); fclose(f); f = fopen(path, "w"); if (f) fclose(f); continue; }
        if (!strcmp(word, "FOV")) { g_splitFov = lx / 100.0f; coop_log("split FOV x%.2f", g_splitFov); fclose(f); f = fopen(path, "w"); if (f) fclose(f); continue; }
        if (!strcmp(word, "FOVOFF")) { g_fovOff = lx; coop_log("FOV field -> %#x", lx); fclose(f); f = fopen(path, "w"); if (f) fclose(f); continue; }
        if (!strcmp(word, "PHASE")) { g_splitPhase = lx; coop_log("split phase -> %d", lx); fclose(f); f = fopen(path, "w"); if (f) fclose(f); continue; }
        if (!strcmp(word, "RSB")) {   // RSB <render-setting-name> <0|1>, e.g. RSB post:mblur-enable 0
            fseek(f, pos0, SEEK_SET);
            char w2[16], name[96]; int val = 0;
            if (fscanf(f, "%15s %95s %d", w2, name, &val) == 3) { g_rsbSid = sid64(name); g_rsbVal = val; g_rsbPending = 1; coop_log("render setting %s -> %d", name, val); }
            fclose(f); f = fopen(path, "w"); if (f) fclose(f); continue;
        }
        if (!strcmp(word, "SLRESET")) { g_slResetOff = lx; coop_log("sl reset offset -> %d", lx); fclose(f); f = fopen(path, "w"); if (f) fclose(f); continue; }
        if (!strcmp(word, "ALT")) { g_altFrames = lx; coop_log("alternate frames -> %d", lx); fclose(f); f = fopen(path, "w"); if (f) fclose(f); continue; }
        if (!strcmp(word, "SPLIT")) { g_splitCam = lx; coop_log("split camera -> %d", lx); fclose(f); f = fopen(path, "w"); if (f) fclose(f); continue; }
        if (!strcmp(word, "PUSH")) {   // developer helper: run tlou-coop-github\push-auto.bat (ini DevGitPush=1 only)
            fclose(f); f = fopen(path, "w"); if (f) fclose(f);
            if (!g_devGitPush) { coop_log("git push refused (DevGitPush=0)"); continue; }
            char cmdline[MAX_PATH * 2 + 64];
            snprintf(cmdline, sizeof cmdline, "cmd.exe /c \"\"%s\\tlou-coop-github\\push-auto.bat\" > \"%s\\tlou-coop-github\\push.log\" 2>&1\"", g_dir, g_dir);
            STARTUPINFOA si; PROCESS_INFORMATION pi; memset(&si, 0, sizeof si); si.cb = sizeof si;
            if (CreateProcessA(NULL, cmdline, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
                CloseHandle(pi.hThread); CloseHandle(pi.hProcess); coop_log("git push started");
            } else coop_log("git push: CreateProcess failed %lu", GetLastError());
            continue;
        }
        if (!strcmp(word, "TASK")) {   // TASK <menu> <task>, e.g. TASK outskirts out-downtown-tilted-building-approach
            fseek(f, pos0, SEEK_SET);
            char w2[16], menu[96], task[128];
            if (fscanf(f, "%15s %95s %127s", w2, menu, task) == 3) {
                snprintf(g_taskCmd, sizeof g_taskCmd, "play-task %s %s", menu, task);
                g_taskPending = 1;
            } else coop_log("TASK needs <menu> <task>");
            fclose(f); f = fopen(path, "w"); if (f) fclose(f); continue;
        }
        if (!strcmp(word, "DUMP")) { g_dumpReq = 1; fclose(f); f = fopen(path, "w"); if (f) fclose(f); continue; }
        if (!strcmp(word, "SCREEN")) {   // experiment: engine view mode (render settings +0), 1 = normal
            volatile int *m = (volatile int *)(g_base + RVA_RENDER_VIEW_MODE);
            int old = m[0];
            if (lx >= 0 && lx <= 6) m[1] = lx;   // +4 = override (0 = use the configured mode at +8)
            Sleep(500);
            coop_log("view mode override %d: mode %d -> %d (configured %d)", m[1], old, m[0], m[2]);
            fclose(f); f = fopen(path, "w"); if (f) fclose(f); continue;
        }
        fseek(f, pos0, SEEK_SET);
        int rx = 0, ry = 0;
        int n = fscanf(f, "%d %d %d %d %d %d %d", &lx, &ly, &btn, &rt, &ms, &rx, &ry);   // optional: right stick X, Y
        fclose(f);
        if (n >= 5 && ms > 0) {
            XSTATE v; memset(&v, 0, sizeof v);
            v.Gamepad.sThumbLX = (SHORT)lx; v.Gamepad.sThumbLY = (SHORT)ly; v.Gamepad.wButtons = (WORD)btn; v.Gamepad.bRightTrigger = (BYTE)rt; v.Gamepad.sThumbRX = (SHORT)rx; v.Gamepad.sThumbRY = (SHORT)ry;
            vpad = v;
            LARGE_INTEGER now; QueryPerformanceCounter(&now);
            vpadUntil = now.QuadPart + (LONGLONG)ms * g_qpf.QuadPart / 1000;
            coop_log("virtual pad2: LX=%d LY=%d buttons=%04x RT=%d RX=%d for %d ms", lx, ly, btn, rt, rx, ms);
        }
        f = fopen(path, "w"); if (f) fclose(f);   // consume
    }
    return 0;
}

static float ini_float(const char *sec, const char *key, float def, const char *ini) {
    char buf[32]; GetPrivateProfileStringA(sec, key, "", buf, sizeof buf, ini);
    return buf[0] ? (float)atof(buf) : def;
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID r) {
    (void)r;
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(self);
    GetModuleFileNameA(NULL, g_dir, MAX_PATH);
    char exe[MAX_PATH]; strcpy(exe, g_dir);
    char *s = strrchr(g_dir, '\\'); if (s) *s = 0;
    const char *exename = s ? s + 1 : exe;
    if (_stricmp(exename, "tlou-i.exe")) return TRUE;   // launcher.exe also loads us: do nothing there

    char ini[MAX_PATH]; snprintf(ini, sizeof ini, "%s\\tlou-coop.ini", g_dir);
    g_hideUser    = GetPrivateProfileIntA("Coop", "HideXInputUser", 1, ini);
    g_driveUser   = GetPrivateProfileIntA("Coop", "DriveXInputUser", 1, ini);
    g_enableDrive = GetPrivateProfileIntA("Coop", "EnableBuddyDrive", 1, ini);
    g_relative    = GetPrivateProfileIntA("Coop", "FlipX", 0, ini);
    g_deadzone    = ini_float("Coop", "Deadzone", 0.25f, ini);
    g_runThreshold = ini_float("Coop", "RunThreshold", 0.75f, ini);
    g_pathDist    = ini_float("Coop", "PathDistance", 3.0f, ini);
    g_cameraRelative = GetPrivateProfileIntA("Coop", "CameraRelative", 1, ini);
    g_localSpace  = GetPrivateProfileIntA("Coop", "LocalSpace", 0, ini);
    g_driveAfter  = GetPrivateProfileIntA("Coop", "DriveAfterAI", 1, ini);
    g_stopOnGrab  = GetPrivateProfileIntA("Coop", "StopOnGrab", 1, ini);
    g_camForce    = GetPrivateProfileIntA("Coop", "CamForceSwap", 0, ini);
    g_stopOnRelease = GetPrivateProfileIntA("Coop", "StopOnRelease", 1, ini);
    g_moveMode    = GetPrivateProfileIntA("Coop", "MoveMode", 0, ini);
    g_pathIntervalMs = GetPrivateProfileIntA("Coop", "PathIntervalMs", 250, ini);
    g_pathDistance = ini_float("Coop", "PathDistance", 4.0f, ini);
    GetPrivateProfileStringA("Coop", "DisableBuddySkills", g_disableList, g_disableList, sizeof g_disableList, ini);
    g_minIntervalMs = GetPrivateProfileIntA("Coop", "MinIntervalMs", 0, ini);
    GetPrivateProfileStringA("Coop", "Buddy", "ellie", g_buddy, sizeof g_buddy, ini);
    GetPrivateProfileStringA("Coop", "Buddies", g_buddyList, g_buddyList, sizeof g_buddyList, ini);
    GetPrivateProfileStringA("Coop", "ThrowRT", "brick", g_throwRT, sizeof g_throwRT, ini);
    GetPrivateProfileStringA("Coop", "ThrowRB", "bottle", g_throwRB, sizeof g_throwRB, ini);
    GetPrivateProfileStringA("Coop", "CrouchDemeanor", "crouch", g_crouchDem, sizeof g_crouchDem, ini);
    g_bagMax = GetPrivateProfileIntA("Coop", "BagMax", 5, ini); g_bagRT = g_bagRB = g_bagMax;
    g_buddySid = sid64(g_buddy);

    g_base = (uint8_t *)GetModuleHandleA(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(g_base + ((IMAGE_DOS_HEADER *)g_base)->e_lfanew);
    if (nt->FileHeader.TimeDateStamp != EXPECTED_TIMESTAMP) {
        coop_log("tlou-coop v2: unsupported game build (PE timestamp %08lx, expected %08x). Nothing patched.",
                 nt->FileHeader.TimeDateStamp, EXPECTED_TIMESTAMP);
        return TRUE;
    }
    native_move_in_dir = (Native_t)(g_base + RVA_NATIVE_MOVE_IN_DIR);
    npc_lookup = (NpcLookup_t)(g_base + RVA_NPC_LOOKUP);

    real_XInputGetState = (XInputGetState_t)patch_iat((HMODULE)g_base, "XINPUT1_4.dll", NULL, 2, hk_XInputGetState);
    QueryPerformanceFrequency(&g_qpf);
    xi_direct = real_XInputGetState;
    int upd = hook_npc_update();
    int camh = hook_cam_target();
    g_devGitPush = GetPrivateProfileIntA("Coop", "DevGitPush", 0, ini);
    g_splitMode = GetPrivateProfileIntA("Coop", "SplitScreen", 0, ini);
    g_splitLayout = GetPrivateProfileIntA("Coop", "SplitLayout", 0, ini);
    g_splitLat = GetPrivateProfileIntA("Coop", "SplitLatency", 0, ini);
    g_splitFov = GetPrivateProfileIntA("Coop", "SplitFov", 170, ini) / 100.0f;
    g_camYawSpeed = ini_float("Coop", "CamYawSpeed", 2.5f, ini);
    g_camPitchSpeed = ini_float("Coop", "CamPitchSpeed", 1.8f, ini);
    g_p2InvertY = (float)GetPrivateProfileIntA("Coop", "CamInvertY", 0, ini);
    g_p2Dist = ini_float("Coop", "CamDistance", 2.4f, ini);
    g_p2Height = ini_float("Coop", "CamHeight", 1.30f, ini);
    int rch = GetPrivateProfileIntA("Coop", "RenderCamShift", 0, ini) ? hook_setrendercam() : 0;   // experimental, off by default
    coop_log("render camera hook=%s", rch ? "ok" : "MISSING (prologue mismatch)");
    coop_log("camera target hook=%s", camh ? "ok" : "MISSING (prologue mismatch)");
    coop_log("Npc::Update hook=%s", upd ? "ok" : "MISSING (prologue mismatch)");
    int hooked = 0;
    for (unsigned i = 0; i < N_SKILLS; i++) {
        void **slot = (void **)(g_base + SKILL_SLOTS[i]);
        if (*slot != (void *)(g_base + SKILL_EVALS[i])) { coop_log("skill %s: unexpected Eval pointer, not hooked", SKILL_NAMES[i]); continue; }
        real_Eval[i] = (SkillEval_t)*slot;
        patch_ptr(slot, (void *)hk_Eval);
        hooked++;
    }

    coop_log("tlou-coop v2 loaded. XInput hook=%s Eval hooks=%s (%d) | hide pad index %d, drive from pad index %d, buddy=%s sid=%016llx, drive=%d",
             real_XInputGetState ? "ok" : "MISSING", hooked ? "ok" : "MISSING", hooked, g_hideUser, g_driveUser, g_buddy,
             (unsigned long long)g_buddySid, g_enableDrive);
    CreateThread(NULL, 0, report_thread, NULL, 0, NULL);
    CreateThread(NULL, 0, cmd_thread, NULL, 0, NULL);
    return TRUE;
}
