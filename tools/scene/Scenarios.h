#pragma once

#include "../../src/Physics/PhysicsManager.h"
#include "../../src/Scene/Track.h"
#include "SceneContext.h"

namespace OpenNFS::Tools {
    bool RunMenuScenario(SceneContext const &context);
    bool RunTrackScenario(SceneContext const &context, std::shared_ptr<Track> const &track);
    bool RunSessionScenario(SceneContext const &context, std::shared_ptr<Track> const &track);
    void RenderRaceScene(SceneContext const &context, std::shared_ptr<Track> const &track);
    void ValidateRaceFinish(std::shared_ptr<GLFWwindow> const &window, std::shared_ptr<Logger> const &logger,
                            std::shared_ptr<Track> const &track, NFSVersion carVersion, char const *carName, std::string const &output);
    void ValidateSkidCache(std::filesystem::path const &archive, bool groundMarks);
    void ValidateFallbackAI(std::shared_ptr<Track> const &track, NFSVersion carVersion, char const *carName);
    void ValidateAIProgress(std::shared_ptr<Track> const &track, char const *carName);
    void ValidatePoliceTurns(std::shared_ptr<Track> const &track, char const *carName);
    void ValidateRoadblocks(std::shared_ptr<Track> const &track, char const *carName);
    void ReportFlatTyres(std::shared_ptr<Track> const &track, char const *carName);
    void ReportPolicePace(std::shared_ptr<Track> const &track, char const *carName);
    void ReportPolicePit(std::shared_ptr<Track> const &track, char const *carName);
    void ReportJumps(std::shared_ptr<Track> const &track, char const *carName);
    void ReportResets(std::shared_ptr<Track> const &track, char const *carName);
    void ReportPillars(std::shared_ptr<Track> const &track, char const *carName);
    void ReportEdges(std::shared_ptr<Track> const &track, char const *carName);
    void ReportShortcuts(std::shared_ptr<Track> const &track, char const *carName);
    void ReportClimbs(std::shared_ptr<Track> const &track, char const *carName);
    void ReportChaseCamera(std::shared_ptr<Track> const &track, char const *carName);
    void ValidateTrackEffects(Track &track, PhysicsManager &physics);
} // namespace OpenNFS::Tools
