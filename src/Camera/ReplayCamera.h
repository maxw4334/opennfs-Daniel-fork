#pragma once
#include "BaseCamera.h"
#include "../Config.h"

namespace OpenNFS {
    // Goes where it is told: the replay's director does the choosing.
    class ReplayCamera : public BaseCamera {
      public:
        explicit ReplayCamera(InputManager const &input) : BaseCamera(FREE_LOOK, input) {}
        void Aim(glm::vec3 eye, glm::vec3 target, glm::vec3 up, float lensDegrees) {
            position = eye;
            viewMatrix = glm::lookAt(eye, target, up);
            float const width = float(Config::get().resX), height = float(Config::get().resY);
            projectionMatrix = glm::perspective(glm::radians(lensDegrees), width > 0 && height > 0 ? width / height : 16.f / 9.f, .05f, 4000.f);
        }
    };
}
