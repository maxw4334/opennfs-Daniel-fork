#include "Config.h"
#include "Preferences.h"

#include <argparse/argparse.hpp>

namespace OpenNFS {
    void Config::LoadPreferences() {
        try {
            static_cast<UserSettings &>(*this) = Preferences::Load(Preferences::Path(), std::filesystem::current_path());
            // Persist defaults/migrations once; legacy files then cease to be authoritative.
            SavePreferences();
        } catch (std::exception const &error) {
            LOG(WARNING) << "Could not load preferences: " << error.what();
        }
    }

    void Config::SavePreferences() const {
        auto const snapshot = Preferences::Snapshot(*this);
        auto const serialized = snapshot.dump();
        if (serialized == m_lastPreferencesSnapshot) return;
        // Failed writes are reported once per changed snapshot, not every frame.
        m_lastPreferencesSnapshot = serialized;
        try {
            Preferences::Save(Preferences::Path(), snapshot);
        } catch (std::exception const &error) {
            LOG(WARNING) << "Could not save preferences: " << error.what();
        }
    }

    void Config::InitFromCommandLine(int const argc, char **argv) {
        argparse::ArgumentParser program("OpenNFS", ONFS_VERSION, argparse::default_arguments::help);
        bool noUi = false;

        // Option name/short name, description, bound variable for parameter
        program.add_argument("--no-ui").help("Skip the menu and launch directly into a race").flag().store_into(noUi);
        program.add_argument("--car", "-c").help("Name of desired car").default_value(DEFAULT_CAR).store_into(car);
        program.add_argument("--carv", "-cv")
            .help("NFS Version containing desired car (NFS_2, NFS_3, NFS_3_PS1, NFS_4, NFS_4_PS1, NFS_5)")
            .default_value(DEFAULT_CAR_NFS_VER)
            .store_into(carTag);
        program.add_argument("--track", "-t").help("Name of desired track").default_value(DEFAULT_TRACK).store_into(track);
        program.add_argument("--trackv", "-tv")
            .help("NFS Version containing desired track (NFS_2, NFS_3, NFS_3_PS1, NFS_4, NFS_4_PS1, NFS_5)")
            .default_value(DEFAULT_TRACK_NFS_VER)
            .store_into(trackTag);
        program.add_argument("--fov").help("Field of view in degrees, measured horizontally on a 4:3 screen (wider screens see more)")
            .default_value(std::to_string(DEFAULT_FOV)).action([this](std::string const &v) { fov = std::stof(v); });
        program.add_argument("--ai-skill").help("Opponent skill: easy, normal, hard, or 0..1")
            .default_value(std::string("normal")).action([this](std::string const &v) {
                race.aiSkill = v == "easy" ? .3f : v == "normal" ? .65f : v == "hard" ? 1.f : std::stof(v);
            });
        program.add_argument("--police").help("With --hot-pursuit: drive a police car and stop the racers").flag().store_into(race.policePlayer);
        program.add_argument("--hot-pursuit").help("Race with police patrolling the course").flag().store_into(race.hotPursuit);
        program.add_argument("--chase-distance").help("Chase camera distance multiplier (1 = original)")
            .default_value(std::to_string(DEFAULT_CHASE_DISTANCE)).action([this](std::string const &v) { chaseDistance = std::stof(v); });
        program.add_argument("--resX", "-x").help("Horizontal screen resolution").default_value(RESOLUTION_NOT_SET).store_into(resX);
        program.add_argument("--resY", "-y").help("Vertical screen resolution").default_value(RESOLUTION_NOT_SET).store_into(resY);
        program.add_argument("--fixup-asset-paths")
            .help("Rename all available NFS files and folders to lowercase so can be consistent for ONFS read on Unix "
                  "systems")
            .flag()
            .store_into(renameAssets);

        try {
            program.parse_args(argc, argv);
            ui = !noUi;
        } catch (std::exception const &err) {
            LOG(WARNING) << err.what() << std::endl;
            LOG(WARNING) << program;
            std::exit(1);
        }
    }
} // namespace OpenNFS
