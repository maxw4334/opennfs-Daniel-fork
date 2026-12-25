#pragma once
#include <string>

#include "NFS3VehicleStep.h"
#include <Entities/Car.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace OpenNFS::NFS3 {
    enum class Transmission { Manual, Automatic };

    // Use the preserved original CARP fields, never the legacy Bullet tuning
    // fields or the NFS4 port's resampled torque curve. Inertia belongs to the
    // original rigid-body setup and is supplied explicitly by the caller.
    inline VehicleParameters ParametersFromCarp(LibOpenNFS::Car::PhysicsData const &data,
                                                Transmission transmission, float inverseYawInertia) {
        VehicleParameters result;
        int table = 0;
        auto copy = [&table](auto const &source, auto &destination) {
            ++table;
            // The original Eagle Talon pursuit car's torque curve has 42 points (one past the 41 the physics
            // reads); extra trailing points are ignored. A short table is still rejected.
            if (source.size() < destination.size())
                throw std::invalid_argument("Incomplete NFS3 CARP array (table " + std::to_string(table) + ": " +
                                            std::to_string(source.size()) + " of " + std::to_string(destination.size()) + ")");
            std::copy(source.begin(), source.begin() + std::ptrdiff_t(destination.size()), destination.begin());
        };
        // Gear tables only need the gears the car has: the Jaguar XJ220 pursuit car lists its seven and leaves the
        // eighth column out, where other cars write a zero.
        auto copyGears = [&](auto const &source, auto &destination, auto gears) {
            if (source.size() >= destination.size() || gears < 3 || source.size() < std::size_t(gears)) return copy(source, destination);
            ++table;
            destination.fill(0.f);
            std::copy(source.begin(), source.end(), destination.begin());
        };
        auto &p = result.powertrain;
        // High Stakes writes the same fields with torque at every 500 rpm instead of 256, and the turning circle's radius
        // where NFS III has its diameter (6.27 against 12.55 for the same Diablo).
        bool const highStakes = data.torqueCurve.size() == 21;
        if (highStakes) {
            ++table;
            for (std::size_t i = 0; i < p.torque.size(); ++i) {
                float const at = float(i) * 256.f / 500.f;
                auto const below = std::min(std::size_t(at), data.torqueCurve.size() - 1), above = std::min(below + 1, data.torqueCurve.size() - 1);
                p.torque[i] = data.torqueCurve[below] + (data.torqueCurve[above] - data.torqueCurve[below]) * (at - float(below));
            }
        } else copy(data.torqueCurve, p.torque);
        bool const automatic = transmission == Transmission::Automatic;
        result.automatic = automatic;
        auto const gears = automatic ? data.numberOfGearsAutomatic : data.numberOfGearsManual;
        copyGears(automatic ? data.velocityToRpmRatioAutomatic : data.velocityToRpmRatioManual, p.velocityToRPM, gears);
        copyGears(automatic ? data.gearEfficiencyAutomatic : data.gearEfficiencyManual, p.efficiency, gears);
        copy(data.shiftBlipInRpm, p.shiftBlip);
        copy(data.brakeBlipInRpm, p.brakeBlip);
        p.mass = data.mass;
        p.maximumVelocity = data.maximumVelocityOfCar;
        p.gasOffFactor = data.gasOffFactor;
        p.minimumRPM = static_cast<int>(data.engineMinimumRpm);
        p.redlineRPM = static_cast<int>(data.engineRedlineInRpm);
        p.gearCount = automatic ? data.numberOfGearsAutomatic : data.numberOfGearsManual;
        p.shiftDelay = data.gearShiftDelay;
        p.serialNumber = data.serialNumber;
        copy(data.brakeIncreasingCurve, result.inputs.brakeIncrease);
        copy(data.brakeDecreasingCurve, result.inputs.brakeDecrease);
        result.inputs.turnIn = data.turnInRamp;
        result.inputs.turnOut = data.turnOutRamp;
        result.inverseYawInertia = inverseYawInertia;
        result.frontDriveRatio = data.frontDriveRatio;
        result.maximumBrakingDeceleration = data.maximumBrakingDeceleration;
        result.frontBrakeBias = data.frontBiasBrakeRatio;
        result.frontGripBias = data.frontGripBias;
        result.lateralGripMultiplier = data.lateralAccelerationGripMultiplier;
        result.minimumSteeringAcceleration = data.minimumSteeringAcceleration;
        result.downforceMultiplier = data.aerodynamicDownforceMultiplier;
        result.loadTransferFactor = data.gTransferFactor;
        result.turningCircleRadius = data.turningCircleRadius * (highStakes ? 2.f : 1.f);
        result.abs = data.usesAntilockBrakeSystem;
        if (!std::isfinite(inverseYawInertia) || inverseYawInertia <= 0 ||
            !std::isfinite(result.lateralGripMultiplier) || result.lateralGripMultiplier <= 0) {
            throw std::invalid_argument("Invalid NFS3 inertia or lateral grip");
        }
        (void)PreparePowertrain(p); // Validate active gearing and drag lookup.
        return result;
    }
}
