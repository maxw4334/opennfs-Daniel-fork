#pragma once
#include "Archive.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <optional>
#include <vector>

namespace OpenNFS::Replay {
    // One car at one moment, as it was drawn and heard. Index zero of the poses is the body, then the four wheels.
    struct CarMoment {
        std::array<glm::vec3, 5> position{};
        std::array<glm::quat, 5> rotation{glm::quat(1, 0, 0, 0), glm::quat(1, 0, 0, 0), glm::quat(1, 0, 0, 0),
                                          glm::quat(1, 0, 0, 0), glm::quat(1, 0, 0, 0)};
        float kmh{}, skid{}, throttle{};
        std::uint16_t rpm{}, redline{}, airborne{};
        std::int8_t gear{};
        bool brakeLights{}, headlights{}, emergency{}, horn{};
    };
    // A sound that starts once. Loops (engines, tyres, sirens) come from the moments instead.
    struct Sound {
        enum class Kind : std::uint8_t { Countdown, Radar, Impact, Radio, RadioCut, Announcer };
        double time{};
        Kind kind{};
        unsigned slot{}, car{}; // bank slot; car that was hit
        float strength{};       // gain, or the change of speed in an impact
        std::array<unsigned, 12> words{}; // radio clips in order
        unsigned wordCount{};
    };

    // Wheels go as offsets from the body and rotations in 16 bits a number: a tenth of a millimetre and a few thousandths
    // of a degree, at little over half the size.
    inline void Exchange(Archive &file, CarMoment &car) {
        auto const turn = [&](glm::quat &q) {
            for (float *c : {&q.w, &q.x, &q.y, &q.z}) {
                auto small = std::int16_t(std::lround(std::clamp(*c, -1.f, 1.f) * 32767.f));
                file(small);
                if (file.Reading()) *c = float(small) / 32767.f;
            }
            if (file.Reading()) { float const length = glm::length(q); q = length > .5f ? q * (1.f / length) : glm::quat(1, 0, 0, 0); }
        };
        Vector(file, car.position[0]);
        turn(car.rotation[0]);
        for (std::size_t wheel = 1; wheel < car.position.size(); ++wheel) {
            for (int axis = 0; axis < 3; ++axis) {
                auto small = std::int16_t(std::lround(std::clamp(car.position[wheel][axis] - car.position[0][axis], -7.9f, 7.9f) * 4096.f));
                file(small);
                if (file.Reading()) car.position[wheel][axis] = car.position[0][axis] + float(small) / 4096.f;
            }
            turn(car.rotation[wheel]);
        }
        file(car.kmh, car.skid, car.throttle, car.rpm, car.redline, car.airborne, car.gear);
        std::uint8_t flags = car.brakeLights | car.headlights << 1 | car.emergency << 2 | car.horn << 3;
        file(flags);
        car.brakeLights = flags & 1; car.headlights = flags & 2; car.emergency = flags & 4; car.horn = flags & 8;
    }

    inline CarMoment Between(CarMoment const &a, CarMoment const &b, float f) {
        // Put back on the road: a cut, not a flight across the map.
        constexpr float Teleport = 12.f;
        if (glm::distance(a.position[0], b.position[0]) > Teleport) return f < .5f ? a : b;
        CarMoment at = f < .5f ? a : b;
        for (std::size_t i = 0; i < at.position.size(); ++i) {
            at.position[i] = glm::mix(a.position[i], b.position[i], f);
            at.rotation[i] = glm::normalize(glm::slerp(a.rotation[i], b.rotation[i], f));
        }
        at.kmh = glm::mix(a.kmh, b.kmh, f);
        at.skid = glm::mix(a.skid, b.skid, f);
        at.throttle = glm::mix(a.throttle, b.throttle, f);
        at.rpm = std::uint16_t(glm::mix(float(a.rpm), float(b.rpm), f));
        return at;
    }

    // Everything of a race needed to show it again. Moments are taken Rate times a second, sounds when they happen.
    // When a race outgrows Budget the oldest seconds go, so memory stays bounded.
    class Recording {
      public:
        static constexpr double Rate = 32.;
        static constexpr std::size_t Budget = 192u << 20;

        // Whether a moment is due after this much more race time.
        bool Advance(double seconds) {
            m_now += std::max(0., seconds);
            return m_moments.empty() || m_now - m_moments.back().time >= 1. / Rate - 1e-6;
        }
        double Now() const { return m_now; }
        void Take(std::vector<CarMoment> cars) {
            m_bytes += cars.size() * sizeof(CarMoment);
            m_moments.push_back({m_now, std::move(cars)});
            while (m_bytes > m_budget && m_moments.size() > 2) {
                m_bytes -= m_moments.front().cars.size() * sizeof(CarMoment);
                m_moments.pop_front();
            }
        }
        void Note(Sound sound) {
            sound.time = m_now;
            m_sounds.push_back(sound);
        }
        bool Empty() const { return m_moments.size() < 2; }
        double Begin() const { return m_moments.empty() ? 0. : m_moments.front().time; }
        double End() const { return m_moments.empty() ? 0. : m_moments.back().time; }
        void SetBudget(std::size_t bytes) { m_budget = bytes; }

        std::vector<CarMoment> At(double time) const {
            if (m_moments.empty()) return {};
            auto const next = std::lower_bound(m_moments.begin(), m_moments.end(), time,
                                               [](Moment const &m, double t) { return m.time < t; });
            if (next == m_moments.begin()) return next->cars;
            if (next == m_moments.end()) return m_moments.back().cars;
            auto const &a = *std::prev(next), &b = *next;
            float const f = float((time - a.time) / std::max(1e-9, b.time - a.time));
            std::vector<CarMoment> cars(std::min(a.cars.size(), b.cars.size()));
            for (std::size_t i = 0; i < cars.size(); ++i) cars[i] = Between(a.cars[i], b.cars[i], f);
            return cars;
        }
        CarMoment CarAt(double time, std::size_t car) const {
            auto const next = std::lower_bound(m_moments.begin(), m_moments.end(), time,
                                               [](Moment const &m, double t) { return m.time < t; });
            auto const pick = [&](auto it) { return car < it->cars.size() ? it->cars[car] : CarMoment{}; };
            if (m_moments.empty()) return {};
            if (next == m_moments.begin()) return pick(next);
            if (next == m_moments.end()) return pick(std::prev(next));
            auto const before = std::prev(next);
            return Between(pick(before), pick(next), float((time - before->time) / std::max(1e-9, next->time - before->time)));
        }
        // Sounds starting after `from`, up to and including `to`. Nothing when going backwards.
        template <class Heard> void Sounds(double from, double to, Heard &&heard) const {
            auto at = std::upper_bound(m_sounds.begin(), m_sounds.end(), from, [](double t, Sound const &s) { return t < s.time; });
            for (; at != m_sounds.end() && at->time <= to; ++at) heard(*at);
        }

        void Exchange(Archive &file) {
            file(m_now);
            file.Items(m_moments, 12, [&](Moment &moment) {
                file(moment.time);
                file.Items(moment.cars, 80, [&](CarMoment &car) { Replay::Exchange(file, car); });
            });
            file.Items(m_sounds, 24, [&](Sound &sound) {
                file(sound.time, sound.kind, sound.slot, sound.car, sound.strength, sound.wordCount);
                sound.wordCount = std::min(sound.wordCount, unsigned(sound.words.size()));
                for (unsigned i = 0; i < sound.wordCount; ++i) file(sound.words[i]);
            });
            if (!file.Reading()) return;
            m_bytes = 0;
            for (auto const &moment : m_moments) m_bytes += moment.cars.size() * sizeof(CarMoment);
            if (!std::ranges::is_sorted(m_moments, {}, &Moment::time) || !std::ranges::is_sorted(m_sounds, {}, &Sound::time))
                throw std::runtime_error("The replay file is damaged");
        }
        // How many cars every moment has, or nothing if they differ.
        std::optional<std::size_t> Cars() const {
            if (m_moments.empty()) return {};
            for (auto const &moment : m_moments) if (moment.cars.size() != m_moments.front().cars.size()) return {};
            return m_moments.front().cars.size();
        }

      private:
        struct Moment {
            double time{};
            std::vector<CarMoment> cars;
        };
        std::deque<Moment> m_moments;
        std::vector<Sound> m_sounds;
        double m_now{};
        std::size_t m_bytes{}, m_budget{Budget};
    };

    // Something that changes now and then (a spike strip, a knocked-over sign): its last state at or before a time.
    template <class T> class Changes {
      public:
        void Set(double time, T value) { m_states.push_back({time, std::move(value)}); }
        bool Empty() const { return m_states.empty(); }
        T const &Last() const { return m_states.back().second; }
        T const *At(double time) const {
            auto const next = std::upper_bound(m_states.begin(), m_states.end(), time, [](double t, auto const &s) { return t < s.first; });
            return next == m_states.begin() ? nullptr : &std::prev(next)->second;
        }
        // Since when it has been like this: the first of the states up to now that all satisfy same.
        template <class Same> double Since(double time, Same same) const {
            auto next = std::upper_bound(m_states.begin(), m_states.end(), time, [](double t, auto const &s) { return t < s.first; });
            double from = time;
            while (next != m_states.begin() && same(std::prev(next)->second)) from = (--next)->first;
            return from;
        }
        template <class Each> void Exchange(Archive &file, Each &&each) {
            file.Items(m_states, 8, [&](auto &state) { file(state.first); each(state.second); });
        }
      private:
        std::vector<std::pair<double, T>> m_states;
    };

    // The tape: play, pause, fast forward and rewind, at half, normal or double speed.
    class Playhead {
      public:
        enum class Motion { Play, Forward, Rewind };
        static constexpr std::array Speeds{.5, 1., 2.};
        static constexpr double Scan = 4.; // fast forward and rewind, times the chosen speed

        Playhead(double begin, double end) : m_begin(begin), m_end(end), m_time(begin) {}
        // Moves on and returns where it was.
        double Step(double seconds) {
            double const before = m_time;
            m_time = std::clamp(m_time + seconds * Pace(), m_begin, m_end);
            if (!m_paused && ((m_time >= m_end && Pace() > 0) || (m_time <= m_begin && Pace() < 0))) {
                m_paused = true;
                m_motion = Motion::Play;
            }
            return before;
        }
        double Pace() const {
            if (m_paused) return 0.;
            double const speed = Speeds[m_speed];
            return m_motion == Motion::Play ? speed : m_motion == Motion::Forward ? Scan * speed : -Scan * speed;
        }
        void Pause() { m_paused = true; m_motion = Motion::Play; }
        void TogglePlay() {
            // Out of fast forward or rewind, the button goes back to playing.
            if (!m_paused && m_motion != Motion::Play) { m_motion = Motion::Play; return; }
            m_paused = !m_paused;
            if (!m_paused && m_time >= m_end) m_time = m_begin;
        }
        void Run(Motion motion) {
            m_motion = !m_paused && m_motion == motion ? Motion::Play : motion;
            m_paused = false;
        }
        void Seek(double time) { m_time = std::clamp(time, m_begin, m_end); }
        void Faster(int by) { m_speed = std::clamp(m_speed + by, 0, int(Speeds.size()) - 1); }
        double Speed() const { return Speeds[m_speed]; }
        double Time() const { return m_time; }
        double Begin() const { return m_begin; }
        double End() const { return m_end; }
        bool Paused() const { return m_paused; }
        Motion Moving() const { return m_motion; }

      private:
        double m_begin{}, m_end{}, m_time{};
        int m_speed{1};
        bool m_paused{};
        Motion m_motion{Motion::Play};
    };
}
