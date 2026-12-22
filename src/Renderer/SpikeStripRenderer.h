#pragma once
#include "../Camera/BaseCamera.h"
#include "../Race/PursuitSupport.h"
#include "Shaders/BaseShader.h"
#include <GL/glew.h>
#include <glm/gtc/type_ptr.hpp>
#include <memory>
#include <optional>
#include <vector>

namespace OpenNFS {
    // The police spike strip: a flat dark belt across the lane with rows of steel points and a yellow edge.
    class SpikeStripRenderer {
        struct Shader final : BaseShader {
            GLint viewProjection{}, view{};
            Shader() : BaseShader("../shaders/SpikeStrip.vert", "../shaders/SpikeStrip.frag") { bindAttributes(); getAllUniformLocations(); }
            void bindAttributes() override {
                bindAttribute(0, "vertexPosition");
                bindAttribute(1, "vertexNormal");
                bindAttribute(2, "vertexColour");
            }
            void getAllUniformLocations() override {
                viewProjection = getUniformLocation("viewProjection");
                view = getUniformLocation("view");
            }
            void customCleanup() override {}
            void Load(BaseCamera const &camera) const {
                glm::mat4 const both = camera.projectionMatrix * camera.viewMatrix;
                loadMat4(viewProjection, glm::value_ptr(both));
                loadMat4(view, glm::value_ptr(camera.viewMatrix));
            }
        };
        struct Vertex { glm::vec3 position, normal, colour; };

      public:
        SpikeStripRenderer() : m_shader(std::make_unique<Shader>()) {} // compiled while loading, not at the first strip
        ~SpikeStripRenderer() {
            glDeleteVertexArrays(1, &m_vao);
            glDeleteBuffers(1, &m_vbo);
        }
        SpikeStripRenderer(SpikeStripRenderer const &) = delete;
        SpikeStripRenderer &operator=(SpikeStripRenderer const &) = delete;

        static std::vector<Vertex> Build(SpikeStrip const &strip) {
            constexpr float HalfDepth = .5f, Belt = .04f, Height = .15f, Spacing = .2f;
            constexpr glm::vec3 Rubber{.09f, .09f, .1f}, Edge{.85f, .68f, .1f}, Steel{.72f, .74f, .78f};
            std::vector<Vertex> out;
            auto at = [&](float across, float along, float up) { return strip.centre + strip.right * across + strip.forward * along + strip.up * up; };
            auto triangle = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 colour) {
                glm::vec3 normal = glm::normalize(glm::cross(b - a, c - a));
                if (glm::dot(normal, strip.up) < 0.f) normal = -normal;
                for (auto const &p : {a, b, c}) out.push_back({p, normal, colour});
            };
            auto quad = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d, glm::vec3 colour) { triangle(a, b, c, colour); triangle(a, c, d, colour); };
            quad(at(strip.from, -HalfDepth, Belt), at(strip.to, -HalfDepth, Belt), at(strip.to, HalfDepth, Belt), at(strip.from, HalfDepth, Belt), Rubber);
            for (float const side : {-1.f, 1.f})
                quad(at(strip.from, side * HalfDepth, Belt + .005f), at(strip.to, side * HalfDepth, Belt + .005f),
                     at(strip.to, side * (HalfDepth - .14f), Belt + .005f), at(strip.from, side * (HalfDepth - .14f), Belt + .005f), Edge);
            int const count = int(strip.Length() / Spacing);
            for (int i = 0; i < count; ++i)
                for (int line = 0; line < 3; ++line) {
                    float const x = strip.from + Spacing * (float(i) + .5f + (line == 1 ? .5f : 0.f)), z = (float(line) - 1.f) * .22f, half = .035f;
                    if (x > strip.to - half) continue;
                    glm::vec3 const tip = at(x, z, Belt + Height);
                    glm::vec3 const base[]{at(x - half, z - half, Belt), at(x + half, z - half, Belt), at(x + half, z + half, Belt), at(x - half, z + half, Belt)};
                    for (int k = 0; k < 4; ++k) triangle(base[k], base[(k + 1) % 4], tip, Steel);
                }
            return out;
        }

        void Set(std::optional<SpikeStrip> const &strip) {
            if (!strip) { m_count = 0; return; }
            if (m_count && m_shown.centre == strip->centre && m_shown.from == strip->from) return;
            m_shown = *strip;
            auto const vertices = Build(*strip);
            if (!m_vao) { glGenVertexArrays(1, &m_vao); glGenBuffers(1, &m_vbo); }
            GLint previous{};
            glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &previous);
            glBindVertexArray(m_vao);
            glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
            glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(vertices.size() * sizeof(Vertex)), vertices.data(), GL_STATIC_DRAW);
            for (GLuint i = 0; i < 3; ++i) {
                glEnableVertexAttribArray(i);
                glVertexAttribPointer(i, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), reinterpret_cast<void const *>(i * sizeof(glm::vec3)));
            }
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            glBindVertexArray(GLuint(previous));
            m_count = GLsizei(vertices.size());
        }

        void Render(BaseCamera const &camera, FogParameters const &fog) {
            if (!m_count) return;
            if (!m_shader) m_shader = std::make_unique<Shader>();
            bool const cull = glIsEnabled(GL_CULL_FACE);
            glDisable(GL_CULL_FACE);
            m_shader->use();
            m_shader->loadFog(fog);
            m_shader->Load(camera);
            glBindVertexArray(m_vao);
            glDrawArrays(GL_TRIANGLES, 0, m_count);
            glBindVertexArray(0);
            BaseShader::unbind();
            if (cull) glEnable(GL_CULL_FACE);
        }

      private:
        std::unique_ptr<Shader> m_shader;
        SpikeStrip m_shown;
        GLuint m_vao{}, m_vbo{};
        GLsizei m_count{};
    };
}
