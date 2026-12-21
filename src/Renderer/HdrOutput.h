#pragma once
#include <string>

struct GLFWwindow;

namespace OpenNFS::HdrOutput {
    // Draws the whole frame into a floating-point target and shows it through a Windows HDR (scRGB) swap chain when
    // the monitor under the window has HDR switched on. Everywhere else the game draws and swaps exactly as before.
    void BeginFrame(GLFWwindow *window);
    // Shows the finished frame. False: HDR is not in use, swap buffers as usual.
    bool Present(GLFWwindow *window, bool vsync);
    void Shutdown();
    [[nodiscard]] bool Active();
    // How far light sources may exceed white in display gamma; 1 without HDR.
    [[nodiscard]] float HighlightBoost();
    struct Levels { float peak{1000}, paperWhite{203}; };
    [[nodiscard]] Levels Current();  // nits in use now
    [[nodiscard]] Levels Reported(); // what Windows says about this screen
    // Calibration: draws a test pattern over part of the finished frame, in fractions of it from the top left. Holds
    // for one frame.
    enum class Pattern { None, Peak, PaperWhite, Black };
    void ShowPattern(Pattern pattern, float left, float top, float right, float bottom);
    [[nodiscard]] std::string Status(); // one short line for the options menu
}
