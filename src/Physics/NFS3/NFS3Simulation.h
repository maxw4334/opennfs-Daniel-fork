#pragma once

#include "NFS3RoadGeometry.h"
#include "NFS3RoadResponse.h"
#include "NFS3VehicleCollision.h"
#include "NFS3VehicleStep.h"
#include <memory>

namespace OpenNFS::NFS3 {
    struct BodyParameters {
        Vector3 halfExtents{};
        float mass{}, inverseMass{}, rotationInertia{}, inverseYawInertia{};
        float suspensionStiffness{1};
    };
    [[nodiscard]] BodyParameters PrepareBody(float mass, Vector3 halfExtents);

    // A complete tick owns the original position/orientation state. No Bullet
    // force, suspension, integrator or collision solver participates in it.
    class Simulation {
      public:
        Simulation(VehicleParameters parameters, BodyParameters body, std::shared_ptr<std::vector<RoadRow> const> roads,
                   bool includeCountdown = false);
        void Reset(Vector3 const &position, Matrix3 const &basis);
        void SetWeather(Weather weather) { m_environment.weather = weather; }
        // The original's assisted grip (surface grip and front downforce x1.41), used for hard rivals.
        void SetAssistedGrip(bool assisted) { m_environment.assistedGrip = assisted; }
        [[nodiscard]] bool AssistedGrip() const { return m_environment.assistedGrip; }
        // Police only: extra drive force in pursuit (not in the original physics).
        void SetDrivePower(float scale, float brakes = 1.f) {
            m_environment.drivePower = scale;
            m_environment.brakePower = brakes;
        }
        // Police only: steer at this yaw rate (radians/s, OpenNFS world, positive left) with the grip to hold it.
        void SetYawAssist(float radiansPerSecond) { m_environment.yawAssist = -radiansPerSecond / 6.2831853f; }
        // Police only: catch-up help while chasing. 0 turns it off.
        void SetPursuitSpeed(float metresPerSecond, float gain) {
            m_environment.pursuitSpeed = metresPerSecond;
            m_environment.pursuitGain = gain;
        }
        // Police only: pulls away from a standstill at least this hard, uphill too.
        void SetLeastPull(float metresPerSecond2) { m_environment.leastPull = metresPerSecond2; }
        void SetFlatTyres(bool flat) { m_environment.flatTyres = flat; }
        [[nodiscard]] bool FlatTyres() const { return m_environment.flatTyres; }
        void DisableAutomaticReverse() { m_parameters.directionAssist = false; }
        void Tick(DriverInput const &input, int requestedGear, bool handbrake);
        // Drained by presentation on the game thread once per frame.
        [[nodiscard]] float PeakImpact() const { return m_impact; }
        float TakeImpact() const {
            float value = m_impact;
            m_impact = 0;
            return value;
        }
        void BeginTick(DriverInput const &input, int requestedGear, bool handbrake);
        void ResolveRoadCollisions();
        void FinishTick();
        [[nodiscard]] bool IsHandlingTick() const {
            return (m_tick & 1) == 0;
        }
        [[nodiscard]] bool RaceRunning() const { return m_tick >= 512; }
        [[nodiscard]] VehicleParameters const &Parameters() const { return m_parameters; }
        [[nodiscard]] std::vector<RoadRow> const &Roads() const { return *m_roads; }
        [[nodiscard]] CollisionVehicle CollisionState() const;
        void ApplyCollisionState(CollisionVehicle const &state);
        [[nodiscard]] Vector3 const &Position() const {
            return m_position;
        }
        [[nodiscard]] Matrix3 const &Basis() const {
            return m_basis;
        }
        [[nodiscard]] VehicleState const &State() const {
            return m_state;
        }
        [[nodiscard]] RoadContact const &Contact() const {
            return m_contact;
        }
        [[nodiscard]] bool Airborne() const {
            return m_airborne != 0;
        }
        [[nodiscard]] auto const &WheelContacts() const { return m_wheelContacts; }
        [[nodiscard]] auto const &WheelContactPositions() const { return m_wheelContactPositions; }
        [[nodiscard]] std::uint64_t TickCount() const { return m_tick; }
        [[nodiscard]] float RoadAlignment() const { return m_alignment; }
        [[nodiscard]] Weather WeatherCondition() const { return m_environment.weather; }

      private:
        mutable float m_impact{};
        void RecordImpact(Vector3 before);
        void UpdateContact();
        void UpdateRoadAlignment();
        void UpdateWheelContacts();
        void RoadResponse();
        VehicleParameters m_parameters;
        PowertrainDerived m_powertrain;
        BodyParameters m_body;
        std::shared_ptr<std::vector<RoadRow> const> m_roads;
        VehicleState m_state{};
        VehicleEnvironment m_environment{};
        Vector3 m_position{};
        Matrix3 m_basis{kIdentityBasis};
        RoadContact m_contact{};
        std::array<RoadContact, 4> m_wheelContacts{};
        std::array<Vector3, 4> m_wheelContactPositions{}; // Projected predictive probes for presentation.
        std::uint64_t m_tick{512};
        static constexpr unsigned kTumbleTicks = 48; // handling ticks after a hard hit without LevelInAir
        unsigned m_tumbling{};
        std::uint16_t m_airborne{};
        float m_alignment{1}, m_accumulatedTurns{}, m_speed{}, m_clearance{};
        std::uint8_t m_normalizationTicks{64};
    };
} // namespace OpenNFS::NFS3
