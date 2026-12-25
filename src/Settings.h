#pragma once
#include "GraphicsOptions.h"
#include "Race/OpponentSettings.h"
#include "Physics/PhysicsModels.h"
#include "Physics/PhysicsCompatibility.h"
#include <cstdint>
#include <string>
#include <vector>

namespace OpenNFS {
    enum class HudTheme { Automatic, HotPursuit, HighStakes };
    struct AudioSettings {
        double musicVolume{.35};
        float effectsVolume{1.f};
        std::vector<std::string> excludedMenuSongs;
    };
    struct DisplaySettings {
        HudTheme hudTheme{HudTheme::Automatic};
        bool analogHud{}, rearViewMirror{true}, raceHud{true}, metricHud{true};
        bool legacyMinimap{}, debugOverlay{};
        int performance{2}; // frame rate overlay: 0 off, 1 frame rate, 2 with graph and hardware
        int HudChoice() const { return raceHud ? int(hudTheme) : 3; }
        void SetHudChoice(int choice) {
            if (choice < 0 || choice > 3) return;
            raceHud = choice != 3;
            if (raceHud) hudTheme = HudTheme(choice);
        }
    };
    // Consumed when a race is constructed. Live rendering options belong to
    // ParamData; changing these setup values does not mutate an existing race.
    struct RaceSetup {
        std::uint32_t nRacers{};
        OpponentSettings opponents;
        bool automaticTransmission{true}, raceWeather{}, raceNight{};
        float aiSkill{.65f}; // opponents: 0 = easy, .65 = normal, 1 = hard
        bool hotPursuit{};   // police patrol the course (NFS III physics)
        int traffic{1};      // everyday cars on the road: 0 none, 1 light, 2 heavy (NFS III physics)
        bool policePlayer{}; // Hot Pursuit from the other side: the player drives a police car
        bool OnPoliceDuty() const { return hotPursuit && policePlayer; }
        bool preferOriginalPhysics{true};
        PhysicsModel physicsModel{PhysicsModel::NFS3_PC};
        void ResolvePhysics(NFSVersion car, NFSVersion track) {
            physicsModel = PhysicsModel::BULLET;
            if (!preferOriginalPhysics) return;
            for (auto model : {PhysicsModel::NFS3_PC, PhysicsModel::NFS4_PC})
                if (CheckPhysicsCompatibility(model, car, track).supported) physicsModel = model;
            // Police drive with NFS III physics, and everybody in a race has to share one.
            if (hotPursuit && physicsModel == PhysicsModel::NFS4_PC) physicsModel = PhysicsModel::NFS3_PC;
        }
    };
    struct UserSettings {
        GraphicsOptions graphics;
        AudioSettings audio;
        DisplaySettings display;
        RaceSetup race;
        bool classicMenu{};
        std::string debugWindowLayout;
    };
}
