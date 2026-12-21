#pragma once
#include "../../shaders/ShaderPreamble.h"
#include "../Scene/Spotlight.h"
#include <span>

namespace OpenNFS {
    // Per-frame lighting values every shader can read through the preamble's SceneLighting block (binding 0).
    // The buffer belongs to the current GL context and starts with neutral daytime values.
    namespace SceneUniforms {
        void Ensure();
        // light: brightness of unlit night scenery (1 = as authored). boost: how far light sources may exceed
        // diffuse white, in display gamma (1 on an SDR screen).
        void Set(float light, float boost);
        void SetHeadlights(std::span<Spotlight const> lights); // nearest first
        [[nodiscard]] float Light();
        [[nodiscard]] float Boost();
    }
}
