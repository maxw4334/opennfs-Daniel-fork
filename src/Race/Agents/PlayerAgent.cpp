#include "PlayerAgent.h"

#include "../../Physics/Car.h"

namespace OpenNFS {
    PlayerAgent::PlayerAgent(InputManager const &inputManager, std::shared_ptr<Car> const &car, std::shared_ptr<Track> const &raceTrack)
        : CarAgent(PLAYER, car, raceTrack), m_inputManager(inputManager) {
        name = "DumbPanda";
        car->physicsModel = Config::get().race.physicsModel;
    }

    void PlayerAgent::Simulate(float seconds) {
        // Update data required for efficient track physics update
        this->_UpdateRoadLocation();

        if (m_finished) {
            VehicleControls controls;
            controls.brake = true;
            controls.gear = Gear::NEUTRAL;
            controls.handbrake = std::abs(vehicle->GetSpeedKmHour()) < 1.f;
            vehicle->ApplyControls(controls);
            return;
        }

        if (m_holdStop) {
            VehicleControls stop;
            // The brake pedal selects reverse at a standstill.
            if (std::abs(vehicle->GetSpeedKmHour()) > 12.f) stop.brakeAxis = .8f;
            else stop.handbrake = true;
            vehicle->ApplyControls(stop);
            return;
        }

        if (autopilot) { autopilot(); return; }

        VehicleControls controls;
        controls.accelerate = m_inputManager.accelerate;
        controls.reverse = m_inputManager.reverse;
        controls.brake = m_inputManager.brakes;
        controls.left = m_inputManager.left;
        controls.right = m_inputManager.right;
        controls.handbrake = m_inputManager.handbrakes;
        controls.shiftUp = m_inputManager.shiftUp;
        controls.shiftDown = m_inputManager.shiftDown;
        if (m_inputManager.gamepadActive) {
            controls.steeringAxis = m_inputManager.steeringAxis;
            controls.throttleAxis = m_inputManager.throttleAxis;
            controls.brakeAxis = m_inputManager.brakeAxis;
        }
        vehicle->ApplyControls(controls);

        // One move per press, a little further along the road each time.
        constexpr float ResetDistance = 20.f, ResetRest = 1.5f;
        m_resetRest = std::max(0.f, m_resetRest - seconds);
        if (m_inputManager.reset && !m_resetHeld && m_resetRest <= 0.f) {
            m_resetRest = ResetRest;
            unsigned const before = m_nearestVroadID;
            if (!Unstick(ResetDistance, others)) ResetToVroad(m_nearestVroadID, 0.f);
            LOG(INFO) << "Player reset: road row " << before << " to " << m_nearestVroadID;
        }
        m_resetHeld = m_inputManager.reset;

        if (m_inputManager.lights) {
            vehicle->ToggleHeadlights();
        }
    }
    void PlayerAgent::PutBack(float along) {
        if (!Unstick(along, others)) ResetToVroad(m_nearestVroadID, 0.f);
    }
    void PlayerAgent::FinishRace() {
        m_finished = true;
        vehicle->DisableAutomaticReverse();
        VehicleControls controls;
        controls.brake = true;
        controls.gear = Gear::NEUTRAL;
        vehicle->ApplyControls(controls);
    }
} // namespace OpenNFS
