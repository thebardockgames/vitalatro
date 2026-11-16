// Trophies through sceNpTrophy with the VPK's trophy pack (sce_sys/trophy/<title id>_00/TROPHY.TRP,
// made by the generator page). Retail firmware only accepts signed packs for signed apps: the
// NoTrpDrm plugin lifts both checks. Without the pack or the plugin, context creation fails and
// every call here is a no-op, so the game runs the same.
//
// Start-up is spread over frames: the system's trophy setup dialog (it registers the pack on the
// first launch) has to be drawn by the app's frames (gfx::set_system_dialog). Unlocks go to a
// worker thread: sceNpTrophyUnlockTrophy blocks while the system shows its notification.
#include <psp2/appmgr.h>
#include <psp2/common_dialog.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/sysmodule.h>

#include <cstring>
#include <deque>
#include <string>
#include <vector>

#include "gfx/gfx.h"
#include "platform/platform.h"

extern "C" {
// sceNpTrophy / its setup dialog (not in the VitaSDK headers)
struct VlNpCommId {  // SceNpCommunicationId: "VLTR00001" + terminator + the pack number (0 -> "_00")
    char data[9];
    char term;
    unsigned char num;
    char dummy;
};
struct VlNpCommSig {
    unsigned char data[160];
};
struct VlTrophyFlags {  // SceNpTrophyFlagArray: one bit per trophy id
    unsigned int bits[4];
};
struct VlTrophySetupDialogParam {
    SceUInt32 sdkVersion;
    SceCommonDialogParam commonParam;
    SceInt32 context;
    SceUInt32 options;
    SceUInt8 reserved[128];
};
int sceNpTrophyInit(void *opt);
int sceNpTrophyCreateContext(int *context, const VlNpCommId *comm_id, const VlNpCommSig *sig, SceUInt64 options);
int sceNpTrophyCreateHandle(int *handle);
int sceNpTrophyDestroyHandle(int handle);
int sceNpTrophyUnlockTrophy(int context, int handle, int trophy_id, int *platinum_id);
int sceNpTrophyGetTrophyUnlockState(int context, int handle, VlTrophyFlags *flags, unsigned int *count);
int sceNpTrophySetupDialogInit(VlTrophySetupDialogParam *param);
SceCommonDialogStatus sceNpTrophySetupDialogGetStatus(void);
int sceNpTrophySetupDialogTerm(void);
}

namespace vl::platform {
namespace {

// Trophies are switched off for now (code kept): no setup dialog, no unlocks. Set to true to bring them
// back (the web builder's TROPHIES_ENABLED in web/js/worker.js must be on too, for the VPK's trophy pack).
constexpr bool kTrophiesEnabled = false;

enum class State { NotStarted, Dialog, Ready, Off };
State g_state = kTrophiesEnabled ? State::NotStarted : State::Off;
int g_ctx = -1;
VlTrophyFlags g_unlocked{};  // what the system has (kept current as unlocks are queued)
std::vector<int> g_pending;  // unlocks asked for before the setup finished

SceKernelLwMutexWork g_mutex;
SceUID g_sema = -1;
std::deque<int> g_queue;

bool unlocked(int id) { return id >= 0 && id < 128 && (g_unlocked.bits[id >> 5] & (1u << (id & 31))); }

int unlock_thread(SceSize, void *) {
    for (;;) {
        sceKernelWaitSema(g_sema, 1, nullptr);
        sceKernelLockLwMutex(&g_mutex, 1, nullptr);
        int id = g_queue.empty() ? -1 : g_queue.front();
        if (!g_queue.empty()) g_queue.pop_front();
        sceKernelUnlockLwMutex(&g_mutex, 1);
        if (id < 0) continue;
        int handle = -1, platinum = -1;
        if (sceNpTrophyCreateHandle(&handle) < 0) continue;
        const int r = sceNpTrophyUnlockTrophy(g_ctx, handle, id, &platinum);
        sceNpTrophyDestroyHandle(handle);
        log("trophy %d: unlock %s (0x%08X)", id, r >= 0 ? "ok" : "failed", (unsigned)r);
    }
    return 0;
}

void queue_unlock(int id) {
    if (unlocked(id)) return;
    g_unlocked.bits[id >> 5] |= 1u << (id & 31);
    sceKernelLockLwMutex(&g_mutex, 1, nullptr);
    g_queue.push_back(id);
    sceKernelUnlockLwMutex(&g_mutex, 1);
    sceKernelSignalSema(g_sema, 1);
}

void start() {
    // the title id ("VLTR00001"): the pack's folder is <title id>_00
    char title[256] = {0};
    const int tr = sceAppMgrAppParamGetString(0, 12, title, sizeof title);
    if (tr < 0 || !title[0]) {
        log("trophies: off (no title id, 0x%08X)", (unsigned)tr);
        g_state = State::Off;
        return;
    }
    SceIoStat st;
    const std::string pack = std::string("app0:sce_sys/trophy/") + title + "_00/TROPHY.TRP";
    if (sceIoGetstat(pack.c_str(), &st) < 0) {
        log("trophies: no pack in this VPK");
        g_state = State::Off;
        return;
    }
    sceSysmoduleLoadModule(SCE_SYSMODULE_NP_TROPHY);
    sceNpTrophyInit(nullptr);
    VlNpCommId id{};
    std::strncpy(id.data, title, sizeof id.data);
    VlNpCommSig sig{};  // NoTrpDrm does not check it
    int r = sceNpTrophyCreateContext(&g_ctx, &id, &sig, 0);
    if (r < 0) {
        log("trophies: off (0x%08X; the NoTrpDrm plugin is needed for them)", (unsigned)r);
        g_state = State::Off;
        return;
    }
    VlTrophySetupDialogParam p;
    std::memset(&p, 0, sizeof p);
    _sceCommonDialogSetMagicNumber(&p.commonParam);
    p.sdkVersion = PSP2_SDK_VERSION;
    p.context = g_ctx;
    r = sceNpTrophySetupDialogInit(&p);
    if (r < 0) {
        log("trophies: setup dialog failed (0x%08X)", (unsigned)r);
        g_state = State::Off;
        return;
    }
    gfx::set_system_dialog(true);
    g_state = State::Dialog;
    log("trophies: setting up %s", title);
}

void finish_setup() {
    sceNpTrophySetupDialogTerm();
    gfx::set_system_dialog(false);
    int handle = -1;
    unsigned int count = 0;
    const int hr = sceNpTrophyCreateHandle(&handle);
    int ur = 0;
    if (hr >= 0) {
        ur = sceNpTrophyGetTrophyUnlockState(g_ctx, handle, &g_unlocked, &count);
        sceNpTrophyDestroyHandle(handle);
    }
    log("trophies: setup done (handle 0x%08X, unlock state 0x%08X)", (unsigned)hr, (unsigned)ur);
    sceKernelCreateLwMutex(&g_mutex, "vl_trophy", 0, 0, nullptr);
    g_sema = sceKernelCreateSema("vl_trophy", 0, 0, 1 << 20, nullptr);
    SceUID t = sceKernelCreateThread("vl_trophy", unlock_thread, 0x10000100, 16 * 1024, 0, 0, nullptr);
    const int ts = t < 0 ? t : sceKernelStartThread(t, 0, nullptr);
    if (g_sema < 0 || t < 0 || ts < 0) {
        log("trophies: off (worker: sema 0x%08X thread 0x%08X start 0x%08X)", (unsigned)g_sema, (unsigned)t,
            (unsigned)ts);
        g_state = State::Off;
        return;
    }
    g_state = State::Ready;
    log("trophies: ready (%u on this console)", count);
    for (int id : g_pending) queue_unlock(id);
    g_pending.clear();
}

}  // namespace

void trophies_frame() {
    if (g_state == State::NotStarted) start();
    else if (g_state == State::Dialog) {
        static int last = -1;
        const int st = sceNpTrophySetupDialogGetStatus();
        if (st != last) log("trophies: setup dialog status %d", st);
        last = st;
        if (st == SCE_COMMON_DIALOG_STATUS_FINISHED) finish_setup();
    }
}

void trophy_unlock(int id) {
    if (id < 0 || id >= 128) return;
    if (g_state == State::Ready) queue_unlock(id);
    else if (g_state != State::Off) g_pending.push_back(id);
}

}  // namespace vl::platform
