#pragma once

#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <memory>
#include "MenuPad.h"
#include "PadFeedback.h"

namespace OpenNFS {
    enum WindowStatus : uint8_t {
        UI,
        GAME
    };

    // Attenuate scroll towards 0 over time
    constexpr double kScrollAttenuation = 0.85;

    class InputManager {
      public:
        bool accelerate{};
        bool reverse{};
        bool brakes{};
        bool handbrakes{};
        bool left{};
        bool right{};
        bool lights{};
        bool cycleMap{};
        bool cycleCamera{};
        int mapZoom{};
        bool shiftUp{};
        bool shiftDown{};
        bool reset{};
        bool lookBehind{}; // held in driving views
        bool horn{};   // held
        // Pressed: a police player's radio calls (1, 2, 3; D-pad up, right, down).
        bool callBackup{}, callRoadblock{}, callSpikes{};
        bool escape{};
        bool cameraForwards{};
        bool cameraBackwards{};
        bool cameraLeft{};
        bool cameraRight{};
        double cursorX{};
        double cursorY{};
        double uiCursorX{};
        double uiCursorY{};
        bool mouseLeft{};
        bool mouseRight{};
        bool camSpeedUp{};
        double scrollY{};
        double scrollDelta{};
        uint64_t scrollEvent{}; // Discrete events for menus; scrollY remains damped for cameras.
        double mouseDeltaX{};
        double mouseDeltaY{};
        // Gamepad (Xbox / DualSense / Switch Pro etc. through GLFW's gamepad mappings)
        MenuActions menuActions{};
        bool gamepadActive{};    // true while the most recent driving input came from a pad
        float steeringAxis{};    // -1 .. 1, deadzone and curve applied
        float throttleAxis{};    // 0 .. 1
        float brakeAxis{};       // 0 .. 1

        explicit InputManager(std::shared_ptr<GLFWwindow> const &window);
        void Scan(bool allowDrivingCapture = true);
        // Take the window back from another state's input.
        void Attach() { glfwSetWindowUserPointer(m_window.get(), this); }
        void Feedback(float dt, float kmh, bool driving);
        void SetDrivingCapture(bool captured);
        void ResetCursorPosition() const;
        [[nodiscard]] WindowStatus GetWindowStatus() const;

      private:
        PadFeedback m_feedback;
        bool m_sdlActive{};
        MenuPad m_menuPad;
        bool m_menuStickArmed{};
        void ScanGamepad(bool menu);
        int m_gamepadId{-1};
        unsigned char m_padPrev[GLFW_GAMEPAD_BUTTON_LAST + 1]{};
        std::shared_ptr<GLFWwindow> m_window;
        WindowStatus m_windowStatus{GAME};
        bool m_lightsKeyPrev{};
        bool m_mapKeyPrev{};
        bool m_cameraKeyPrev{};
        bool m_mapZoomInPrev{}, m_mapZoomOutPrev{};
        bool m_callPrev[3]{};
        bool m_shiftUpKeyPrev{};
        bool m_shiftDownKeyPrev{};

        static void ScrollCallback(GLFWwindow *window, double xoffset, double yoffset);
    };
} // namespace OpenNFS
