#include "../src/Input/PadFeedback.h"
#ifdef ONFS_SDL_PAD
#define GLFW_INCLUDE_NONE
#include "../src/Input/SDLPad.h"
#endif
int main() {
    OpenNFS::PadFeedback f;
    if (f.Step(.01f, 100, 0, false, true).low) return 1;
    if (!f.Step(.01f, 99, 1, true, true).high) return 2;
    if (f.Step(.01f, 45, 0, false, true).low < .99f) return 3;
    for (int i=0; i<30; ++i) f.Step(.01f, 45, 0, false, true);
    if (f.Step(.01f, 45, 0, false, true).low) return 4;
    if (f.Step(.01f, 0, 1, true, false).low) return 5;
#ifdef ONFS_SDL_PAD
    auto &pad = OpenNFS::SDLPad::Get();
    if (!SDL_WasInit(SDL_INIT_GAMEPAD)) return 6;
    SDL_VirtualJoystickDesc d{};
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    d.naxes = SDL_GAMEPAD_AXIS_COUNT;
    d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    int output = 0;
    d.userdata = &output;
    d.Rumble = [](void *p, Uint16 lo, Uint16 hi) -> bool {
        *static_cast<int *>(p) = int(lo) + hi;
        return true;
    };
    auto id = SDL_AttachVirtualJoystick(&d);
    auto *joy = SDL_OpenJoystick(id);
    if (!joy) return 7;
    GLFWgamepadstate state{};
    if (!pad.Read(state, id)) return 12;
    SDL_SetJoystickVirtualButton(joy, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, true);
    SDL_SetJoystickVirtualAxis(joy, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 32767);
    if (!pad.Read(state, id)) return 8;
    if (!state.buttons[GLFW_GAMEPAD_BUTTON_LEFT_BUMPER] || state.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] < .99f) return 9;
    pad.Send({.5f,.2f});
    if (!output) return 10;
    pad.Send({});
    if (output) return 11;
    SDL_CloseJoystick(joy);
    SDL_DetachVirtualJoystick(id);
    if (pad.Read(state, id)) return 13;
#endif
    return 0;
}
