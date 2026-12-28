#include "GLCarModel.h"
#include "../../Util/Utils.h"
#include <array>
#include <map>
#include <tuple>

namespace OpenNFS {
    GLCarModel::GLCarModel(CarGeometry const &geometry, float const specular_damper, float const specular_reflectivity,
                           float const env_reflectivity)
        : GLModel(), CarGeometry(geometry) {
        // Can't call basic constructor as genBuffers() call would run before m_textureIndices was available
        specularDamper = specular_damper;
        specularReflectivity = specular_reflectivity;
        envReflectivity = env_reflectivity;
        _HideCovered();
    }

    GLCarModel::GLCarModel(CarGeometry const &geometry) : GLModel(), CarGeometry(geometry) {
        _HideCovered();
    }

    // Some cars have the same triangle twice, in different paint: the Diablo's black roof lies exactly on a silver one.
    // The first is what is seen, but where the two were rounded differently single pixels of the second came through.
    void GLCarModel::_HideCovered() {
        constexpr std::uint32_t SeeThrough = 0xc;
        std::map<std::array<float, 9>, std::size_t> first;
        for (std::size_t i = 0; i + 2 < m_vertices.size(); i += 3) {
            // The same corners in the same direction, whichever comes first; the back of a panel is another matter.
            auto const before = [](glm::vec3 const &a, glm::vec3 const &b) { return std::tie(a.x, a.y, a.z) < std::tie(b.x, b.y, b.z); };
            std::size_t start = 0;
            for (std::size_t k = 1; k < 3; ++k) if (before(m_vertices[i + k], m_vertices[i + start])) start = k;
            std::array<float, 9> key;
            for (std::size_t k = 0; k < 3; ++k) {
                auto const &v = m_vertices[i + (start + k) % 3];
                key[k * 3] = v.x; key[k * 3 + 1] = v.y; key[k * 3 + 2] = v.z;
            }
            bool const glass = i < m_polygon_flags.size() && (m_polygon_flags[i] & SeeThrough);
            if (first.contains(key)) m_vertices[i + 1] = m_vertices[i + 2] = m_vertices[i];
            else if (!glass) first.emplace(key, i);
        }
    }

    GLCarModel::GLCarModel(GLCarModel &&other) noexcept
        : GLModel(), CarGeometry(std::move(other)), specularDamper(other.specularDamper), specularReflectivity(other.specularReflectivity),
          envReflectivity(other.envReflectivity), vertexBuffer(other.vertexBuffer), uvBuffer(other.uvBuffer),
          normalBuffer(other.normalBuffer), textureIndexBuffer(other.textureIndexBuffer), polyFlagBuffer(other.polyFlagBuffer) {
        // Transfer ownership of GL resources
        VertexArrayID = other.VertexArrayID;
        buffersGenerated = other.buffersGenerated;
        enabled = other.enabled;
        ModelMatrix = other.ModelMatrix;
        RotationMatrix = other.RotationMatrix;
        TranslationMatrix = other.TranslationMatrix;
        // Invalidate source
        other.VertexArrayID = 0;
        other.vertexBuffer = 0;
        other.uvBuffer = 0;
        other.normalBuffer = 0;
        other.textureIndexBuffer = 0;
        other.polyFlagBuffer = 0;
        other.buffersGenerated = false;
    }

    GLCarModel &GLCarModel::operator=(GLCarModel &&other) noexcept {
        if (this != &other) {
            // Clean up existing resources
            if (buffersGenerated) {
                glDeleteBuffers(1, &vertexBuffer);
                glDeleteBuffers(1, &uvBuffer);
                glDeleteBuffers(1, &normalBuffer);
                glDeleteBuffers(1, &textureIndexBuffer);
                glDeleteBuffers(1, &polyFlagBuffer);
                glDeleteVertexArrays(1, &VertexArrayID);
            }
            // Move base class
            CarGeometry::operator=(std::move(other));
            // Transfer ownership
            specularDamper = other.specularDamper;
            specularReflectivity = other.specularReflectivity;
            envReflectivity = other.envReflectivity;
            vertexBuffer = other.vertexBuffer;
            uvBuffer = other.uvBuffer;
            normalBuffer = other.normalBuffer;
            textureIndexBuffer = other.textureIndexBuffer;
            polyFlagBuffer = other.polyFlagBuffer;
            VertexArrayID = other.VertexArrayID;
            buffersGenerated = other.buffersGenerated;
            enabled = other.enabled;
            ModelMatrix = other.ModelMatrix;
            RotationMatrix = other.RotationMatrix;
            TranslationMatrix = other.TranslationMatrix;
            // Invalidate source
            other.VertexArrayID = 0;
            other.vertexBuffer = 0;
            other.uvBuffer = 0;
            other.normalBuffer = 0;
            other.textureIndexBuffer = 0;
            other.polyFlagBuffer = 0;
            other.buffersGenerated = false;
        }
        return *this;
    }

    GLCarModel::~GLCarModel() {
        if (buffersGenerated) {
            glDeleteVertexArrays(1, &VertexArrayID);
            glDeleteBuffers(1, &vertexBuffer);
            glDeleteBuffers(1, &uvBuffer);
            glDeleteBuffers(1, &normalBuffer);
            glDeleteBuffers(1, &textureIndexBuffer);
            glDeleteBuffers(1, &polyFlagBuffer);
        }
    }

    void GLCarModel::UpdateMatrices() {
        if (!buffersGenerated) {
            buffersGenerated = true;
            CHECK_F(GenBuffers(), "Unable to generate GL Buffers for %s Model", name.c_str());
        }
        RotationMatrix = glm::toMat4(orientation);
        TranslationMatrix = glm::translate(glm::mat4(1.0), position);
        ModelMatrix = TranslationMatrix * RotationMatrix;
    }

    void GLCarModel::Render() {
        if (enabled) {
            glBindVertexArray(VertexArrayID);
            glDrawArrays(GL_TRIANGLES, 0, (GLsizei)m_vertices.size());
            glBindVertexArray(0);
        }
    }

    bool GLCarModel::GenBuffers() {
        glGenVertexArrays(1, &VertexArrayID);
        glBindVertexArray(VertexArrayID);

        // Verts
        glGenBuffers(1, &vertexBuffer);
        glBindBuffer(GL_ARRAY_BUFFER, vertexBuffer);
        glBufferData(GL_ARRAY_BUFFER, m_vertices.size() * sizeof(glm::vec3), m_vertices.data(), GL_STATIC_DRAW);
        glVertexAttribPointer(0,              // attribute
                              3,              // size
                              GL_FLOAT,       // type
                              GL_FALSE,       // normalized?
                              0,              // stride
                              (void *)nullptr // array buffer offset
        );
        // 1st attribute buffer : Vertices
        glEnableVertexAttribArray(0);
        // UVs
        glGenBuffers(1, &uvBuffer);
        glBindBuffer(GL_ARRAY_BUFFER, uvBuffer);
        glBufferData(GL_ARRAY_BUFFER, m_uvs.size() * sizeof(glm::vec2), m_uvs.data(), GL_STATIC_DRAW);
        glVertexAttribPointer(1,              // attribute
                              2,              // size
                              GL_FLOAT,       // type
                              GL_FALSE,       // normalized?
                              0,              // stride
                              (void *)nullptr // array buffer offset
        );
        // 2nd attribute buffer : UVs
        glEnableVertexAttribArray(1);
        // Normals
        glGenBuffers(1, &normalBuffer);
        glBindBuffer(GL_ARRAY_BUFFER, normalBuffer);
        glBufferData(GL_ARRAY_BUFFER, m_normals.size() * sizeof(glm::vec3), m_normals.data(), GL_STATIC_DRAW);
        glVertexAttribPointer(2,              // attribute
                              3,              // size
                              GL_FLOAT,       // type
                              GL_TRUE,        // normalized?
                              0,              // stride
                              (void *)nullptr // array buffer offset
        );
        // 3rd attribute buffer : Normals
        glEnableVertexAttribArray(2);
        // Texture Indices
        glGenBuffers(1, &textureIndexBuffer);
        glBindBuffer(GL_ARRAY_BUFFER, textureIndexBuffer);
        glBufferData(GL_ARRAY_BUFFER, m_texture_indices.size() * sizeof(unsigned int), m_texture_indices.data(), GL_STATIC_DRAW);
        glVertexAttribIPointer(3, 1, GL_UNSIGNED_INT, 0, (void *)nullptr);
        // 4th attribute buffer : Texture Indices
        glEnableVertexAttribArray(3);
        // Polygon Flags
        glGenBuffers(1, &polyFlagBuffer);
        glBindBuffer(GL_ARRAY_BUFFER, polyFlagBuffer);
        glBufferData(GL_ARRAY_BUFFER, m_polygon_flags.size() * sizeof(uint32_t), m_polygon_flags.data(), GL_STATIC_DRAW);
        glVertexAttribIPointer(4, 1, GL_UNSIGNED_INT, 0, (void *)nullptr);
        // 5th attribute buffer : Polygon Flags
        glEnableVertexAttribArray(4);

        glBindVertexArray(0);

        return true;
    }
} // namespace OpenNFS
