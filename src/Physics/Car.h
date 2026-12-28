#pragma once

#include "NFS4/NFS4Simulation.h"
#include <memory>
#include <optional>
#include <vector>

#include <BulletDynamics/Dynamics/btDiscreteDynamicsWorld.h>
#include <BulletDynamics/Dynamics/btRigidBody.h>
#include <BulletDynamics/Vehicle/btRaycastVehicle.h>
#include <BulletDynamics/Vehicle/btVehicleRaycaster.h>
#include <Entities/Car.h>
#include <LinearMath/btDefaultMotionState.h>
#include <btBulletDynamicsCommon.h>

#include "../Renderer/Models/GLCarModel.h"
#include "../Scene/GlobalLight.h"
#include "../Scene/Spotlight.h"
#include "../Util/ImageLoader.h"
#include "../Util/Utils.h"
#include "PhysicsModels.h"
#include "VehiclePhysics.h"
#include "VehicleRenderPose.h"

namespace OpenNFS {
    namespace NFS3 { class Simulation; struct RoadRow; struct CollisionVehicle; }
    // Raycasting Data
    enum RayDirection : uint8_t {
        LEFT_RAY = 0,
        FORWARD_LEFT_RAY = 8,
        FORWARD_RAY = 9,
        FORWARD_RIGHT_RAY = 10,
        RIGHT_RAY = 18,
    };

    constexpr uint8_t kNumRangefinders = 19;
    constexpr float kFarDistance = 5.f;
    constexpr float kAngleBetweenRays = 10.f;
    constexpr float kCastDistance = 1.f;

    enum Wheels : uint8_t {
        FRONT_LEFT = 0,
        FRONT_RIGHT,
        REAR_LEFT,
        REAR_RIGHT
    };

    struct VehicleState {
        // Accel/Brakes (Bullet: Force)
        float gEngineForce{};
        float gBrakingForce{};

        // Accel/Brakes (NFS4: Raw 0 -> 1.0)
        float throttlePedal{};
        float brakePedal{};
        bool handbrake{};
        bool reverseInput{};
        Gear requestedGear{Gear::NEUTRAL};

        // Steering
        float gVehicleSteering{};
        std::optional<float> steeringInput; // Normalized original-model control: positive right.
        bool steerRight{};
        bool steerLeft{};

        // Accessories
        bool headlightsActive;
        bool taillightsActive;
        bool emergencyLights{}; // police lightbar and wig-wag headlights (Hot Pursuit)

        // Meta
        glm::vec4 colour;
        glm::vec4 colourSecondary;
        glm::vec4 colourInterior{1.f}, colourDriver{1.f};
    };

    struct RangefinderInfo {
        float rangefinders[kNumRangefinders];
        glm::vec3 castPositions[kNumRangefinders];
        glm::vec3 upCastPosition, downCastPosition;
        float upDistance = 0.f, downDistance = 0.f;
    };

    struct RenderInfo {
        bool isMultitexturedModel = false;
        GLuint textureID{};      // TGA texture ID
        GLuint textureArrayID{}; // Multitextured texture ID
    };

    class Car : public VehiclePhysics {
        bool m_automaticTransmission{};
      public:
        explicit Car(LibOpenNFS::Car car, std::string const &_assetPath);
        Car(LibOpenNFS::Car const &car, GLuint textureArrayID, std::string const &_assetPath); // Multitextured car
        ~Car() override;
        void ApplyControls(VehicleControls const &controls) override;
        void DisableAutomaticReverse();
        RaceTelemetry Telemetry() const override;
        PhysicsModel Model() const override { return physicsModel; }
        void BeginStep() override;
        void FinishStep(btDynamicsWorld const *dynamicsWorld, float dt) override;
        void UpdateMeshesToTransform(btTransform const &trans, bool avoidPhysics = false,
                                     VehicleRenderPose::Transforms const *renderPose = nullptr);
        void InterpolateMeshes(float fraction);
        // The pose last drawn, and drawing the car in another one without touching the simulation (replays).
        [[nodiscard]] VehicleRenderPose::Transforms ShownPose() const { return m_shown ? *m_shown : CaptureRenderPose(); }
        void ShowPose(VehicleRenderPose::Transforms const &pose) { UpdateMeshesToTransform(pose[0], false, &pose); }
        void SetPosition(glm::vec3 position, glm::quat orientation);
        void SetPositionOnRoad(glm::vec3 position, glm::quat orientation) override;
        // Non-owning: the registered vehicle is removed before its physics world dies.
        void SetCollisionWorld(btCollisionWorld const *world) { m_collisionWorld = world; }
        void ApplyAccelerationForce(bool accelerate, bool reverse);
        void ApplyBrakingForce(bool apply);
        void ApplySteeringRight(bool apply);
        void ApplySteeringLeft(bool apply);
        void ApplyGearChange(bool up, bool down);
        void ApplyHandbrakes(bool apply);
        void ToggleHeadlights();
        void ApplyAbsoluteSteerAngle(float targetAngle);
        [[nodiscard]] float GetCarBodyOrientation() const;
        void SetColour(LibOpenNFS::Car::Colour const &paint) {
            vehicleState.colour = paint.colour;
            vehicleState.colourSecondary = paint.colourSecondary;
            vehicleState.colourInterior = paint.colourInterior;
            vehicleState.colourDriver = paint.colourDriver;
        }
        [[nodiscard]] float GetSpeedKmHour() const override;
        // World velocity in m/s from whichever physics model drives this car. The Bullet body's own velocity reads
        // zero under the original PC models, which move it kinematically.
        [[nodiscard]] glm::vec3 GetWorldVelocity() const;

        // Physics Engine registration
        void SetBulletTransmission(bool automatic) {
            m_automaticTransmission = automatic;
            vehicleState.requestedGear = automatic ? Gear::GEAR_1 : Gear::NEUTRAL;
        }
        void SetPhysicsVehicle(std::unique_ptr<btRaycastVehicle> &&vehicle);
        void SetNFS3Roads(std::shared_ptr<std::vector<NFS3::RoadRow> const> roads, bool automatic = false);
        void SetNFS4Roads(std::shared_ptr<NFS4::RoadScene const> roads, bool automatic = false);
        void PrepareNFS4Input();

        // What drivers and Hot Pursuit need from either original simulation; nothing happens on Bullet.
        [[nodiscard]] bool OriginalPhysics() const { return m_nfs3Simulation || m_nfs4Simulation; }
        // The road as NFS III keeps it, whichever physics drives on it (for finding clear ground); may be null.
        [[nodiscard]] std::vector<NFS3::RoadRow> const *RoadRows() const { return m_roadRows.get(); }
        void SetRoadRows(std::shared_ptr<std::vector<NFS3::RoadRow> const> rows) { m_roadRows = std::move(rows); }
        void SetRaceClock(int tick, int start) { m_raceTick = tick; m_raceStart = start; }
        [[nodiscard]] bool RaceRunning() const; // false in the countdown
        [[nodiscard]] int TicksToStart() const;
        void SetDrivePower(float scale, float brakes = 1.f);
        void SetYawAssist(float radiansPerSecond); // world, positive left
        void SetPursuitSpeed(float metresPerSecond, float gain);
        void SetLeastPull(float metresPerSecond2);
        void SetAssistedGrip(bool assisted);
        [[nodiscard]] bool AssistedGrip() const;
        void SetFlatTyres(bool flat);
        void SetUndamaged(bool undamaged); // High Stakes only: NFS III has no damage
        // The hardest knock since it was last taken, m/s.
        [[nodiscard]] float PeakImpact() const;
        float TakeImpact() const;
        [[nodiscard]] NFS4::SimulationVehicle *GetNFS4Simulation() const { return m_nfs4Simulation.get(); }
        [[nodiscard]] NFS3::Simulation *GetNFS3Simulation() { return m_nfs3Simulation.get(); }
        [[nodiscard]] NFS3::Simulation const *GetNFS3Simulation() const { return m_nfs3Simulation.get(); }
        void BeginNFS3Tick();
        void ResolveNFS3RoadCollisions();
        [[nodiscard]] NFS3::CollisionVehicle NFS3CollisionState() const;
        void ApplyNFS3CollisionState(NFS3::CollisionVehicle const &state);
        void SetRaycaster(std::unique_ptr<btVehicleRaycaster> &&vehicleRayCaster) {
            m_vehicleRayCaster = std::move(vehicleRayCaster);
        }

        [[nodiscard]] btRigidBody *GetVehicleRigidBody() const {
            return m_carChassis.get();
        }
        [[nodiscard]] btVehicleRaycaster *GetRaycaster() const {
            return m_vehicleRayCaster.get();
        }
        [[nodiscard]] btRaycastVehicle *GetVehicle() const {
            return m_vehicle.get();
        }

        LibOpenNFS::Car assetData;
        std::string assetPath;
        // Where its files are: "pbmw@germ" is pbmw in its German paint.
        [[nodiscard]] std::string Folder() const { return assetPath.substr(0, assetPath.find('@')); }

        // Car configuration data
        VehicleState vehicleState{};
        RangefinderInfo rangefinderInfo{};
        RenderInfo renderInfo{};
        PhysicsModel physicsModel{};
        bool ownDriver{}; // steered by our RacerAgent under High Stakes physics too, not by that game's racing AI

        // Local maximum of the body mesh, before ModelMatrix translation.
        float roofHeight{};

        // Meshes and Headlights
        Spotlight leftHeadLight;
        Spotlight rightHeadLight;
        GlobalLight leftTailLight;
        GlobalLight rightTailLight;
        std::vector<GLCarModel> miscModels;
        bool seeThroughWindows{}; // High Stakes car with a cabin behind its glass
        GLCarModel leftFrontWheelModel;
        GLCarModel rightFrontWheelModel;
        GLCarModel leftRearWheelModel;
        GLCarModel rightRearWheelModel;
        GLCarModel carBodyModel;

        // Wheel properties
        btRaycastVehicle::btVehicleTuning tuning;

      private:
        void _ApplyInputs();
        void _LoadTextures();
        void _GenPhysicsShapes();
        void _GenRaycasts(btDynamicsWorld const *dynamicsWorld);
        void _SetModels(std::vector<LibOpenNFS::CarGeometry> &carGeometries);
        void _SetVehicleColour();
        VehicleRenderPose::Transforms CaptureRenderPose() const;
        VehicleRenderPose m_renderPose;
        std::optional<VehicleRenderPose::Transforms> m_shown;

        // Base Physics objects for car
        std::unique_ptr<btDefaultMotionState> m_vehicleMotionState{}; // Retrieving vehicle location in world
        std::unique_ptr<btRigidBody> m_carChassis{};
        btAlignedObjectArray<btCollisionShape *> m_collisionShapes;
        std::unique_ptr<btVehicleRaycaster> m_vehicleRayCaster{}; // Wheel simulation
        btCollisionWorld const *m_collisionWorld{};
        std::unique_ptr<btRaycastVehicle> m_vehicle{};
        std::unique_ptr<NFS3::Simulation> m_nfs3Simulation{};
        std::shared_ptr<NFS4::RoadScene const> m_nfs4Roads;
        std::unique_ptr<NFS4::SimulationVehicle> m_nfs4Simulation;
        std::shared_ptr<std::vector<NFS3::RoadRow> const> m_roadRows;
        int m_raceTick{}, m_raceStart{512};
        mutable float m_nfs4Impact{};
        glm::vec2 m_nfs4Moving{};
    };
} // namespace OpenNFS
