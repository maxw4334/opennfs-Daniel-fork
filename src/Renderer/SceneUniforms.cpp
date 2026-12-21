#include "SceneUniforms.h"
#include <GL/glew.h>
#include <algorithm>
#include <cstddef>

namespace OpenNFS::SceneUniforms {
    namespace {
        struct Block { // std140
            float light{1}, boost{1}, headlights{0}, padding{};
            float position[MAX_SPOTLIGHTS][4]{};  // xyz, cosine of the inner cone
            float direction[MAX_SPOTLIGHTS][4]{}; // xyz, cosine of the outer cone
            float colour[MAX_SPOTLIGHTS][4]{};
        } block;
        void Upload(std::size_t offset, std::size_t bytes, void const *data) {
            Ensure();
            GLint buffer{};
            glGetIntegeri_v(GL_UNIFORM_BUFFER_BINDING, 0, &buffer);
            glBindBuffer(GL_UNIFORM_BUFFER, GLuint(buffer));
            glBufferSubData(GL_UNIFORM_BUFFER, GLintptr(offset), GLsizeiptr(bytes), data);
            glBindBuffer(GL_UNIFORM_BUFFER, 0);
        }
    }
    void Ensure() {
        GLint bound{};
        glGetIntegeri_v(GL_UNIFORM_BUFFER_BINDING, 0, &bound);
        if (bound) return;
        block = {};
        GLuint buffer{};
        glGenBuffers(1, &buffer);
        glBindBuffer(GL_UNIFORM_BUFFER, buffer);
        glBufferData(GL_UNIFORM_BUFFER, sizeof block, &block, GL_DYNAMIC_DRAW);
        glBindBufferBase(GL_UNIFORM_BUFFER, 0, buffer);
        glBindBuffer(GL_UNIFORM_BUFFER, 0);
    }
    void Set(float light, float boost) {
        if (block.light == light && block.boost == boost) return;
        block.light = light;
        block.boost = boost;
        Upload(0, 2 * sizeof(float), &block);
    }
    void SetHeadlights(std::span<Spotlight const> lights) {
        std::size_t const count = std::min<std::size_t>(lights.size(), MAX_SPOTLIGHTS);
        if (!count && block.headlights == 0) return;
        block.headlights = float(count);
        for (std::size_t i = 0; i < count; ++i) {
            auto const &light = lights[i];
            for (int axis = 0; axis < 3; ++axis) {
                block.position[i][axis] = light.position[axis];
                block.direction[i][axis] = light.direction[axis];
                block.colour[i][axis] = light.colour[axis];
            }
            block.position[i][3] = light.innerCutOff;
            block.direction[i][3] = light.outerCutOff;
        }
        Upload(0, sizeof block, &block);
    }
    float Light() { return block.light; }
    float Boost() { return block.boost; }
}
