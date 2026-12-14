#include "../src/UI/RacePauseMenu.h"
#include <cstdio>

#define PAUSE_CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "Failed: %s\n", #expr); return 1; } } while (false)

int main() {
    using namespace OpenNFS;
    using Action = RacePauseMenu::Action;
    ImGui::CreateContext();
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    unsigned char *pixels{};
    int width{}, height{};
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    io.Fonts->SetTexID(1);
    for (auto size : {ImVec2(640,480), ImVec2(1920,1080), ImVec2(3840,2160), ImVec2(3440,1440)}) {
        io.DisplaySize = size;
        RacePauseMenu menu;
        ParamData params;
        DrivingView view = DrivingView::Near;
        bool fits = true;
        auto frame = [&](MenuActions input = {}) {
            ImGui::NewFrame();
            auto action = menu.Draw(params, view, input);
            auto const &vertices = ImGui::GetForegroundDrawList()->VtxBuffer;
            if (action == Action::None && vertices.Size < 100) fits = false;
            for (auto const &v : vertices)
                if (v.pos.x < 0 || v.pos.x > size.x || v.pos.y < 0 || v.pos.y > size.y) fits = false;
            ImGui::Render();
            return action;
        };
        MenuActions down{.down=true}, accept{.accept=true}, back{.back=true}, left{.left=true}, right{.right=true};
        auto &cfg = Config::get();
        PAUSE_CHECK(frame(accept) == Action::Continue);
        frame(down);
        frame(accept);
        bool const vsync = cfg.graphics.vsync;
        frame(accept);
        PAUSE_CHECK(cfg.graphics.vsync != vsync);
        frame(down);
        cfg.graphics.fps = 60;
        frame(left);
        PAUSE_CHECK(cfg.graphics.fps == 30);
        frame(right);
        PAUSE_CHECK(cfg.graphics.fps == 60);
        frame(back);
        frame(down);
        frame(accept);
        cfg.audio.musicVolume = .35;
        frame(left);
        PAUSE_CHECK(std::abs(cfg.audio.musicVolume - .30) < .001);
        frame(back);
        frame(down);
        frame(accept);
        frame();
        frame(back);
        frame(down);
        frame(accept);
        frame(right);
        PAUSE_CHECK(view == DrivingView::Far);
        frame(back);
        frame(down);
        frame(accept);
        frame(down);
        frame(down);
        bool const mirror = cfg.display.rearViewMirror;
        frame(accept);
        PAUSE_CHECK(cfg.display.rearViewMirror != mirror);
        frame(back);
        // Restart and quit must both default to No.
        frame(down);
        frame(accept);
        PAUSE_CHECK(frame(accept) == Action::None);
        frame(accept);
        frame(down);
        PAUSE_CHECK(frame(accept) == Action::Restart);
        menu.Reset();
        frame({.up=true});
        frame(accept);
        PAUSE_CHECK(frame(accept) == Action::None);
        frame(accept);
        frame(down);
        PAUSE_CHECK(frame(accept) == Action::Quit);
        menu.Reset();
        PAUSE_CHECK(frame(back) == Action::Continue);
        PAUSE_CHECK(fits);
    }
    ImGui::DestroyContext();
}
