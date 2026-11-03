// main.lua: love.gamepadpressed/released, love.joystickaxis, love.mousepressed/released/moved
// (touch). The Vita pad is reported as a PlayStation gamepad with LOVE's button names.
#include "game/input.h"

#include <cmath>

#include "core/time.h"
#include "engine/controller.h"
#include "game/g.h"

namespace vl {

namespace {
platform::Input prev{};
bool was_touching = false;

struct Map {
    uint32_t bit;
    const char *button;
};
// Cross confirms (LOVE 'a'), Circle goes back ('b'). The Vita has no triggers: L/R are shoulders.
const Map kButtons[] = {{platform::BTN_UP, "dpup"},      {platform::BTN_DOWN, "dpdown"},      {platform::BTN_LEFT, "dpleft"},
                        {platform::BTN_RIGHT, "dpright"}, {platform::BTN_CROSS, "a"},          {platform::BTN_CIRCLE, "b"},
                        {platform::BTN_SQUARE, "x"},      {platform::BTN_TRIANGLE, "y"},       {platform::BTN_L, "leftshoulder"},
                        {platform::BTN_R, "rightshoulder"}, {platform::BTN_START, "start"},     {platform::BTN_SELECT, "back"}};

// The Vita has no L2/R2: an L or R press nothing else claims (no shoulder button pip on screen, no
// menu open) acts as the trigger instead, so R views the deck and holding L peeks at it. The
// shoulder stays a trigger until it is released.
bool shoulder_free(const char *shoulder) {
    Controller &C = *G.CONTROLLER;
    if (G.OVERLAY_MENU) return false;
    auto it = C.button_registry.find(shoulder);
    return it == C.button_registry.end() || it->second.empty() || !it->second.front().node || it->second.front().node->under_overlay;
}
bool as_trigger[2] = {false, false};

// Vitalatro option "rear touchpad" (off by default): a horizontal swipe on the rear touchpad sorts the
// hand while choosing cards (right: by rank, left: by suit), like the Sort Hand buttons. Short and
// mostly horizontal only, so resting fingers on the back do nothing.
struct RearSwipe {
    bool on = false;
    float x0 = 0, y0 = 0, x = 0, y = 0;
    double t0 = 0;
} rear;

void rear_frame(const platform::Input &in) {
    if (in.rear_touching) {
        if (!rear.on) rear = {true, in.rear_x, in.rear_y, in.rear_x, in.rear_y, G.TIMERS.UPTIME};
        rear.x = in.rear_x;
        rear.y = in.rear_y;
        return;
    }
    if (!rear.on) return;
    rear.on = false;
    const float dx = rear.x - rear.x0, dy = rear.y - rear.y0;
    if (!G.SETTINGS->get(Value("vl_rear_touch")).truthy() || G.TIMERS.UPTIME - rear.t0 > 0.6 || std::fabs(dx) < 220 ||
        std::fabs(dy) > 0.5f * std::fabs(dx))
        return;
    if (G.STATE != SELECTING_HAND || G.OVERLAY_MENU || !G.hand || G.SETTINGS->get(Value("paused")).truthy()) return;
    auto it = G.FUNCS.find(dx > 0 ? "sort_hand_value" : "sort_hand_suit");
    if (it != G.FUNCS.end()) it->second(nullptr);
}

// LOVE reports stick axes after the controller mapping's deadzone; values are -1..1
float axis(float v) { return std::fabs(v) < 0.05f ? 0.f : v; }
}  // namespace

void input_frame(const platform::Input &in) {
    Controller &C = *G.CONTROLLER;
    // love.gamepadpressed / love.gamepadreleased
    for (const Map &m : kButtons) {
        bool now = in.buttons & m.bit, before = prev.buttons & m.bit;
        const int sh = m.bit == platform::BTN_L ? 0 : m.bit == platform::BTN_R ? 1 : -1;
        const char *button = m.button;
        if (now && !before) {
            if (sh >= 0) as_trigger[sh] = shoulder_free(m.button);
            if (sh >= 0 && as_trigger[sh]) button = sh == 0 ? "triggerleft" : "triggerright";
            C.set_gamepad();
            C.set_HID_flags("button", button);
            C.button_press(button);
        } else if (!now && before) {
            if (sh >= 0 && as_trigger[sh]) button = sh == 0 ? "triggerleft" : "triggerright";
            C.set_gamepad();
            C.set_HID_flags("button", button);
            C.button_release(button);
        }
    }
    // love.joystickaxis: any axis beyond 0.2 switches to axis input
    float ax[4] = {axis(in.lx), axis(in.ly), axis(in.rx), axis(in.ry)};
    float pv[4] = {axis(prev.lx), axis(prev.ly), axis(prev.rx), axis(prev.ry)};
    for (int i = 0; i < 4; i++)
        if (ax[i] != pv[i] && std::fabs(ax[i]) > 0.2f) {
            C.set_gamepad();
            C.set_HID_flags("axis");
        }
    C.axes.leftx = ax[0];
    C.axes.lefty = ax[1];
    C.axes.rightx = ax[2];
    C.axes.righty = ax[3];

    // touch arrives as mouse events with the touch flag (love.event: touchpressed + mousepressed)
    if (in.touching) {
        C.mouse_position = {in.touch_x, in.touch_y};
        C.last_touch_time = G.TIMERS.UPTIME;
        if (!was_touching) {
            C.set_HID_flags("touch");
            C.queue_L_cursor_press(in.touch_x, in.touch_y);
        } else if (in.touch_x != prev.touch_x || in.touch_y != prev.touch_y) {
            C.set_HID_flags(C.last_touch_time > G.TIMERS.UPTIME - 0.2 ? "touch" : "mouse");
        }
    } else if (was_touching) {
        C.L_cursor_release(&prev.touch_x, &prev.touch_y);
    }
    was_touching = in.touching;
    rear_frame(in);
    prev = in;
}

}  // namespace vl
