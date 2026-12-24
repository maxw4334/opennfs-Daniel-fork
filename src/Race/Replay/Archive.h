#pragma once
#include "Recording.h"
#include <cmath>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace OpenNFS::Replay {
    // Local replay format. Store fields, never object representations containing pointers or padding.
    class Archive {
        std::fstream file;
        bool reading;
        std::size_t remaining = Recording::Budget + (96u << 20);

        static void Check(bool ok) {
            if (!ok) throw std::runtime_error("Invalid, incomplete or oversized replay");
        }
        template<class T> void Field(T &x) {
            static_assert(std::is_arithmetic_v<T> || std::is_enum_v<T>);
            Check(remaining >= sizeof x);
            remaining -= sizeof x;
            auto p = reinterpret_cast<char *>(&x);
            if (reading) file.read(p, sizeof x);
            else file.write(p, sizeof x);
            if constexpr (std::is_floating_point_v<T>) Check(std::isfinite(x) && std::abs(x) < 1e9);
        }
        void Field(bool &x) {
            std::uint8_t b = x;
            Field(b);
            Check(b <= 1);
            if (reading) x = b != 0;
        }
        void Field(glm::vec3 &p) { Fields(p.x,p.y,p.z); }
        void Field(glm::quat &q) { Fields(q.x,q.y,q.z,q.w); Check(std::abs(glm::dot(q,q)-1.f)<.05f); }
        template<class... T> void Fields(T &...x) { (Field(x), ...); }
        template<class T, class F> void Optional(std::optional<T> &item, F visit) {
            bool present = item.has_value();
            Field(present);
            if (reading && present) item.emplace();
            if (present) visit(*item);
        }
        template<class List, class F> void ListOf(List &list, std::size_t limit, F visit) {
            std::uint32_t count = list.size();
            Field(count);
            Check(count <= limit);
            for (unsigned i=0; i<count; ++i) {
                if (reading) list.emplace_back();
                visit(list[i]);
            }
        }
        template<class T, class F> void History(Changes<T> &changes, F visit) {
            double last = 0;
            ListOf(changes.m_states, 1500000, [&](auto &entry) {
                Field(entry.first);
                Check(entry.first >= last);
                last = entry.first;
                visit(entry.second);
            });
        }
      public:
        static bool Valid(std::string const &name) {
            return !name.empty() && name.size() <= 64 && name.find_first_not_of(
                "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 _-") == std::string::npos &&
                name.front() != ' ' && name.back() != ' ';
        }
        Archive(std::filesystem::path path, bool load, std::string const &setup) : reading(load) {
            file.exceptions(std::ios::failbit | std::ios::badbit);
            file.open(path, std::ios::binary | (load ? std::ios::in : std::ios::out));
            std::string header = "ONFS-RPL-1\n" + setup + "\n";
            if (load) {
                std::string actual(header.size(), ' ');
                file.read(actual.data(), actual.size());
                if (actual != header) throw std::runtime_error("Different replay version, track, mode or vehicle lineup");
            } else file.write(header.data(), header.size());
        }
        void Finish() { file.close(); }
        void Tape(Recording &tape, std::size_t cars) {
            Check(cars > 0);
            double last = -1;
            ListOf(tape.m_moments, Recording::Budget / sizeof(CarMoment) / cars, [&](auto &m) {
                Field(m.time);
                Check(m.time >= 0 && m.time > last);
                last = m.time;
                if (reading) m.cars.resize(cars);
                Check(m.cars.size() == cars);
                for (auto &c : m.cars) {
                    for (auto &p : c.position) Field(p);
                    for (auto &q : c.rotation) Field(q);
                    Fields(c.kmh,c.skid,c.throttle,c.rpm,c.redline,c.airborne,c.gear,c.brakeLights,c.headlights,c.emergency,c.horn);
                }
            });
            Check(!tape.Empty());
            if (reading) {
                tape.m_now = tape.End();
                tape.m_bytes = tape.m_moments.size()*cars*sizeof(CarMoment);
            }
            last = 0;
            ListOf(tape.m_sounds, 500000, [&](Sound &s) {
                Fields(s.time,s.kind,s.slot,s.car,s.strength,s.wordCount);
                Check(s.kind <= Sound::Kind::RadioCut && s.time >= last && s.wordCount <= s.words.size());
                last = s.time;
                for (auto &word : s.words) Field(word);
            });
        }
        template<class Marks, class Smoke, class Strips, class Props, class Standings>
        void Scene(Marks &marks, Smoke &smoke, Strips &strips, Props &props, Standings &standings) {
            ListOf(marks, 1500000, [&](auto &m) {
                auto &q = m.quad;
                Fields(m.time,m.block,m.origin,q.start.left,q.start.right,q.end.left,q.end.right,
                       q.startOpacity,q.endOpacity,q.repeats,q.material);
                Check(unsigned(q.material) == 1 || unsigned(q.material) == 2);
            });
            ListOf(smoke, 400000, [&](auto &p) {
                auto &w = p.wheel;
                Fields(p.time,p.tick,p.type,w.position,w.velocity,w.right,w.wheel,w.surface,w.weather,
                       w.speed,w.slip,w.touching,w.wheelspin);
            });
            History(strips, [&](auto &value) {
                Optional(value, [&](auto &s) {
                    Fields(s.centre,s.right,s.forward,s.up,s.from,s.to,s.opening,s.row);
                    Check(std::abs(s.to-s.from)<1000);
                });
            });
            for (auto &prop : props) History(prop.poses, [&](auto &p) { Fields(p.position,p.rotation); });
            History(standings, [&](auto &s) {
                Fields(s.lap,s.lapCount,s.position,s.fieldSize,s.elapsedTicks,s.currentLapTicks,s.finished);
                auto ticks = [&](int &n) { Field(n); };
                Optional(s.lastLapTicks,ticks);
                Optional(s.bestLapTicks,ticks);
            });
        }
    };
}
