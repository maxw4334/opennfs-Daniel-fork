#pragma once
#include <SDL3/SDL.h>
#include <GLFW/glfw3.h>
#include "PadFeedback.h"

namespace OpenNFS {
    // GLFW owns windows. SDL owns a single gamepad across menu and race lifetimes.
    class SDLPad {
        SDL_Gamepad *device{};
        bool ready{}, spinning{};
        Uint64 retry{}, nextOutput{};
        SDLPad() {
            SDL_SetHint(SDL_HINT_JOYSTICK_ENHANCED_REPORTS, "1");
            ready = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
            if (ready) {
                SDL_SetJoystickEventsEnabled(false);
                SDL_SetGamepadEventsEnabled(false);
            }
        }
        ~SDLPad() {
            if (device) { Send({}); SDL_CloseGamepad(device); }
            if (ready) SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        }
      public:
        static SDLPad &Get() { static SDLPad instance; return instance; }
        void Send(MotorLevels levels) {
            if (!device) return;
            bool const active = levels.low > 0 || levels.high > 0;
            auto const now = SDL_GetTicks();
            if (active ? now < nextOutput : !spinning) return;
            spinning = SDL_RumbleGamepad(device, Uint16(levels.low * 65535), Uint16(levels.high * 65535),
                                         active ? 100 : 0) && active;
            nextOutput = active ? now + 25 : 0;
        }
        bool Read(GLFWgamepadstate &state, SDL_JoystickID preferred = 0) {
            if (!ready) return false;
            SDL_UpdateGamepads();
            if (device && !SDL_GamepadConnected(device)) {
                SDL_CloseGamepad(device);
                device = nullptr;
                spinning = false;
                nextOutput = 0;
            }
            if (!device) {
                auto const now = SDL_GetTicks();
                if (now < retry) return false;
                retry = now + 500;
                int count = 0;
                auto ids = SDL_GetGamepads(&count);
                for (int i = 0; i < count && !device; ++i)
                    if (!preferred || preferred == ids[i]) device = SDL_OpenGamepad(ids[i]);
                SDL_free(ids);
                if (!device) return false;
            }
            // GLFW button order differs from SDL, including the shoulder and menu buttons.
            constexpr SDL_GamepadButton buttons[] = {
                SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST,
                SDL_GAMEPAD_BUTTON_NORTH, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
                SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_GUIDE,
                SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK, SDL_GAMEPAD_BUTTON_DPAD_UP,
                SDL_GAMEPAD_BUTTON_DPAD_RIGHT, SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_LEFT};
            static_assert(sizeof(buttons)/sizeof(*buttons) == GLFW_GAMEPAD_BUTTON_LAST + 1);
            for (int i = 0; i <= GLFW_GAMEPAD_BUTTON_LAST; ++i)
                state.buttons[i] = SDL_GetGamepadButton(device, buttons[i]);
            for (int i = 0; i <= GLFW_GAMEPAD_AXIS_LAST; ++i) {
                float const v = SDL_GetGamepadAxis(device, static_cast<SDL_GamepadAxis>(i)) / 32767.f;
                state.axes[i] = i < GLFW_GAMEPAD_AXIS_LEFT_TRIGGER ? std::max(-1.f, v) : 2.f * v - 1.f;
            }
            return true;
        }
    };
}
