#pragma once
#include "CarCamera.h"
#include "FreeCamera.h"
#include "HermiteCamera.h"
#include "ReplayCamera.h"
#include "NFS3/CanCamera.h"
#include "../Race/NFS3/RaceStartSequence.h"
#include "../Scene/Track.h"
#include <optional>

namespace OpenNFS {
    // Camera selection and CAN-to-driving blend; no physics or race ownership.
    class RaceCameras {
      public:
        RaceCameras(InputManager const &input, Track const &track);
        BaseCamera &Active(ParamData const &parameters, bool intro);
        void Update(float deltaTime, float totalTime, std::shared_ptr<Car> const &player,
                    std::shared_ptr<Car> const &target, NFS3::RaceStartFrame const *intro,
                    std::optional<glm::vec3> gridView = {});
        CameraMode Mode() const { return m_activeCameraMode; }
        CarCamera &Driving() { return m_carCamera; }
        HermiteCamera &Spline() { return m_hermiteCamera; }
        // The track's own finish shots only fit the finish line; anywhere else the driving camera stays.
        void BeginFinish(bool atLine = true, double seconds = 3.) { m_finishing = m_finishJustStarted = true; m_finishSeconds = 0; m_atLine = atLine; m_elsewhereSeconds = seconds; }
        // Goes round a car the police have stopped, until told otherwise. Comes before every other view.
        void ShowStop(glm::vec3 eye, glm::vec3 target) { m_stop = true; m_stopCamera.Aim(eye, target, {0, 1, 0}, 48.f); }
        void EndStop() { m_stop = false; }
        bool AtStop() const { return m_stop; }
        bool FinishComplete() const {
            return m_finishing && m_finishSeconds >= (FinishShots() ? m_finishCamera.EndTick() / 64.0 : m_elsewhereSeconds);
        }
      private:
        bool FinishShots() const { return m_atLine && m_finishCamera.Available(); }
        bool m_atLine{true}, m_introCut{};
        InputManager const &m_inputManager;
        double m_elsewhereSeconds{3.};
        FreeCamera m_freeCamera;
        ReplayCamera m_stopCamera;
        bool m_stop{};
        HermiteCamera m_hermiteCamera;
        CarCamera m_carCamera;
        NFS3::CanCamera m_canCamera;
        NFS3::CanCamera m_finishCamera;
        bool m_finishing{};
        bool m_finishJustStarted{};
        double m_finishSeconds{};
        CameraMode m_activeCameraMode{FREE_LOOK};
    };
}
