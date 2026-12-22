#include "HdrOutput.h"
#include "../Config.h"
#include "../Util/Logger.h"
#include "Shaders/ShaderSet.h"
#include <GL/glew.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <future>
#include <memory>

#ifdef _WIN32
#define NOMINMAX
#include <GL/wglew.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#endif
#include <GLFW/glfw3.h>
#ifdef _WIN32
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif

namespace OpenNFS::HdrOutput {
    namespace {
        using Clock = std::chrono::steady_clock;

        // Floating-point frame the game draws into, resolved to a texture for the output pass.
        struct FrameTarget {
            GLuint drawn{}, colour{}, depth{}, resolved{}, texture{};
            int width{}, height{}, samples{-1};
            void Free() {
                glDeleteFramebuffers(1, &drawn);
                glDeleteFramebuffers(1, &resolved);
                glDeleteRenderbuffers(1, &colour);
                glDeleteRenderbuffers(1, &depth);
                glDeleteTextures(1, &texture);
                *this = {};
            }
            bool Resize(int w, int h, int wanted) {
                if (width == w && height == h && samples == wanted) return true;
                Free();
                GLint limit{}, activeTexture{};
                glGetIntegerv(GL_MAX_SAMPLES, &limit);
                int const count = std::min(wanted, int(limit));
                glGenFramebuffers(1, &drawn);
                glGenRenderbuffers(1, &colour);
                glGenRenderbuffers(1, &depth);
                glBindRenderbuffer(GL_RENDERBUFFER, colour);
                glRenderbufferStorageMultisample(GL_RENDERBUFFER, count, GL_RGBA16F, w, h);
                glBindRenderbuffer(GL_RENDERBUFFER, depth);
                glRenderbufferStorageMultisample(GL_RENDERBUFFER, count, GL_DEPTH24_STENCIL8, w, h);
                glBindRenderbuffer(GL_RENDERBUFFER, 0);
                glBindFramebuffer(GL_FRAMEBUFFER, drawn);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, colour);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depth);
                bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
                glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
                glActiveTexture(GL_TEXTURE0);
                glGenTextures(1, &texture);
                glBindTexture(GL_TEXTURE_2D, texture);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, w, h, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                glBindTexture(GL_TEXTURE_2D, 0);
                glActiveTexture(GLenum(activeTexture));
                glGenFramebuffers(1, &resolved);
                glBindFramebuffer(GL_FRAMEBUFFER, resolved);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
                complete &= glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
                glBindFramebuffer(GL_FRAMEBUFFER, 0);
                if (!complete) { Free(); return false; }
                width = w;
                height = h;
                samples = wanted;
                return true;
            }
        } frame;

        struct Encoder {
            ShaderSet shaders;
            GLuint *program{};
            GLuint vertexArray{};
            Encoder() {
                shaders.SetVersion("330");
                shaders.SetPreambleFile("../shaders/ShaderPreamble.h");
                program = shaders.AddProgramFromExts({"../shaders/HdrOutput.vert", "../shaders/HdrOutput.frag"});
                shaders.UpdatePrograms();
                glGenVertexArrays(1, &vertexArray);
            }
            ~Encoder() { glDeleteVertexArrays(1, &vertexArray); }
        };
        std::unique_ptr<Encoder> encoder;

        bool active{}, preview{};
        float paperNits{203.f}, peakNits{1000.f};
        Levels reported;
        Pattern pattern{Pattern::None};
        float patternArea[4]{};

        // The player's own levels where set, otherwise the screen's.
        void ApplyLevels() {
            auto const &settings = Config::get().graphics;
            paperNits = std::clamp(settings.hdrPaperWhite ? float(settings.hdrPaperWhite) : reported.paperWhite, 80.f, 500.f);
            peakNits = std::max(settings.hdrPeak ? float(settings.hdrPeak) : reported.peak, paperNits * 1.1f);
        }
        std::string status{"Off"};

        // Resolves the frame and encodes it into the given framebuffer.
        void Encode(GLuint destination, bool flip, bool sdr) {
            glDisable(GL_SCISSOR_TEST);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, frame.drawn);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, frame.resolved);
            glBlitFramebuffer(0, 0, frame.width, frame.height, 0, 0, frame.width, frame.height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            GLint program{}, vertexArray{}, viewport[4]{}, activeTexture{}, texture{};
            glGetIntegerv(GL_CURRENT_PROGRAM, &program);
            glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vertexArray);
            glGetIntegerv(GL_VIEWPORT, viewport);
            glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
            glActiveTexture(GL_TEXTURE0);
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
            bool const blend = glIsEnabled(GL_BLEND), depth = glIsEnabled(GL_DEPTH_TEST), cull = glIsEnabled(GL_CULL_FACE);
            glDisable(GL_BLEND);
            glDisable(GL_DEPTH_TEST);
            glDisable(GL_CULL_FACE);
            glBindFramebuffer(GL_FRAMEBUFFER, destination);
            glViewport(0, 0, frame.width, frame.height);
            glUseProgram(*encoder->program);
            auto at = [](char const *name) { return glGetUniformLocation(*encoder->program, name); };
            glUniform1i(at("frame"), 0);
            glUniform1i(at("flipVertically"), flip);
            glUniform1i(at("sdrPreview"), sdr);
            glUniform1f(at("paperWhite"), paperNits);
            glUniform1f(at("peakWhite"), peakNits);
            glUniform1f(at("blackLevel"), float(Config::get().graphics.hdrBlack) * .004f);
            glUniform1i(at("pattern"), int(pattern));
            glUniform4fv(at("patternArea"), 1, patternArea);
            glUniform1f(at("aspect"), float(frame.width) / float(frame.height));
            glBindTexture(GL_TEXTURE_2D, frame.texture);
            glBindVertexArray(encoder->vertexArray);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            glBindVertexArray(GLuint(vertexArray));
            glBindTexture(GL_TEXTURE_2D, GLuint(texture));
            glActiveTexture(GLenum(activeTexture));
            glUseProgram(GLuint(program));
            glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
            if (blend) glEnable(GL_BLEND);
            if (depth) glEnable(GL_DEPTH_TEST);
            if (cull) glEnable(GL_CULL_FACE);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }

#ifdef _WIN32
        template<class T> void Release(T *&object) {
            if (object) object->Release();
            object = nullptr;
        }

        struct Screen {
            bool hdr{};
            float peak{};
            std::string name;
        };

        // The scene arrives through a child window, so the OpenGL window keeps its own pixel format and can go back
        // to ordinary buffer swaps at any time. Mouse input falls through to the game window.
        LRESULT CALLBACK ChildProcedure(HWND window, UINT message, WPARAM first, LPARAM second) {
            if (message == WM_NCHITTEST) return HTTRANSPARENT;
            if (message == WM_ERASEBKGND) return 1;
            return DefWindowProcW(window, message, first, second);
        }

        struct SwapChain {
            HWND child{};
            ID3D11Device *device{};
            ID3D11DeviceContext *context{};
            IDXGIFactory6 *factory{};
            IDXGISwapChain3 *chain{};
            ID3D11Texture2D *shared{};
            HANDLE interop{}, interopObject{};
            GLuint framebuffer{}, renderbuffer{}, pixelBuffer{};
            bool tearing{}, copies{}, own{true};
            int width{}, height{};

            void FreeTarget() {
                if (interopObject) wglDXUnregisterObjectNV(interop, interopObject);
                interopObject = nullptr;
                glDeleteFramebuffers(1, &framebuffer);
                glDeleteRenderbuffers(1, &renderbuffer);
                glDeleteBuffers(1, &pixelBuffer);
                framebuffer = renderbuffer = pixelBuffer = 0;
                Release(shared);
            }
            void Close() {
                FreeTarget();
                if (interop) wglDXCloseDeviceNV(interop);
                interop = nullptr;
                Release(chain);
                Release(context);
                Release(device);
                Release(factory);
                if (child && own) DestroyWindow(child);
                child = nullptr;
                width = height = 0;
                copies = false;
            }
            bool Open(HWND parent) {
                static bool const registered = [] {
                    WNDCLASSW type{};
                    type.lpfnWndProc = ChildProcedure;
                    type.hInstance = GetModuleHandleW(nullptr);
                    type.lpszClassName = L"OpenNFSHdrView";
                    return RegisterClassW(&type) != 0;
                }();
                if (!registered) return false;
                if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory6), reinterpret_cast<void **>(&factory)))) return false;
                // Direct3D must run on the card OpenGL runs on (laptops have two).
                std::string const vendor = reinterpret_cast<char const *>(glGetString(GL_VENDOR));
                UINT const wanted = vendor.find("NVIDIA") != std::string::npos ? 0x10DE
                    : vendor.find("ATI") != std::string::npos || vendor.find("AMD") != std::string::npos ? 0x1002
                    : vendor.find("Intel") != std::string::npos ? 0x8086
                    : vendor.find("Qualcomm") != std::string::npos ? 0x4D4F4351 : 0;
                IDXGIAdapter1 *adapter{}, *chosen{};
                for (UINT i = 0; !chosen && factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
                    DXGI_ADAPTER_DESC1 description{};
                    adapter->GetDesc1(&description);
                    if (description.VendorId == wanted) chosen = adapter;
                    else Release(adapter);
                }
                HRESULT const made = D3D11CreateDevice(chosen, chosen ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
                                                       nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context);
                Release(chosen);
                if (FAILED(made)) return false;
                BOOL allowed{};
                if (SUCCEEDED(factory->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allowed, sizeof allowed))) tearing = allowed;
                RECT area{};
                GetClientRect(parent, &area);
                // ONFS_HDR_DIRECT=1: show the picture in the game's own window instead of one laid over it.
                static bool const direct = std::getenv("ONFS_HDR_DIRECT") != nullptr;
                own = !direct;
                child = direct ? parent : CreateWindowExW(WS_EX_NOPARENTNOTIFY, L"OpenNFSHdrView", L"", WS_CHILD | WS_VISIBLE, 0, 0, area.right, area.bottom,
                                        parent, nullptr, GetModuleHandleW(nullptr), nullptr);
                if (!child) return false;
                DXGI_SWAP_CHAIN_DESC1 description{};
                description.Width = UINT(std::max<LONG>(area.right, 1));
                description.Height = UINT(std::max<LONG>(area.bottom, 1));
                description.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                description.SampleDesc.Count = 1;
                description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
                description.BufferCount = 3;
                description.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
                description.Flags = tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
                IDXGISwapChain1 *first{};
                if (FAILED(factory->CreateSwapChainForHwnd(device, child, &description, nullptr, nullptr, &first))) return false;
                first->QueryInterface(__uuidof(IDXGISwapChain3), reinterpret_cast<void **>(&chain));
                Release(first);
                if (!chain || FAILED(chain->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709))) return false;
                factory->MakeWindowAssociation(child, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
                IDXGIDevice1 *latency{};
                if (SUCCEEDED(device->QueryInterface(__uuidof(IDXGIDevice1), reinterpret_cast<void **>(&latency)))) {
                    latency->SetMaximumFrameLatency(2);
                    Release(latency);
                }
                if (WGLEW_NV_DX_interop2 || WGLEW_NV_DX_interop || wglGetProcAddress("wglDXOpenDeviceNV")) interop = wglDXOpenDeviceNV ? wglDXOpenDeviceNV(device) : nullptr;
                copies = !interop;
                LOG(INFO) << "HDR output: " << (copies ? "copying frames to Direct3D" : "sharing frames with Direct3D") << ", " << vendor;
                return true;
            }
            bool Resize(int w, int h) {
                if (w == width && h == height) return true;
                FreeTarget();
                if (own) SetWindowPos(child, HWND_TOP, 0, 0, w, h, SWP_NOACTIVATE);
                if (FAILED(chain->ResizeBuffers(0, UINT(w), UINT(h), DXGI_FORMAT_UNKNOWN, tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0))) return false;
                chain->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709);
                glGenFramebuffers(1, &framebuffer);
                glGenRenderbuffers(1, &renderbuffer);
                if (!copies) {
                    D3D11_TEXTURE2D_DESC description{};
                    description.Width = UINT(w);
                    description.Height = UINT(h);
                    description.MipLevels = description.ArraySize = 1;
                    description.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                    description.SampleDesc.Count = 1;
                    description.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
                    if (SUCCEEDED(device->CreateTexture2D(&description, nullptr, &shared)))
                        interopObject = wglDXRegisterObjectNV(interop, shared, renderbuffer, GL_RENDERBUFFER, WGL_ACCESS_WRITE_DISCARD_NV);
                    bool complete = interopObject && wglDXLockObjectsNV(interop, 1, &interopObject);
                    if (complete) {
                        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
                        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, renderbuffer);
                        complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
                        glBindFramebuffer(GL_FRAMEBUFFER, 0);
                        wglDXUnlockObjectsNV(interop, 1, &interopObject);
                    }
                    if (!complete) {
                        LOG(WARNING) << "HDR output: sharing with Direct3D failed (" << GetLastError() << "), copying frames instead";
                        FreeTarget();
                        copies = true;
                        glGenFramebuffers(1, &framebuffer);
                        glGenRenderbuffers(1, &renderbuffer);
                    }
                }
                if (copies) {
                    glBindRenderbuffer(GL_RENDERBUFFER, renderbuffer);
                    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA16F, w, h);
                    glBindRenderbuffer(GL_RENDERBUFFER, 0);
                    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
                    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, renderbuffer);
                    bool const complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
                    glBindFramebuffer(GL_FRAMEBUFFER, 0);
                    glGenBuffers(1, &pixelBuffer);
                    glBindBuffer(GL_PIXEL_PACK_BUFFER, pixelBuffer);
                    glBufferData(GL_PIXEL_PACK_BUFFER, GLsizeiptr(w) * h * 8, nullptr, GL_STREAM_READ);
                    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
                    if (!complete) return false;
                }
                width = w;
                height = h;
                return true;
            }
            bool Show(bool vsync) {
                ID3D11Texture2D *back{};
                if (FAILED(chain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void **>(&back)))) return false;
                bool drawn = true;
                if (!copies) {
                    drawn = wglDXLockObjectsNV(interop, 1, &interopObject);
                    if (drawn) {
                        Encode(framebuffer, true, false);
                        drawn = wglDXUnlockObjectsNV(interop, 1, &interopObject);
                    }
                    if (drawn) context->CopyResource(back, shared);
                } else {
                    Encode(framebuffer, true, false);
                    glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffer);
                    glBindBuffer(GL_PIXEL_PACK_BUFFER, pixelBuffer);
                    glReadPixels(0, 0, width, height, GL_RGBA, GL_HALF_FLOAT, nullptr);
                    void const *pixels = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, GLsizeiptr(width) * height * 8, GL_MAP_READ_BIT);
                    if (pixels) context->UpdateSubresource(back, 0, nullptr, pixels, UINT(width) * 8, 0);
                    drawn = pixels && glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
                    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
                    glBindFramebuffer(GL_FRAMEBUFFER, 0);
                }
                Release(back);
                return drawn && SUCCEEDED(chain->Present(vsync ? 1 : 0, !vsync && tearing ? DXGI_PRESENT_ALLOW_TEARING : 0));
            }
        } swapChain;

        // Windows' own state for the monitor under the window. Slow: it asks every graphics card and display.
        Screen ReadScreen(HWND window) {
            Screen screen;
            HMONITOR const monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
            IDXGIFactory1 *factory{};
            if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory)))) return screen;
            IDXGIAdapter1 *adapter{};
            for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
                IDXGIOutput *output{};
                for (UINT j = 0; adapter->EnumOutputs(j, &output) != DXGI_ERROR_NOT_FOUND; ++j) {
                    IDXGIOutput6 *detailed{};
                    DXGI_OUTPUT_DESC1 description{};
                    if (SUCCEEDED(output->QueryInterface(__uuidof(IDXGIOutput6), reinterpret_cast<void **>(&detailed))) &&
                        SUCCEEDED(detailed->GetDesc1(&description)) && description.Monitor == monitor) {
                        screen.hdr = description.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
                        screen.peak = description.MaxLuminance;
                        for (WCHAR const *c = description.DeviceName; *c; ++c) screen.name += char(*c);
                    }
                    Release(detailed);
                    Release(output);
                }
                Release(adapter);
            }
            Release(factory);
            return screen;
        }

        // The level Windows gives ordinary white on this screen ("SDR content brightness").
        float WindowsWhite(std::string const &device) {
            UINT32 paths{}, modes{};
            if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &paths, &modes) != ERROR_SUCCESS) return 0;
            std::vector<DISPLAYCONFIG_PATH_INFO> path(paths);
            std::vector<DISPLAYCONFIG_MODE_INFO> mode(modes);
            if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &paths, path.data(), &modes, mode.data(), nullptr) != ERROR_SUCCESS) return 0;
            for (UINT32 i = 0; i < paths; ++i) {
                DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
                source.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof source, path[i].sourceInfo.adapterId, path[i].sourceInfo.id};
                if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS) continue;
                std::string name;
                for (WCHAR const *c = source.viewGdiDeviceName; *c; ++c) name += char(*c);
                if (name != device) continue;
                DISPLAYCONFIG_SDR_WHITE_LEVEL white{};
                white.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL, sizeof white, path[i].targetInfo.adapterId, path[i].targetInfo.id};
                if (DisplayConfigGetDeviceInfo(&white.header) == ERROR_SUCCESS) return float(white.SDRWhiteLevel) / 1000.f * 80.f;
            }
            return 0;
        }

        // Those questions can hold everything up for tens of milliseconds, so they are asked away from the game thread
        // and only when the answer may have changed: displays reconfigured (HDR switched), the window on another
        // monitor, or the player back from another program.
        struct Watch {
            struct Reading { Screen screen; float white{}; IDXGIFactory1 *factory{}; };
            Screen screen;
            float white{};
            IDXGIFactory1 *factory{};
            HMONITOR monitor{};
            bool focused{true}, stale{true}, known{};
            std::future<Reading> reading;

            void Update(HWND window) {
                using namespace std::chrono_literals;
                if (reading.valid() && reading.wait_for(0s) == std::future_status::ready) Take();
                HMONITOR const under = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
                bool const focus = GetForegroundWindow() == window;
                stale |= under != monitor || (focus && !focused) || (factory && !factory->IsCurrent());
                monitor = under;
                focused = focus;
                if (!stale || reading.valid()) return;
                stale = false;
                reading = std::async(std::launch::async, [window] {
                    Reading result;
                    CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&result.factory));
                    result.screen = ReadScreen(window);
                    if (result.screen.hdr) result.white = WindowsWhite(result.screen.name);
                    return result;
                });
                if (!known) Take(); // at startup, wait for the first answer
            }
            void Take() {
                auto result = reading.get();
                Release(factory);
                factory = result.factory;
                screen = result.screen;
                white = result.white;
                known = true;
            }
        } watch;
#endif
        Clock::time_point nextCheck{};
        int failures{};
    }

    bool Active() { return active; }
    float HighlightBoost() {
        if (!active) return 1.f;
        // Light sources aim for the screen's peak: a boost b in display gamma is b^2.2 in light.
        return std::clamp(std::pow(peakNits / paperNits, 1.f / 2.2f), 1.f, 2.6f);
    }
    std::string Status() { return status; }
    Levels Current() { return {peakNits, paperNits}; }
    Levels Reported() { return reported; }
    void ShowPattern(Pattern which, float left, float top, float right, float bottom) {
        pattern = which;
        patternArea[0] = left; patternArea[1] = top; patternArea[2] = right; patternArea[3] = bottom;
    }

    void BeginFrame(GLFWwindow *window) {
        auto const &settings = Config::get().graphics;
        static bool const barred = std::getenv("ONFS_HDR_OFF") != nullptr; // rescue switch if HDR shows nothing
        if (barred) { status = "Off"; return; }
        int width{}, height{};
        glfwGetFramebufferSize(window, &width, &height);
        static bool const forcePreview = std::getenv("ONFS_HDR_PREVIEW") != nullptr;
#ifdef _WIN32
        static bool const forced = std::getenv("ONFS_HDR_FORCE") != nullptr; // use the HDR path whatever Windows reports
        HWND const handle = glfwGetWin32Window(window);
        auto const now = Clock::now();
        if (!settings.hdr) {
            if (active) { swapChain.Close(); active = false; }
            status = "Off";
            nextCheck = {};
            failures = 0;
        } else if (now >= nextCheck) {
            nextCheck = now + std::chrono::seconds(1);
            watch.Update(handle);
            auto const &screen = watch.screen;
            bool const wanted = (screen.hdr || forced) && failures < 3;
            if (wanted) {
                float const white = watch.white;
                reported.paperWhite = std::clamp(white > 1.f ? white : 203.f, 80.f, 500.f);
                // Screens that report nothing useful get a typical HDR peak.
                reported.peak = screen.peak >= 250.f ? std::min(screen.peak, 4000.f) : 1000.f;
                ApplyLevels();
            }
            if (active && !wanted) { swapChain.Close(); active = false; }
            else if (!active && wanted) {
                active = swapChain.Open(handle);
                if (active) LOG(INFO) << "HDR on: white " << paperNits << " nits, peak " << peakNits << " nits";
                else { swapChain.Close(); ++failures; LOG(WARNING) << "HDR output could not start"; }
            }
            status = active ? "On, " + std::to_string(int(peakNits)) + " nits" : wanted || failures ? "Unavailable" : "Windows HDR is off";
        }
#endif
        if (forcePreview) {
            preview = active = settings.hdr;
            status = active ? "Preview" : "Off";
        }
        pattern = Pattern::None;
        ApplyLevels();
        if (active && !encoder) {
            encoder = std::make_unique<Encoder>();
            if (!encoder->program || !*encoder->program) {
                LOG(WARNING) << "HDR output shader failed";
                failures = 3;
                encoder.reset();
                active = false;
#ifdef _WIN32
                swapChain.Close();
#endif
            }
        }
        if (active && width > 0 && height > 0) {
            if (frame.Resize(width, height, settings.samples)) glBindFramebuffer(GL_FRAMEBUFFER, frame.drawn);
            else {
                LOG(WARNING) << "HDR frame target failed at " << width << "x" << height;
                failures = 3;
                nextCheck = {};
            }
        }
    }

    namespace {
        // At most this many frames wait for the graphics card. Swapping buffers does that for OpenGL, and here nothing
        // is ever swapped: frames drawn while minimised or resized were not even handed over, and simply piled up.
        struct Backlog {
            std::array<GLsync, 3> frames{};
            std::size_t next{};
            // False when the card has not finished a frame for two seconds.
            bool Hold() {
                auto &oldest = frames[next];
                bool finished = true;
                if (oldest) {
                    auto const result = glClientWaitSync(oldest, GL_SYNC_FLUSH_COMMANDS_BIT, 2'000'000'000ull);
                    finished = result == GL_ALREADY_SIGNALED || result == GL_CONDITION_SATISFIED;
                    glDeleteSync(oldest);
                }
                oldest = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
                glFlush();
                next = (next + 1) % frames.size();
                return finished;
            }
            void Free() {
                for (auto &one : frames) {
                    if (one) glDeleteSync(one);
                    one = nullptr;
                }
            }
        } backlog;
    }

    bool Present(GLFWwindow *window, bool vsync) {
        if (!active) return false;
        if (!preview && !backlog.Hold()) LOG(WARNING) << "HDR output: the graphics card is not keeping up";
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if (preview) {
            if (frame.width) Encode(0, false, true);
            return false;
        }
#ifdef _WIN32
        int width{}, height{};
        glfwGetFramebufferSize(window, &width, &height);
        if (width <= 0 || height <= 0) return true; // minimised
        if (width != frame.width || height != frame.height) return true; // resized during the frame
        if (swapChain.Resize(width, height) && swapChain.Show(vsync)) return true;
        LOG(WARNING) << "HDR output lost; back to SDR";
        swapChain.Close();
        active = false;
        ++failures;
        nextCheck = Clock::now() + std::chrono::seconds(2);
#endif
        (void)window;
        (void)vsync;
        return false;
    }

    void Shutdown() {
        backlog.Free();
#ifdef _WIN32
        if (watch.reading.valid()) watch.Take(); // still asking Windows about the screen
        Release(watch.factory);
        glFinish();
        swapChain.Close();
#endif
        if (frame.width) frame.Free();
        encoder.reset();
        active = false;
    }
}
