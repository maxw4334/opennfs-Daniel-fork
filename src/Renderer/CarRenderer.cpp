#include "CarRenderer.h"
#include <GLFW/glfw3.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <cstdio>
#include "../Util/Utils.h"
#include <map>
#include <cstdlib>

namespace OpenNFS {
    void CarRenderer::Render(std::shared_ptr<Car> const &car, BaseCamera const &camera, std::vector<BaseLight const *> const &trackLights,
                             GLuint const shadowMapArrayID, bool const showroom, FogParameters const &fog) {
        bool const interior = camera.interiorVehicle == car.get();
        if (interior) {
            PrepareCockpit(car->assetData.metadata.cockpit);
            if (!m_cockpit) return;
            if (m_cockpitModels.empty()) {
                auto const size = ImGui::GetIO().DisplaySize;
                ImGui::GetBackgroundDrawList()->AddImage(m_cockpitTexture, {0, 0}, size);
                return;
            }
        }
        Prepare(*car, camera, trackLights, shadowMapArrayID, showroom, fog, interior);

        if (interior) {
            m_carShader.setMultiTextured(false);
            m_carShader.setPolyFlagged(false);
            m_carShader.loadCarTexture(m_cockpitTexture);
            m_carShader.loadSpecular(1.f, 0.f, 0.f);
            for (std::size_t index = 0; index < m_cockpitModels.size(); ++index) {
                using Lighting = LibOpenNFS::Car::MetaData::Cockpit::Lighting;
                auto const lighting = index < m_cockpit->meshLighting.size() ? m_cockpit->meshLighting[index] : Lighting::Always;
                if ((lighting == Lighting::LightsOn && !car->vehicleState.headlightsActive) ||
                    (lighting == Lighting::LightsOff && car->vehicleState.headlightsActive)) continue;
                auto &model = m_cockpitModels[index];
                auto const transform = glm::translate(glm::mat4(1), car->carBodyModel.position) *
                    glm::mat4_cast(car->carBodyModel.orientation) * glm::translate(glm::mat4(1), model.initialPosition);
                m_carShader.loadTransformationMatrix(transform);
                model.Render();
            }
            m_carShader.unbind();
            return;
        }

        // Render the Car models
        for (auto &misc_model : car->miscModels) {
            m_carShader.loadTransformationMatrix(misc_model.ModelMatrix);
            m_carShader.loadSpecular(misc_model.specularDamper, 0, 0);
            misc_model.Render();
        }

        m_carShader.loadDepthBias(car->assetData.metadata.wheelDepthBiasMetres);
        m_carShader.loadTransformationMatrix(car->leftFrontWheelModel.ModelMatrix);
        m_carShader.loadSpecular(car->leftFrontWheelModel.specularDamper, 0, 0);
        car->leftFrontWheelModel.Render();

        m_carShader.loadTransformationMatrix(car->leftRearWheelModel.ModelMatrix);
        m_carShader.loadSpecular(car->leftRearWheelModel.specularDamper, 0, 0);
        car->leftRearWheelModel.Render();

        m_carShader.loadTransformationMatrix(car->rightFrontWheelModel.ModelMatrix);
        m_carShader.loadSpecular(car->rightFrontWheelModel.specularDamper, 0, 0);
        car->rightFrontWheelModel.Render();

        m_carShader.loadTransformationMatrix(car->rightRearWheelModel.ModelMatrix);
        m_carShader.loadSpecular(car->rightRearWheelModel.specularDamper, 0, 0);
        car->rightRearWheelModel.Render();

        PrepareBody(*car);
        m_carShader.setGlass(HasGlass(*car) ? CarShader::Glass::LeaveOut : CarShader::Glass::WithBody);
        car->carBodyModel.Render();
        m_carShader.setGlass(CarShader::Glass::WithBody);

        m_carShader.unbind();
        if (!showroom) {
            glm::vec3 const forward = glm::normalize(car->leftHeadLight.direction);
            auto drawLamp = [&](glm::vec3 position, glm::vec3 direction, glm::vec3 colour, float radius) {
                glm::vec3 const toCamera = camera.position - position;
                float const distance = glm::length(toCamera);
                if (distance <= .001f) return;
                float const facing = glm::clamp(glm::dot(toCamera / distance, direction) * 2.f, 0.f, 1.f);
                if (facing <= 0) return;
                m_lamps.Draw(camera.projectionMatrix, camera.viewMatrix, position + direction * (car->vehicleState.emergencyLights ? .16f : .025f),
                             colour * facing, radius, fog);
            };
            static bool const forceEmergency = std::getenv("ONFS_FORCE_EMERGENCY") != nullptr;
            bool const emergency = car->vehicleState.emergencyLights || forceEmergency;
            float const clock = static_cast<float>(glfwGetTime());
            bool const phase = std::fmod(clock, .5f) < .25f;
            if (car->vehicleState.headlightsActive || emergency) {
                // Wig-wag: headlights alternate while the emergency lights run.
                float const radius=emergency ? .38f : .18f;
                if (!emergency || phase) drawLamp(car->leftHeadLight.position, forward, {1, .95f, .85f}, radius);
                if (!emergency || !phase) drawLamp(car->rightHeadLight.position, forward, {1, .95f, .85f}, radius);
            }
            if (emergency) {
                // Roof lightbar: red and blue lamps swapping, with a quick double strobe, seen from all round.
                auto const half = car->assetData.metadata.nfs3ModelHalfSize;
                float const roof = car->roofHeight + .12f;
                float const spread = half.x > .1f ? half.x * .4f : .35f;
                float const back = half.z > .1f ? -half.z * .08f : 0.f;
                glm::mat4 const &model = car->carBodyModel.ModelMatrix;
                float const pulse = std::fmod(clock * 8.f, 1.f) < .65f ? 1.f : .25f;
                glm::vec3 const red{1.f, .08f, .05f}, blue{.1f, .25f, 1.f};
                // High Stakes marks every siren lamp in the model: S, colour, then E or O for the half it flashes in.
                bool marked = false;
                if (car->assetData.tag == NFSVersion::NFS_4)
                    for (std::size_t i = 0; i < car->assetData.metadata.dummies.size(); ++i) {
                        auto const &dummy = car->assetData.metadata.dummies[i];
                        if (dummy.name.size() < 4 || dummy.name[0] != 'S' || std::string_view("RBWY").find(dummy.name[1]) == std::string_view::npos) continue;
                        marked = true;
                        bool const even = dummy.name[3] == 'E' || (dummy.name[3] == 'N' && dummy.position.x < 0);
                        if (even != phase) continue;
                        glm::vec3 const world = glm::vec3(model * glm::vec4(dummy.position + glm::vec3(0, .05f, 0), 1.f));
                        auto const tint = dummy.name[1] == 'R' ? red : dummy.name[1] == 'B' ? blue : dummy.name[1] == 'Y' ? glm::vec3(1, .7f, .1f) : glm::vec3(1);
                        m_lamps.Draw(camera.projectionMatrix, camera.viewMatrix, world, tint * pulse * .4f, .7f, fog);
                        m_lamps.Draw(camera.projectionMatrix, camera.viewMatrix, world, tint * pulse * 1.6f, .24f, fog);
                    }
                for (int side = -1; side <= 1 && !marked; side += 2) {
                    glm::vec3 const world = glm::vec3(model * glm::vec4(spread * side, roof, back, 1.f));
                    bool const lit = (side < 0) == phase;
                    if (!lit) continue;
                    // Keep depth testing so a wall still hides the patrol.
                    auto const colour = (side < 0 ? red : blue) * pulse;
                    m_lamps.Draw(camera.projectionMatrix, camera.viewMatrix, world, colour * .65f, .85f, fog);
                    m_lamps.Draw(camera.projectionMatrix, camera.viewMatrix, world, colour * 1.8f, .29f, fog);
                }
            }
            if (car->leftTailLight.active) {
                drawLamp(car->leftTailLight.position, -forward, glm::vec3(car->leftTailLight.colour), .14f);
                drawLamp(car->rightTailLight.position, -forward, glm::vec3(car->rightTailLight.colour), .14f);
            }
        }
    }

    void CarRenderer::Prepare(Car &car, BaseCamera const &camera, std::vector<BaseLight const *> const &trackLights,
                              GLuint const shadowMapArrayID, bool const showroom, FogParameters const &fog, bool const interior) {
        m_carShader.use();
        m_carShader.loadFog(showroom ? FogParameters{} : fog);
        m_carShader.setShowroom(showroom);
        m_carShader.setGlass(CarShader::Glass::WithBody);
        m_carShader.loadDepthBias(0.f);

        // This shader state doesn't change during a car renderpass
        m_carShader.loadProjectionViewMatrices(camera.projectionMatrix, camera.viewMatrix);
        m_carShader.setPolyFlagged(car.carBodyModel.m_polygon_flags.empty());
        m_carShader.loadCarColour(glm::vec4(1.0f, 1.0f, 1.0f, 1.0f));
        m_carShader.loadPaintPalette(interior ? glm::vec4(-1.f) : car.assetData.metadata.paintAlphaCodes,
                                    car.vehicleState.colourInterior, car.vehicleState.colourDriver);
        if (!interior && car.assetData.metadata.paintAlphaCodes.x >= 0)
            m_carShader.loadCarColour(car.vehicleState.colour, car.vehicleState.colourSecondary);
        m_carShader.loadLights(trackLights);
        m_carShader.loadEnvironmentMapTexture();

        // Load CSM data for shadows
        if (!showroom) {
            m_carShader.loadCascadeData(dynamic_cast<GlobalLight const *>(trackLights.front())->cascadeData);
            m_carShader.loadShadowMapTextureArray(shadowMapArrayID);
        }

        // Check if we're texturing the car from multiple textures, if we are, let the shader know with a uniform and bind texture array
        m_carShader.setMultiTextured(car.renderInfo.isMultitexturedModel);
        if (car.renderInfo.isMultitexturedModel) {
            m_carShader.bindTextureArray(car.renderInfo.textureArrayID);
        } else {
            m_carShader.loadCarTexture(car.renderInfo.textureID);
        }
    }

    void CarRenderer::PrepareBody(Car &car) {
        m_carShader.loadDepthBias(0.f);
        m_carShader.loadTransformationMatrix(car.carBodyModel.ModelMatrix);
        m_carShader.loadSpecular(car.carBodyModel.specularDamper, car.carBodyModel.specularReflectivity, car.carBodyModel.envReflectivity);
        m_carShader.loadCarColour(car.vehicleState.colour, car.vehicleState.colourSecondary); // The colour should only apply to the car body
    }

    void CarRenderer::RenderGlass(std::vector<std::shared_ptr<Car>> cars, BaseCamera const &camera,
                                  std::vector<BaseLight const *> const &trackLights, GLuint const shadowMapArrayID,
                                  bool const showroom, FogParameters const &fog) {
        std::erase_if(cars, [&](auto const &car) { return !HasGlass(*car) || camera.interiorVehicle == car.get(); });
        if (cars.empty()) return;
        std::ranges::stable_sort(cars, std::greater{}, [&](auto const &car) { return glm::distance(car->carBodyModel.position, camera.position); });
        GLboolean const blending = glIsEnabled(GL_BLEND);
        GLboolean depthWrites{};
        GLint source{}, target{}, sourceAlpha{}, targetAlpha{};
        glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);
        glGetIntegerv(GL_BLEND_SRC_RGB, &source);
        glGetIntegerv(GL_BLEND_DST_RGB, &target);
        glGetIntegerv(GL_BLEND_SRC_ALPHA, &sourceAlpha);
        glGetIntegerv(GL_BLEND_DST_ALPHA, &targetAlpha);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); // the shader weights its colour itself
        glDepthMask(GL_FALSE);
        for (auto const &car : cars) {
            Prepare(*car, camera, trackLights, shadowMapArrayID, showroom, fog, false);
            PrepareBody(*car);
            for (auto const side : {CarShader::Glass::FarSide, CarShader::Glass::NearSide}) {
                m_carShader.setGlass(side);
                car->carBodyModel.Render();
            }
        }
        m_carShader.setGlass(CarShader::Glass::WithBody);
        m_carShader.unbind();
        glDepthMask(depthWrites);
        glBlendFuncSeparate(source, target, sourceAlpha, targetAlpha);
        if (!blending) glDisable(GL_BLEND);
    }

    CarRenderer::~CarRenderer() {
        glDeleteTextures(1, &m_cockpitTexture);
        // Cleanup VBOs and shaders
        m_carShader.cleanup();
    }

    void CarRenderer::PrepareCockpit(std::shared_ptr<LibOpenNFS::Car::MetaData::Cockpit const> const &cockpit) {
        if (m_cockpit == cockpit) return;
        m_cockpitModels.clear();
        glDeleteTextures(1, &m_cockpitTexture);
        m_cockpitTexture = 0;
        m_cockpit = cockpit;
        if (!cockpit) return;
        GLint previousTexture{};
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);
        glGenTextures(1, &m_cockpitTexture);
        glBindTexture(GL_TEXTURE_2D, m_cockpitTexture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, cockpit->width, cockpit->height, 0, GL_RGBA, GL_UNSIGNED_BYTE, cockpit->rgba.data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, previousTexture);
        for (auto const &mesh : cockpit->meshes) {
            auto &model = m_cockpitModels.emplace_back(mesh);
            model.Enable();
            model.UpdateMatrices();
        }
    }

} // namespace OpenNFS
