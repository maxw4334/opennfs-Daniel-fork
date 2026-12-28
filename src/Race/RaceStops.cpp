#include "PS1StakesCars.h"
#include "RaceSession.h"
#include "../Physics/CollisionMasks.h"
#include "../Util/Utils.h"
#include <algorithm>

// What happens when the police have pulled a racer over. The same for every racer: stand beside the officer, back on the
// road clear of the cruisers, then a head start. The camera goes round the player's own car meanwhile.
namespace OpenNFS {
    TrafficStop::Box RaceSession::_BoxOf(std::size_t racer) const {
        auto const &car = *m_racerManager.racers.at(racer)->vehicle;
        TrafficStop::Box box;
        box.position = car.carBodyModel.position;
        box.forward = Utils::bulletToGlm(car.GetVehicle()->getForwardVector());
        btVector3 low, high;
        car.GetVehicleRigidBody()->getCollisionShape()->getAabb(btTransform::getIdentity(), low, high);
        if (float const width = (high.x() - low.x()) / 2.f, length = (high.z() - low.z()) / 2.f; width > .5f && width < 2.f && length > 1.f && length < 5.f) {
            box.halfWidth = width;
            box.halfLength = length;
        }
        return box;
    }

    unsigned RaceSession::_LocalOfficer() const {
        auto const &track = m_track->Assets();
        if (track.nfsVersion == NFSVersion::NFS_4_PS1) return TrafficStop::ModelFor(PS1Stakes::PcPlace(track.name), true);
        return TrafficStop::ModelFor(track.tag.empty() ? track.name : track.tag, track.nfsVersion == NFSVersion::NFS_4);
    }

    void RaceSession::_ShowOfficers() {
        m_officers.clear();
        for (auto const &stop : m_stopped)
            if (stop.officer) m_officers.push_back(*stop.officer);
        m_renderer.SetOfficers(m_officers);
    }

    void RaceSession::_UpdateStop(std::size_t racer, bool stopped, bool arrested, float deltaTime) {
        constexpr float PutBackAlong = 15.f, ArrestSeconds = 6.5f;
        bool const watched = racer == m_watched;
        auto &racers = m_racerManager.racers;
        if (m_stopped.size() <= racer) m_stopped.resize(racer + 1);
        auto &stop = m_stopped[racer];
        auto const hold = [&](bool held) {
            if (racer == 0) m_playerAgent->HoldStop(held);
            else std::static_pointer_cast<RacerAgent>(racers[racer])->HoldStop(held);
        };
        // An arrested rival is out of the race and is moved to the side of the road afterwards; the player's arrest is
        // the end of it.
        bool const scene = stopped || (arrested && (!stop.held || stop.seconds < ArrestSeconds || (racer == 0 && stop.officer)));
        if (scene && !stop.held) {
            stop = {.held = true};
            hold(true);
        } else if (!scene && stop.held && !arrested) {
            stop = {};
            hold(false);
            if (racer == 0) {
                m_playerAgent->others.clear();
                for (std::size_t i = 1; i < racers.size(); ++i) m_playerAgent->others.push_back(racers[i]->vehicle->carBodyModel.position);
                m_playerAgent->PutBack(PutBackAlong);
            } else std::static_pointer_cast<RacerAgent>(racers[racer])->PutBack(PutBackAlong);
            LOG(INFO) << "Pursuit: racer " << racer << " let go at row " << racers[racer]->RoadRow();
            if (watched) _StopWatching();
        } else if (!scene && stop.officer) {
            stop.officer.reset();
            if (watched) _StopWatching();
            bool const aside = std::static_pointer_cast<RacerAgent>(racers[racer])->OutOfTheWay();
            LOG(INFO) << "Pursuit: arrested rival " << racer << (aside ? " parked beside the road at row " : " left at row ") << racers[racer]->RoadRow();
        }
        if (!scene) return;

        auto const car = _BoxOf(racer);
        stop.seconds += deltaTime;
        // Out of the cruiser and up to the window once the car has come to rest.
        if (!stop.officer && std::abs(racers[racer]->vehicle->GetSpeedKmHour()) < 6.f) {
            std::vector<TrafficStop::Box> others;
            for (std::size_t i = 0; i < racers.size(); ++i)
                if (i != racer && glm::distance(racers[i]->vehicle->carBodyModel.position, car.position) < 12.f) others.push_back(_BoxOf(i));
            auto const ground = [&](glm::vec3 at) -> std::optional<float> {
                glm::vec3 const top = at + glm::vec3(0, 1.f, 0), chest = car.position + glm::vec3(0, .7f, 0);
                constexpr float Drop = 4.f;
                if (_Sight(chest, top) < 1.f) return {}; // a wall between them
                float const down = _Sight(top, top - glm::vec3(0, Drop, 0));
                float const height = top.y - Drop * down;
                if (down >= 1.f || std::abs(height - car.position.y) > 1.6f) return {};
                return height;
            };
            stop.officer = TrafficStop::Place(car, others, _LocalOfficer(), ground);
        }
        if (!watched) return;

        auto const view = _StopView(car, stop.officer, stop.seconds, arrested ? ArrestSeconds : m_duty ? PoliceDuty::AtWindow : PursuitDirector::kStopSeconds, m_stopView, deltaTime);
        m_cameras.ShowStop(view.eye, view.target);

        // Heard enough: the reset button drives on.
        constexpr float LeastSeconds = 1.f;
        if (m_inputManager.reset && !m_skipHeld && stop.seconds > LeastSeconds) {
            if (m_duty && arrested) _StopWatching();
            else if (m_duty) m_duty->EndStop(racer - 1);
            else if (!arrested) m_pursuit->EndStop();
        }
        m_skipHeld = m_inputManager.reset;
    }

    TrafficStop::View RaceSession::_StopView(TrafficStop::Box const &car, std::optional<Officer> const &officer, float seconds, float length, float &held, float deltaTime) const {
        auto view = TrafficStop::Orbit(seconds, length, car, officer);
        // Walls hold the camera in; it moves out again gently.
        glm::vec3 const chest = car.position + glm::vec3(0, 1.f, 0), out = view.eye - chest;
        float const reach = glm::length(out);
        float wanted = reach;
        if (float const clear = _Sight(chest, chest + out * 1.08f); clear < 1.f) wanted = std::max(.5f, reach * clear * 1.08f - .45f);
        // A guardrail lets rays through between its slats: stay inside the edge of the road as well.
        auto const &road = m_track->Assets().virtualRoad;
        float least = 1e9f;
        std::size_t row = 0;
        for (std::size_t i = 0; i < road.size(); ++i)
            if (auto const d = car.position - glm::vec3(road[i].position); glm::dot(d, d) < least) { least = glm::dot(d, d); row = i; }
        if (!road.empty()) {
            glm::vec3 const right = TrafficStop::Level(glm::vec3(road[row].right));
            float const from = glm::dot(chest - glm::vec3(road[row].position), right), step = glm::dot(out, right) / reach;
            float const wall = glm::length(step > 0.f ? glm::vec3(road[row].rightWall) : glm::vec3(road[row].leftWall));
            if (float const room = wall - .5f - (step > 0.f ? from : -from); wall > 2.f && std::abs(step) > .01f && room > 0.f)
                wanted = std::min(wanted, std::max(.5f, room / std::abs(step)));
        }
        held = held < 0.f || wanted < held ? wanted : std::min(wanted, held + 3.f * deltaTime);
        float const now = std::min(held, reach);
        view.eye = chest + out * (now / reach);
        // Closer in, look down more: with a wall right beside the car the view goes over the roof.
        constexpr float Nearest = 3.6f;
        view.eye.y += (reach - now) * .35f;
        if (glm::vec2 const level{view.eye.x - chest.x, view.eye.z - chest.z}; glm::length(level) < Nearest)
            view.eye.y = std::max(view.eye.y, chest.y + std::sqrt(Nearest * Nearest - glm::dot(level, level)));
        // A bank that leans over, a low roof.
        if (float const clear = _Sight(chest, view.eye + (view.eye - chest) * .1f); clear < 1.f) view.eye = chest + (view.eye - chest) * std::max(.3f, clear * 1.1f - .12f);
        return view;
    }

    void RaceSession::_WatchStop(std::size_t racer) {
        m_watched = racer;
        m_stopView = -1.f;
        m_skipHeld = true;
        m_playerAgent->HoldStop(true);
    }

    void RaceSession::_StopWatching() {
        m_cameras.EndStop();
        m_playerAgent->HoldStop(false);
        m_stopView = -1.f;
        if (m_duty) m_watched = kNobody;
    }
}
