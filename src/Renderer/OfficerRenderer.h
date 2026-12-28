#pragma once
#include "../Camera/BaseCamera.h"
#include "../Config.h"
#include "../Loaders/OfficerLoader.h"
#include "../Race/TrafficStop.h"
#include "../Util/Logger.h"
#include "Shaders/BaseShader.h"
#include <GL/glew.h>
#include <array>
#include <cmath>
#include <glm/gtc/type_ptr.hpp>
#include <memory>
#include <numbers>
#include <optional>
#include <vector>

namespace OpenNFS {
    // The officers standing beside stopped cars.
    class OfficerRenderer {
        struct Shader final : BaseShader {
            GLint viewProjection{}, view{}, model{}, pictures{};
            Shader() : BaseShader("../shaders/Officer.vert", "../shaders/Officer.frag") { bindAttributes(); getAllUniformLocations(); }
            void bindAttributes() override {
                bindAttribute(0, "vertexPosition");
                bindAttribute(1, "vertexNormal");
                bindAttribute(2, "vertexTexture");
            }
            void getAllUniformLocations() override {
                viewProjection = getUniformLocation("viewProjection");
                view = getUniformLocation("view");
                model = getUniformLocation("model");
                pictures = getUniformLocation("pictures");
            }
            void customCleanup() override {}
            void Load(BaseCamera const &camera) const {
                glm::mat4 const both = camera.projectionMatrix * camera.viewMatrix;
                loadMat4(viewProjection, glm::value_ptr(both));
                loadMat4(view, glm::value_ptr(camera.viewMatrix));
                loadSampler2D(pictures, 0);
            }
            void Place(glm::mat4 const &to) const { loadMat4(model, glm::value_ptr(to)); }
        };
        struct Loaded { bool tried{}; GLuint vao{}, vbo{}, texture{}; GLsizei body{}, shade{}; };

      public:
        OfficerRenderer() = default;
        ~OfficerRenderer() {
            for (auto &model : m_models) {
                glDeleteVertexArrays(1, &model.vao);
                glDeleteBuffers(1, &model.vbo);
                glDeleteTextures(1, &model.texture);
            }
        }
        OfficerRenderer(OfficerRenderer const &) = delete;
        OfficerRenderer &operator=(OfficerRenderer const &) = delete;

        // Ready before the race, not at the first stop.
        void Prepare(unsigned model, bool highStakes) { m_highStakes = highStakes; (void)_Model(model); }
        void Set(std::vector<Officer> officers) { m_officers = std::move(officers); }

        void Render(BaseCamera const &camera, FogParameters const &fog) {
            if (m_officers.empty() || !m_shader) return;
            bool const cull = glIsEnabled(GL_CULL_FACE), blend = glIsEnabled(GL_BLEND);
            glDisable(GL_CULL_FACE);
            m_shader->use();
            m_shader->loadFog(fog);
            m_shader->Load(camera);
            glActiveTexture(GL_TEXTURE0);
            for (auto const &officer : m_officers) {
                auto const &model = _Model(officer.model);
                if (!model.body) continue;
                glm::vec3 const z = officer.facing, y{0, 1, 0}, x = glm::cross(y, z);
                m_shader->Place(glm::mat4(glm::vec4(x, 0), glm::vec4(y, 0), glm::vec4(z, 0), glm::vec4(officer.position, 1)));
                glBindTexture(GL_TEXTURE_2D_ARRAY, model.texture);
                glBindVertexArray(model.vao);
                glDisable(GL_BLEND);
                glDrawArrays(GL_TRIANGLES, 0, model.body);
                glEnable(GL_BLEND);
                glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                glDepthMask(GL_FALSE);
                glDrawArrays(GL_TRIANGLES, model.body, model.shade);
                glDepthMask(GL_TRUE);
            }
            glBindVertexArray(0);
            glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
            BaseShader::unbind();
            if (!blend) glDisable(GL_BLEND);
            if (cull) glEnable(GL_CULL_FACE);
        }

      private:
        Loaded const &_Model(unsigned index) {
            auto &model = m_models[std::min<std::size_t>(index, m_models.size() - 1)];
            if (model.tried) return model;
            model.tried = true;
            auto const source = FindOfficer(RESOURCE_PATH, index, m_highStakes);
            if (!source) {
                LOG(WARNING) << "No model for officer " << index;
                return model;
            }
            if (!m_shader) m_shader = std::make_unique<Shader>();
            auto vertices = source->triangles;
            for (auto &vertex : vertices) vertex.position.y -= source->feet; // stands on its feet
            model.body = GLsizei(vertices.size());
            constexpr int Slices = 16;
            for (int i = 0; i < Slices; ++i)
                for (int corner = 0; corner < 3; ++corner) {
                    float const angle = 2.f * std::numbers::pi_v<float> * float(i + (corner == 2)) / Slices;
                    glm::vec2 const at = corner ? glm::vec2(std::cos(angle), std::sin(angle)) : glm::vec2(0);
                    vertices.push_back({{at.x * .55f, .03f, at.y * .55f}, {0, 1, 0}, at, -1.f});
                }
            model.shade = GLsizei(vertices.size()) - model.body;

            GLint previous{};
            glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &previous);
            glGenVertexArrays(1, &model.vao);
            glGenBuffers(1, &model.vbo);
            glBindVertexArray(model.vao);
            glBindBuffer(GL_ARRAY_BUFFER, model.vbo);
            using Vertex = OfficerModel::Vertex;
            glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(vertices.size() * sizeof(Vertex)), vertices.data(), GL_STATIC_DRAW);
            for (GLuint i = 0; i < 3; ++i) { // position, normal, then u, v and the picture
                glEnableVertexAttribArray(i);
                glVertexAttribPointer(i, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void const *>(i * sizeof(glm::vec3)));
            }
            static_assert(sizeof(Vertex) == 3 * sizeof(glm::vec3));
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            glBindVertexArray(GLuint(previous));

            constexpr GLsizei Size = OfficerModel::PictureSize;
            glGenTextures(1, &model.texture);
            glBindTexture(GL_TEXTURE_2D_ARRAY, model.texture);
            glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, Size, Size, GLsizei(source->pictures.size()), 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            for (std::size_t i = 0; i < source->pictures.size(); ++i)
                glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, GLint(i), Size, Size, 1, GL_RGBA, GL_UNSIGNED_BYTE, source->pictures[i].data());
            glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
            LOG(INFO) << "Officer " << index << ": " << model.body / 3 << " triangles";
            return model;
        }

        std::unique_ptr<Shader> m_shader;
        std::array<Loaded, TrafficStop::Models> m_models;
        std::vector<Officer> m_officers;
        bool m_highStakes{};
    };
}
