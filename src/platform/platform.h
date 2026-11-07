#pragma once
#include <cstdint>
#include <functional>
#include <string>

namespace vl::platform {

void init();
// Paths are relative to the game data root (app0: on Vita, the assets dir on PC).
bool read_file(const char *path, std::string &out);
// Save data lives elsewhere (ux0:data/Vitalatro on Vita).
bool read_save(const char *path, std::string &out);
bool write_save(const char *path, const std::string &data);  // atomic: temp file + rename
// profile.jkr and meta.jkr keep their previous version as <file>.bak when rewritten
inline bool keep_backup(const char *path) {
    const std::string p(path);
    auto ends = [&](const char *s) { const std::string e(s); return p.size() >= e.size() && p.compare(p.size() - e.size(), e.size(), e) == 0; };
    return ends("/profile.jkr") || ends("/meta.jkr");
}
bool remove_save(const char *path);
void make_save_dir(const char *name);  // a subdirectory of the save root (profile folders)
[[noreturn]] void fatal(const char *fmt, ...);
void log(const char *fmt, ...);

struct Input {
    uint32_t buttons;       // Button bitmask, held this frame
    float lx, ly, rx, ry;   // sticks, -1..1
    bool touching;
    float touch_x, touch_y; // in screen pixels
    bool rear_touching = false;    // the rear touchpad (Vita), in screen pixels like the front
    float rear_x = 0, rear_y = 0;
};
enum Button : uint32_t {
    BTN_UP = 1u << 0, BTN_DOWN = 1u << 1, BTN_LEFT = 1u << 2, BTN_RIGHT = 1u << 3,
    BTN_CROSS = 1u << 4, BTN_CIRCLE = 1u << 5, BTN_SQUARE = 1u << 6, BTN_TRIANGLE = 1u << 7,
    BTN_L = 1u << 8, BTN_R = 1u << 9, BTN_START = 1u << 10, BTN_SELECT = 1u << 11,
};
void poll_input(Input &in);

// Runs job on a worker thread (a native thread with a small stack on the Vita). When no thread
// can be created the job runs right away on the calling thread.
void run_async(std::function<void()> job);
// A worker that never returns (a request loop): it cannot run inline, so failing is fatal.
void run_thread(std::function<void()> loop);

// Thread primitives that work on any thread the platform creates (on the Vita, newlib's pthread
// layer does not support condition variables on native kernel threads).
class Mutex {
  public:
    Mutex();
    ~Mutex();
    void lock();
    void unlock();
  private:
    void *h_;
};
class Semaphore {  // counting
  public:
    Semaphore();
    ~Semaphore();
    void post();
    void wait();
    bool try_wait();
  private:
    void *h_;
};

// Free memory in MB (user RAM, CDRAM); -1 when unknown.
void free_memory_mb(int &user, int &cdram);

// ---- the dev server (VL_DEV builds): a TCP listener on the local network
bool net_init();               // false when there is no network
std::string local_ip();        // "" when unknown
std::string system_version();  // the firmware ("3.65"), for the log's session header

// The Vita's clocks: high = CPU 444 / bus 222 / GPU 222 / xbar 166 MHz (the maximum), low = 333 / 166 /
// 166 / 111 (the system's usual). The game picks them every frame (game/run.cpp clocks_frame). PC: nothing.
void set_clocks(bool high);

// Trophies (Vita, NoTrpDrm + the VPK's trophy pack): trophies_frame() drives their start-up once per
// frame (the system's setup dialog); trophy_unlock(id) unlocks one (BAL_nn = nn; 0 is the platinum, the system awards it), queued until they
// are ready. No pack or no plugin: nothing happens. PC: unlocks are only logged.
void trophies_frame();
void trophy_unlock(int id);
int tcp_listen(int port);      // a listening socket, -1 on failure
int tcp_accept(int listener);  // blocks; -1 on failure
int tcp_recv(int s, void *buf, int n);  // bytes read, <= 0 when the peer closed
bool tcp_send_all(int s, const void *buf, size_t n);
void tcp_close(int s);
// Every log line is also passed to `tap`, on the thread that logs it; nullptr removes it.
void set_log_tap(void (*tap)(const char *line));
// Keeps the console from dimming the screen / suspending while nobody touches it.
void keep_awake();
// Reads / writes any file by its full path (ux0:..., or a host path on PC).
bool read_any(const char *path, std::string &out);
bool write_any(const char *path, const std::string &data);
// Relaunches the app from scratch.
[[noreturn]] void restart_app();

}  // namespace vl::platform
