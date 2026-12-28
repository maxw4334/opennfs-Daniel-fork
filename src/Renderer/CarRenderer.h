#pragma once

#include "../Camera/BaseCamera.h"
#include "../Physics/Car.h"
#include "../Scene/GlobalLight.h"
#include "Shaders/CarShader.h"
#include "VehicleLampRenderer.h"

namespace OpenNFS {
    class CarRenderer {
      public:
        explicit CarRenderer() = default;
        ~CarRenderer();
        void SetEnvironmentMap(LibOpenNFS::Shared::SkyImage const &image) { m_carShader.SetEnvironmentMap(image); }
        void Render(std::shared_ptr<Car> const &car, BaseCamera const &camera, std::vector<BaseLight const *> const &trackLights,
                    GLuint shadowMapArrayID, bool showroom = false, FogParameters const &fog = {});
        // The see-through windows Render left out. After all cars, so that whatever stands behind a window is there
        // already, the farthest car first.
        void RenderGlass(std::vector<std::shared_ptr<Car>> cars, BaseCamera const &camera, std::vector<BaseLight const *> const &trackLights,
                         GLuint shadowMapArrayID, bool showroom = false, FogParameters const &fog = {});

      private:
        // Create and compile our GLSL programs from the shaders
        CarShader m_carShader;
        VehicleLampRenderer m_lamps;
        std::shared_ptr<LibOpenNFS::Car::MetaData::Cockpit const> m_cockpit;
        GLuint m_cockpitTexture{};
        std::vector<GLCarModel> m_cockpitModels;
        static bool HasGlass(Car const &car) { return car.seeThroughWindows && !car.carBodyModel.m_polygon_flags.empty(); }
        void Prepare(Car &car, BaseCamera const &camera, std::vector<BaseLight const *> const &trackLights, GLuint shadowMapArrayID,
                     bool showroom, FogParameters const &fog, bool interior);
        void PrepareBody(Car &car);
        void PrepareCockpit(std::shared_ptr<LibOpenNFS::Car::MetaData::Cockpit const> const &cockpit);
    };
} // namespace OpenNFS
