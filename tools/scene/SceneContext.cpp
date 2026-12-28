#include <cstdlib>
#include "SceneContext.h"
#include "../../src/Renderer/Renderer.h"
#include <backends/imgui_impl_opengl3.h>
#include <implot.h>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace OpenNFS::Tools {
    namespace {
        NFSVersion ParseVersion(std::string const &name) {
            if (name == "2")
                return NFSVersion::NFS_2;
            if (name == "se")
                return NFSVersion::NFS_2_SE;
            if (name == "2ps1")
                return NFSVersion::NFS_2_PS1;
            if (name == "3")
                return NFSVersion::NFS_3;
            if (name == "4ps1")
                return NFSVersion::NFS_4_PS1;
            if (name == "ps1")
                return NFSVersion::NFS_3_PS1;
            if (name == "4")
                return NFSVersion::NFS_4;
            throw std::invalid_argument("Unknown game version: " + name);
        }
        bool LegacyTrack(NFSVersion version) {
            return version != NFSVersion::NFS_3 && version != NFSVersion::NFS_4;
        }
    } // namespace

    SceneOptions SceneOptions::Parse(int argc, char **argv) {
        if (argc < 7 || argc > 9)
            throw std::invalid_argument(
                "Usage: RaceSceneProbe 2|se|2ps1|3|ps1|4|4ps1 track car road-row day|night output-prefix [scenario] [car-version]");
        SceneOptions result;
        result.version = ParseVersion(argv[1]);
        result.trackName = argv[2];
        result.carName = argv[3];
        result.roadRow = argv[4];
        if (std::string(argv[5]) != "day" && std::string(argv[5]) != "night")
            throw std::invalid_argument("Lighting must be day or night");
        result.night = std::string(argv[5]) == "night";
        result.output = argv[6];
        if (argc >= 8)
            result.mode = argv[7];
        result.carVersion = result.Bullet() || LegacyTrack(result.version) ? NFSVersion::NFS_4 : result.version;
        result.explicitCarVersion = argc == 9;
        if (result.explicitCarVersion)
            result.carVersion = ParseVersion(argv[8]);
        return result;
    }

    SceneContext::SceneContext(SceneOptions chosen) : options(std::move(chosen)), logger(std::make_shared<Logger>()) {
        try {
            auto &config = Config::get();
            // ONFS_PROBE_SMALL=1: a tiny picture, for sessions checked by their log.
            bool const small = std::getenv("ONFS_PROBE_SMALL") != nullptr;
            int const width = small ? 160 : Width, height = small ? 90 : Height;
            config.resX = config.windowSizeX = width;
            config.resY = config.windowSizeY = height;
            if (small) config.graphics.shadowSize = 1024;
            config.display.debugOverlay = false;
            config.display.raceHud = true;
            config.race.physicsModel = options.Bullet() || options.explicitCarVersion || LegacyTrack(options.version) ? PhysicsModel::BULLET
                                       : options.version == NFSVersion::NFS_3 ? PhysicsModel::NFS3_PC
                                                                              : PhysicsModel::NFS4_PC;
            // ONFS_PROBE_PHYSICS=nfs3 tests the original NFS3 model on PS1 tracks with a PC NFS3 car.
            if (auto const *skill = std::getenv("ONFS_AI_SKILL")) config.race.aiSkill = std::stof(skill);
            if (auto const *forced = std::getenv("ONFS_PROBE_PHYSICS"); forced && std::string(forced) == "nfs3")
                config.race.physicsModel = PhysicsModel::NFS3_PC;
            if (auto const *forced = std::getenv("ONFS_PROBE_PHYSICS"); forced && std::string(forced) == "nfs4")
                Config::get().race.physicsModel = PhysicsModel::NFS4_PC;
            if (options.Bullet() || options.Particles())
                config.race.automaticTransmission = true;
            m_glfw = glfwInit();
            if (!m_glfw)
                throw std::runtime_error("GLFW failed");
            glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
            glfwWindowHint(GLFW_OPENGL_DEBUG_CONTEXT, GLFW_TRUE);
            glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
            glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
            glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
            window = {glfwCreateWindow(width, height, "Race scene probe", nullptr, nullptr), glfwDestroyWindow};
            if (!window)
                throw std::runtime_error("Hidden GL context failed");
            glfwMakeContextCurrent(window.get());
            glewExperimental = GL_TRUE;
            if (glewInit() != GLEW_OK)
                throw std::runtime_error("GLEW failed");
            while (glGetError() != GL_NO_ERROR) {
            }
            glEnable(GL_DEBUG_OUTPUT);
            glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
            glDebugMessageCallback(
                [](GLenum, GLenum type, GLuint, GLenum, GLsizei, GLchar const *message, void const *) {
                    if (type == GL_DEBUG_TYPE_ERROR)
                        std::cerr << "GL driver: " << message << '\n';
                },
                nullptr);
            glEnable(GL_DEPTH_TEST);
            glEnable(GL_BLEND);
            glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            glViewport(0, 0, width, height);
            ImGui::CreateContext();
            m_imgui = true;
            ImPlot::CreateContext();
            m_implot = true;
            ImGui::GetIO().IniFilename = nullptr;
            m_glfwBackend = ImGui_ImplGlfw_InitForOpenGL(window.get(), true);
            m_glBackend = ImGui_ImplOpenGL3_Init("#version 330 core");
            if (!m_glfwBackend || !m_glBackend)
                throw std::runtime_error("ImGui backend initialization failed");
        } catch (...) {
            Close();
            throw;
        }
    }

    SceneContext::~SceneContext() {
        Close();
    }
    void SceneContext::Close() {
        if (m_glBackend)
            ImGui_ImplOpenGL3_Shutdown();
        if (m_glfwBackend)
            ImGui_ImplGlfw_Shutdown();
        if (m_implot)
            ImPlot::DestroyContext();
        if (m_imgui)
            ImGui::DestroyContext();
        window.reset();
        if (m_glfw)
            glfwTerminate();
        m_glBackend = m_glfwBackend = m_implot = m_imgui = m_glfw = false;
    }
} // namespace OpenNFS::Tools
