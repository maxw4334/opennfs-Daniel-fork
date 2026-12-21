#include "InputManager.h"
#ifdef ONFS_SDL_PAD
#include "SDLPad.h"
#endif

#include "../Config.h"

#include <algorithm>
#include <cmath>

namespace OpenNFS {
    InputManager::InputManager(std::shared_ptr<GLFWwindow> const &window) : m_window(window) {
        glfwSetWindowUserPointer(m_window.get(), this);
        glfwSetScrollCallback(m_window.get(), ScrollCallback);
    }

    void InputManager::Scan(bool allowDrivingCapture) {
        accelerate = glfwGetKey(m_window.get(), GLFW_KEY_W) == GLFW_PRESS;
        reverse = glfwGetKey(m_window.get(), GLFW_KEY_R) == GLFW_PRESS;
        brakes = glfwGetKey(m_window.get(), GLFW_KEY_S) == GLFW_PRESS;
        handbrakes = glfwGetKey(m_window.get(), GLFW_KEY_SPACE) == GLFW_PRESS;
        right = glfwGetKey(m_window.get(), GLFW_KEY_D) == GLFW_PRESS;
        left = glfwGetKey(m_window.get(), GLFW_KEY_A) == GLFW_PRESS;
        bool const lightsKeyCurrent = glfwGetKey(m_window.get(), GLFW_KEY_L) == GLFW_PRESS;
        // Rising edge detection
        lights = lightsKeyCurrent && !m_lightsKeyPrev;
        m_lightsKeyPrev = lightsKeyCurrent;
        bool const mapKey = glfwGetKey(m_window.get(), GLFW_KEY_TAB) == GLFW_PRESS;
        cycleMap = mapKey && !m_mapKeyPrev && !ImGui::GetIO().WantCaptureKeyboard;
        m_mapKeyPrev = mapKey;
        bool const cameraKey = glfwGetKey(m_window.get(), GLFW_KEY_C) == GLFW_PRESS;
        cycleCamera = cameraKey && !m_cameraKeyPrev && allowDrivingCapture && !ImGui::GetIO().WantCaptureKeyboard;
        m_cameraKeyPrev = cameraKey;
        bool const zoomIn = glfwGetKey(m_window.get(), GLFW_KEY_KP_ADD) == GLFW_PRESS;
        bool const zoomOut = glfwGetKey(m_window.get(), GLFW_KEY_KP_SUBTRACT) == GLFW_PRESS;
        mapZoom = ImGui::GetIO().WantCaptureKeyboard ? 0 : int(zoomIn && !m_mapZoomInPrev) - int(zoomOut && !m_mapZoomOutPrev);
        m_mapZoomInPrev = zoomIn;
        m_mapZoomOutPrev = zoomOut;
        bool const shiftUpCurrent = glfwGetKey(m_window.get(), GLFW_KEY_RIGHT_BRACKET) == GLFW_PRESS;
        shiftUp = shiftUpCurrent && !m_shiftUpKeyPrev;
        m_shiftUpKeyPrev = shiftUpCurrent;
        bool const shiftDownCurrent = glfwGetKey(m_window.get(), GLFW_KEY_LEFT_BRACKET) == GLFW_PRESS;
        shiftDown = shiftDownCurrent && !m_shiftDownKeyPrev;
        m_shiftDownKeyPrev = shiftDownCurrent;
        reset = glfwGetKey(m_window.get(), GLFW_KEY_BACKSPACE) == GLFW_PRESS;
        lookBehind = allowDrivingCapture && !ImGui::GetIO().WantCaptureKeyboard &&
                     glfwGetKey(m_window.get(), GLFW_KEY_V) == GLFW_PRESS;
        horn = glfwGetKey(m_window.get(), GLFW_KEY_H) == GLFW_PRESS;
        bool *const calls[]{&callBackup, &callRoadblock, &callSpikes};
        for (int i = 0; i < 3; ++i) {
            bool const down = glfwGetKey(m_window.get(), GLFW_KEY_1 + i) == GLFW_PRESS;
            *calls[i] = down && !m_callPrev[i] && allowDrivingCapture && !ImGui::GetIO().WantCaptureKeyboard;
            m_callPrev[i] = down;
        }
        escape = glfwGetKey(m_window.get(), GLFW_KEY_ESCAPE) == GLFW_PRESS;
        camSpeedUp = glfwGetKey(m_window.get(), GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS;

        ScanGamepad(!allowDrivingCapture);

        cameraForwards = accelerate;
        cameraBackwards = brakes;
        cameraLeft = left;
        cameraRight = right;

        // Calculate mouse delta
        double currentX, currentY;
        glfwGetCursorPos(m_window.get(), &currentX, &currentY);
        mouseDeltaX = currentX - cursorX;
        mouseDeltaY = currentY - cursorY;
        cursorX = currentX;
        cursorY = currentY;
        mouseLeft = (glfwGetMouseButton(m_window.get(), GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS);
        mouseRight = (glfwGetMouseButton(m_window.get(), GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS);
        scrollY *= kScrollAttenuation;

        // Cursor Y needs to be inverted
        uiCursorX = cursorX;
        uiCursorY = (Config::get().windowSizeY) - cursorY;

        // Detect a click on the 3D Window by detecting a click that isn't on ImGui
        if (!allowDrivingCapture) {
            m_windowStatus = UI;
            glfwSetInputMode(m_window.get(), GLFW_CURSOR, GLFW_CURSOR_NORMAL);
        } else if (mouseLeft && !ImGui::GetIO().WantCaptureMouse) {
            m_windowStatus = GAME;
            glfwSetInputMode(m_window.get(), GLFW_CURSOR, GLFW_CURSOR_HIDDEN);
        }
        // Escape / Start no longer drops to UI mode here: they open the pause menu, and RaceSession::SetPaused
        // switches modes. Holding the button a frame past closing the menu used to leave the window in UI mode,
        // which freezes the chase camera (it only updates in GAME mode) while the car drives off, and only a
        // mouse click got it back (owner report, gamepad).
    }

    namespace {
        constexpr float kStickDeadzone = 0.08f;
        constexpr float kTriggerDeadzone = 0.03f;

        float Deadzone(float v, float dz) {
            float const a = std::abs(v);
            if (a <= dz) return 0.f;
            return std::copysign(std::min((a - dz) / (1.f - dz), 1.f), v);
        }
        // GLFW reports triggers as -1 (released) .. 1 (pressed).
        float Trigger(float v) {
            return Deadzone(std::clamp((v + 1.f) * 0.5f, 0.f, 1.f), kTriggerDeadzone);
        }
    } // namespace

    void InputManager::ScanGamepad(bool menu) {
        menuActions = {};
        GLFWgamepadstate pad{};
#ifdef ONFS_SDL_PAD
        bool const available = SDLPad::Get().Read(pad);
        if (available != m_sdlActive) {
            m_menuPad = {};
            std::fill(std::begin(m_padPrev), std::end(m_padPrev), 0);
            m_sdlActive = available;
        }
#endif
        if (!m_sdlActive) {
            if (m_gamepadId < 0 || !glfwJoystickIsGamepad(m_gamepadId)) {
                m_menuPad = {};
                m_gamepadId = -1;
                for (int jid = GLFW_JOYSTICK_1; jid <= GLFW_JOYSTICK_LAST; ++jid) {
                    if (glfwJoystickIsGamepad(jid)) {
                        m_gamepadId = jid;
                        break;
                    }
                }
            }
            if (m_gamepadId < 0 || !glfwGetGamepadState(m_gamepadId, &pad)) {
                m_menuPad = {};
                gamepadActive = false;
                return;
            }
        }
        auto held = [&](int b) { return pad.buttons[b] == GLFW_PRESS; };
        if (menu && glfwGetWindowAttrib(m_window.get(), GLFW_FOCUSED)) {
            // A stick still steering when the menu opens must not move through it: the pause menu's
            // first row is the camera view, and steering on switched it (owner report). Ignore the stick
            // until it has been centred once after the menu opened; the D-pad always works.
            float const stickX = pad.axes[GLFW_GAMEPAD_AXIS_LEFT_X], stickY = pad.axes[GLFW_GAMEPAD_AXIS_LEFT_Y];
            if (std::abs(stickX) < .3f && std::abs(stickY) < .3f) m_menuStickArmed = true;
            menuActions = m_menuPad.Poll(
                {held(GLFW_GAMEPAD_BUTTON_DPAD_UP), held(GLFW_GAMEPAD_BUTTON_DPAD_DOWN),
                 held(GLFW_GAMEPAD_BUTTON_DPAD_LEFT), held(GLFW_GAMEPAD_BUTTON_DPAD_RIGHT),
                 held(GLFW_GAMEPAD_BUTTON_A), held(GLFW_GAMEPAD_BUTTON_B)},
                m_menuStickArmed ? stickX : 0.f, m_menuStickArmed ? stickY : 0.f, glfwGetTime());
        } else {
            m_menuPad = {};
            m_menuStickArmed = false;
        }
        auto pressed = [&](int b) { return held(b) && !m_padPrev[b]; };

        float const steer = Deadzone(pad.axes[GLFW_GAMEPAD_AXIS_LEFT_X], kStickDeadzone);
        float const throttle = Trigger(pad.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER]);
        float const brake = Trigger(pad.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER]);

        bool const padUsed = steer != 0.f || throttle > 0.f || brake > 0.f ||
                             std::any_of(std::begin(pad.buttons), std::end(pad.buttons), [](unsigned char b) { return b; });
        bool const keysUsed = accelerate || brakes || left || right || reverse || handbrakes;
        if (padUsed) gamepadActive = true;
        if (keysUsed) gamepadActive = false;

        if (gamepadActive) {
            steeringAxis = steer;
            throttleAxis = throttle;
            brakeAxis = brake;
            // Keep the digital flags meaningful for code that only reads those (camera, menus).
            accelerate |= throttle > 0.5f;
            brakes |= brake > 0.5f;
            left |= steer < -0.5f;
            right |= steer > 0.5f;
            reverse |= held(GLFW_GAMEPAD_BUTTON_B);              // B / Circle
            handbrakes |= held(GLFW_GAMEPAD_BUTTON_X);           // X / Square
            shiftUp |= pressed(GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER);
            shiftDown |= pressed(GLFW_GAMEPAD_BUTTON_LEFT_BUMPER);
            cycleCamera |= pressed(GLFW_GAMEPAD_BUTTON_Y);       // Y / Triangle
            reset |= pressed(GLFW_GAMEPAD_BUTTON_BACK);           // Select / View / Share
            escape |= held(GLFW_GAMEPAD_BUTTON_START);           // Start / Menu / Options: pause menu
            lookBehind |= held(GLFW_GAMEPAD_BUTTON_DPAD_LEFT);
            horn |= held(GLFW_GAMEPAD_BUTTON_LEFT_THUMB);        // L3: horn, or siren in a police car
            lights |= pressed(GLFW_GAMEPAD_BUTTON_RIGHT_THUMB);  // R3
            cycleMap |= pressed(GLFW_GAMEPAD_BUTTON_DPAD_RIGHT);
            callBackup |= pressed(GLFW_GAMEPAD_BUTTON_DPAD_UP);
            callRoadblock |= pressed(GLFW_GAMEPAD_BUTTON_DPAD_RIGHT);
            callSpikes |= pressed(GLFW_GAMEPAD_BUTTON_DPAD_DOWN);
            mapZoom += int(pressed(GLFW_GAMEPAD_BUTTON_DPAD_UP)) - int(pressed(GLFW_GAMEPAD_BUTTON_DPAD_DOWN));
        }
        std::copy(std::begin(pad.buttons), std::end(pad.buttons), m_padPrev);
    }

    void InputManager::Feedback(float dt, float kmh, bool driving) {
#ifdef ONFS_SDL_PAD
        auto const levels = m_feedback.Step(dt, kmh, brakes && brakeAxis == 0 ? 1.f : brakeAxis,
            handbrakes, driving && m_sdlActive && gamepadActive && !reset &&
            glfwGetWindowAttrib(m_window.get(), GLFW_FOCUSED));
        SDLPad::Get().Send(levels);
#else
        (void)dt; (void)kmh; (void)driving;
#endif
    }

    void InputManager::SetDrivingCapture(bool captured) {
        m_windowStatus = captured ? GAME : UI;
        glfwSetInputMode(m_window.get(), GLFW_CURSOR, captured ? GLFW_CURSOR_HIDDEN : GLFW_CURSOR_NORMAL);
        mouseDeltaX = mouseDeltaY = 0;
    }

    void InputManager::ResetCursorPosition() const {
        glfwSetCursorPos(m_window.get(), Config::get().windowSizeX / 2, Config::get().windowSizeY / 2);
    }

    WindowStatus InputManager::GetWindowStatus() const {
        return m_windowStatus;
    }

    void InputManager::ScrollCallback(GLFWwindow *window, double xoffset, double yoffset) {
        auto *inputManager = static_cast<InputManager *>(glfwGetWindowUserPointer(window));
        if (inputManager) {
            inputManager->scrollY = yoffset;
            inputManager->scrollDelta = yoffset;
            ++inputManager->scrollEvent;
        }
    }
} // namespace OpenNFS
