#pragma once
#include "TrackCameras.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <glm/gtc/quaternion.hpp>
#include <limits>
#include <optional>
#include <vector>

namespace OpenNFS::Replay {
    // Picks where a replay is filmed from. Trackside places are handed on from one to the next as the car comes by, and
    // every so often a shot from the car or the air comes between them.
    class Director {
      public:
        enum class View { Automatic, Trackside, Chase, Quarter, Side, Front, Above, Bonnet, Helicopter };
        static constexpr int Views = 9;
        static constexpr char const *Name(View view) {
            constexpr char const *names[]{"Automatic", "Trackside", "Chase", "Quarter", "Side", "Front", "Above", "Bonnet", "Helicopter"};
            return names[int(view)];
        }
        struct Subject {
            glm::vec3 position{};
            glm::quat rotation{1, 0, 0, 0};
            glm::vec3 velocity{}; // as shown: turned round while rewinding
        };
        struct Shot {
            glm::vec3 eye{}, target{};
            float lens{50.f}; // degrees from bottom to top
            bool onCar{}, cut{};
        };
        // How much of the way from the first point to the second is free, 0 to 1.
        using Sight = std::function<float(glm::vec3, glm::vec3)>;

        // left, right: the edges a camera may stand at. across points to the right; the walls are that far to each side,
        // 0 where that is not known.
        struct RoadPoint { glm::vec3 position, left, right, across{}; float leftWall{}, rightWall{}; };
        Director(std::vector<RoadPoint> const &road, std::vector<Spot> const &originals, Sight const &sight = {}) : m_road(road) {
            // The files hold 4 to 25 places for a whole lap. More stand between them, on either side by turns.
            constexpr float Between = 95.f, Taken = 45.f, FarFromRoad = 150.f;
            for (auto const &spot : originals) {
                float nearest = std::numeric_limits<float>::max();
                for (auto const &point : road) nearest = std::min(nearest, glm::distance(point.position, spot.position));
                // Low down behind a guardrail it would film the slats.
                constexpr float SeesOver = 3.f;
                auto const inside = KeepInside(spot.position);
                bool const behind = glm::distance(inside, spot.position) > .5f && spot.position.y < Nearest(spot.position)->position.y + SeesOver;
                if (nearest < FarFromRoad && !behind) m_spots.push_back(spot);
            }
            float travelled = Between;
            unsigned count = 0;
            for (std::size_t i = 0; i < road.size(); ++i) {
                if (i) travelled += glm::distance(road[i].position, road[i - 1].position);
                if (travelled < Between) continue;
                travelled = 0;
                auto const &edge = count % 2 ? road[i].left : road[i].right;
                auto at = glm::mix(road[i].position, edge, .88f) + glm::vec3(0, count % 3 == 2 ? 4.2f : 1.7f, 0);
                // Where a bank or fence stands closer than the edge says, on the road's side of it.
                auto const middle = road[i].position + glm::vec3(0, 1.4f, 0);
                if (float const free = sight ? sight(middle, at) : 1.f; free < 1.f) at = glm::mix(middle, at, free * .85f);
                ++count;
                if (std::any_of(m_spots.begin(), m_spots.end(), [&](Spot const &s) { return s.original && glm::distance(s.position, at) < Taken; })) continue;
                m_spots.push_back({at, false});
            }
        }
        // What is drawn but not solid. Only trackside places ask: a camera on the car would jump about at every post.
        void LookPast(Sight scenery) { m_scenery = std::move(scenery); }
        bool Trackside() const { return m_current == View::Trackside; }
        std::vector<Spot> const &Spots() const { return m_spots; }
        View Selected() const { return m_view; }
        void Select(View view) { m_view = view; Cut(); }
        void Next(int by = 1) { Select(View((int(m_view) + by + Views) % Views)); }
        void Cut() { m_current = std::nullopt; m_seconds = 0; m_hidden = 0; m_fresh = true; }

        // seconds: on the clock on the wall, so shots last as long to watch at any speed; 0 while paused.
        Shot Film(Subject const &car, float seconds, Sight const &sight) {
            m_seconds += seconds;
            if (!m_current) Choose(car, sight);
            else if (Over(car, seconds, sight)) {
                ++m_turn;
                auto const before = m_spot;
                m_current = std::nullopt;
                Choose(car, sight);
                if (*m_current == View::Trackside && m_spot == before) m_seconds = Shortest; // nothing better: stay on it
                else m_fresh = true;
            }
            Shot shot = Frame(car, sight);
            shot.cut = m_fresh;
            float const wanted = shot.lens;
            m_lens = m_fresh ? wanted : m_lens + (wanted - m_lens) * (1.f - std::exp(-4.f * seconds));
            // Open the lens immediately on a fast approach. Smoothing only
            // the zoom back in keeps the whole car framed at the pass.
            if (*m_current == View::Trackside) m_lens = std::max(m_lens, wanted);
            shot.lens = m_lens;
            m_fresh = false;
            return shot;
        }

      private:
        static constexpr float Longest = 6.f, Shortest = 2.f, OnCar = 5.f, // as in the original games: 2 to 6 seconds a shot
                                FarAway = 170.f;
        std::vector<Spot> m_spots;
        std::vector<RoadPoint> m_road;
        Sight m_scenery;
        View m_view{View::Automatic};
        std::optional<View> m_current;
        std::size_t m_spot{std::numeric_limits<std::size_t>::max()};
        float m_seconds{}, m_hidden{}, m_lens{50.f};
        unsigned m_turn{};
        bool m_fresh{true};

        RoadPoint const *Nearest(glm::vec3 at) const {
            RoadPoint const *best = nullptr;
            float least = std::numeric_limits<float>::max();
            for (auto const &point : m_road)
                if (auto const d = at - point.position; glm::dot(d, d) < least) { least = glm::dot(d, d); best = &point; }
            return best;
        }
        // On the road's side of the walls and guardrails. Rays cannot be asked: they go through between the slats.
        glm::vec3 KeepInside(glm::vec3 eye) const {
            constexpr float Gap = .6f;
            auto const *point = Nearest(eye);
            if (!point || glm::dot(point->across, point->across) < .5f) return eye;
            float const out = glm::dot(eye - point->position, point->across);
            if (point->rightWall > 2.f && out > point->rightWall - Gap) eye += point->across * (point->rightWall - Gap - out);
            if (point->leftWall > 2.f && out < Gap - point->leftWall) eye += point->across * (Gap - point->leftWall - out);
            return eye;
        }
        static glm::vec3 Heart(Subject const &car) { return car.position + car.rotation * glm::vec3(0, .35f, 0); }
        static glm::vec3 Ahead(Subject const &car) {
            if (glm::length(car.velocity) > 2.f) return glm::normalize(car.velocity);
            return car.rotation * glm::vec3(0, 0, 1);
        }
        bool Seen(glm::vec3 from, glm::vec3 heart) const { return !m_scenery || m_scenery(from, heart) > .97f; }
        // Nothing right in front of the camera: a car seen through a gap in a tree is no picture.
        bool Clear(glm::vec3 from, glm::vec3 heart) const {
            if (!m_scenery) return true;
            auto const way = heart - from;
            float const distance = glm::length(way);
            auto const side = glm::cross(way, glm::vec3(0, 1, 0));
            float const across = glm::length(side);
            if (distance < 1.f || across < .01f) return true;
            for (float const turn : {-.12f, -.06f, .06f, .12f}) // as far to each side as the picture reaches
                for (float const lift : {0.f, .07f})
                    if (m_scenery(from, from + (way / distance + side / across * turn * std::max(1.f, 40.f / distance) + glm::vec3(0, lift, 0)) * std::min(5.f, distance)) < 1.f) return false;
            return true;
        }
        std::optional<std::size_t> BestSpot(Subject const &car, Sight const &sight) const {
            auto const heart = Heart(car), way = Ahead(car);
            bool const moving = glm::length(car.velocity) > 2.f;
            struct Rated { float score; std::size_t spot; };
            std::vector<Rated> rated;
            for (std::size_t i = 0; i < m_spots.size(); ++i) {
                auto const to = m_spots[i].position - heart;
                float const distance = glm::length(to), ahead = glm::dot(to, way);
                if (distance < 4.f || distance > 150.f || (moving && ahead < 8.f)) continue;
                rated.push_back({std::abs(distance - 60.f) - (m_spots[i].original ? 45.f : 0.f) + (i == m_spot ? 60.f : 0.f), i});
            }
            std::sort(rated.begin(), rated.end(), [](auto const &a, auto const &b) { return a.score < b.score; });
            for (auto const &candidate : rated) {
                auto const &from = m_spots[candidate.spot].position;
                // It has to see the car now and still a moment later.
                if (sight(from, heart) > .97f && sight(from, heart + car.velocity * .8f) > .9f && Seen(from, heart) &&
                    Seen(from, heart + car.velocity * .5f) && Clear(from, heart) && Clear(from, heart + car.velocity * .5f)) return candidate.spot;
            }
            return std::nullopt;
        }
        void Choose(Subject const &car, Sight const &sight) {
            m_seconds = m_hidden = 0;
            constexpr View turns[]{View::Trackside, View::Side, View::Trackside, View::Bonnet, View::Trackside, View::Quarter,
                                   View::Trackside, View::Front, View::Trackside, View::Above, View::Trackside, View::Helicopter};
            View view = m_view == View::Automatic ? turns[m_turn % std::size(turns)] : m_view;
            if (view == View::Trackside) {
                if (auto const spot = BestSpot(car, sight)) m_spot = *spot;
                else view = View::Chase;
            }
            if (view == View::Helicopter && sight(Heart(car), Heart(car) + glm::vec3(0, 30, 0)) < 1.f) view = View::Chase; // under a roof
            m_current = view;
        }
        bool Over(Subject const &car, float seconds, Sight const &sight) {
            if (*m_current != View::Trackside) {
                // A chosen view stays, except where another one had to stand in for it.
                if (m_view != View::Automatic) return *m_current != m_view && m_seconds > 1.5f;
                if (*m_current == View::Helicopter && sight(Heart(car), Heart(car) + glm::vec3(0, 20, 0)) < 1.f) return true;
                if (m_seconds > OnCar) return true;
                // One of the game's own places coming up is not driven past.
                if (m_seconds < Shortest) return false;
                auto const spot = BestSpot(car, sight);
                if (!spot || *spot == m_spot || !m_spots[*spot].original || glm::distance(m_spots[*spot].position, car.position) > 90.f) return false;
                if (m_turn % 2 == 0) ++m_turn; // the turns alternate: trackside comes next
                return true;
            }
            auto const to = m_spots[m_spot].position - Heart(car);
            float const distance = glm::length(to);
            m_hidden = sight(m_spots[m_spot].position, Heart(car)) > .97f && Seen(m_spots[m_spot].position, Heart(car)) ? 0.f : m_hidden + seconds;
            if (distance < 5.f || distance > FarAway || m_hidden > .18f) return true;
            if (m_seconds < Shortest) return false;
            return glm::dot(to, Ahead(car)) < -70.f || (m_seconds > Longest && glm::length(car.velocity) > 2.f);
        }
        Shot Frame(Subject const &car, Sight const &sight) const {
            auto const heart = Heart(car);
            auto const at = [&](float x, float y, float z) { return car.position + car.rotation * glm::vec3(x, y, z); };
            // Aimed under the car, which puts it a little above the middle, clear of the controls along the bottom.
            auto const low = at(0, -.75f, 0);
            Shot shot;
            switch (*m_current) {
            case View::Trackside: {
                shot.eye = m_spots[m_spot].position;
                shot.target = heart;
                shot.lens = std::clamp(glm::degrees(2.f * std::atan(5.f / std::max(1.f, glm::distance(shot.eye, heart)))), 11.f, 55.f);
                break;
            }
            case View::Quarter:
                shot.eye = at(3.9f, 1.5f, -5.4f);
                shot.target = low;
                shot.lens = 42.f;
                shot.onCar = true;
                break;
            case View::Side:
                shot.eye = at(-8.f, 1.6f, -1.8f);
                shot.target = low;
                shot.lens = 42.f;
                shot.onCar = true;
                break;
            case View::Front:
                shot.eye = at(1.2f, 1.9f, 7.8f);
                shot.target = low;
                shot.lens = 42.f;
                shot.onCar = true;
                break;
            case View::Above:
                shot.eye = at(2.f, 11.f, -6.f);
                shot.target = at(0, 0, .6f);
                shot.lens = 42.f;
                shot.onCar = true;
                break;
            case View::Bonnet:
                shot.eye = at(0, 1.05f, .1f);
                shot.target = at(0, .75f, 20.f);
                shot.lens = 55.f;
                shot.onCar = true;
                break;
            case View::Helicopter: {
                auto const nose = car.rotation * glm::vec3(0, 0, 1);
                shot.eye = car.position - nose * 20.f + glm::vec3(0, 24, 0);
                shot.target = heart + nose * 3.f;
                shot.lens = 40.f;
                break;
            }
            default: {
                shot.eye = at(0, 1.9f, -7.f);
                shot.target = at(0, -.35f, 2.f);
                shot.lens = 48.f;
                break;
            }
            }
            if (*m_current != View::Trackside) {
                if (*m_current != View::Bonnet && *m_current != View::Helicopter) shot.eye = KeepInside(shot.eye);
                // Not through a wall behind the car.
                auto clearance = [&](glm::vec3 eye) {
                    float const wall = sight(heart, eye);
                    return m_scenery ? std::min(wall, m_scenery(heart, eye)) : wall;
                };
                float free = clearance(shot.eye);
                if (*m_current != View::Bonnet && free < 1.f && free * glm::distance(heart,shot.eye) < 4.8f) {
                    // Low tunnel or a barrier beside the car: prefer a clear
                    // trailing shot over pushing the camera through the roof.
                    auto const trailing = at(0,1.8f,-7.f);
                    float const back = clearance(trailing);
                    if (back * glm::distance(heart,trailing) > free * glm::distance(heart,shot.eye)) {
                        shot.eye = trailing;
                        shot.target = at(0,-.35f,2.f);
                        shot.lens = 50.f;
                        free = back;
                    }
                }
                if (free < 1.f) shot.eye = heart + (shot.eye - heart) * std::max(.15f, free * .9f);
            }
            return shot;
        }
    };
}
