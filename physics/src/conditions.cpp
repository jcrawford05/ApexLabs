#include "apex/physics/conditions.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

#include "apex/physics/numeric.h"
#include "apex/physics/units.h"

namespace apex::physics::conditions {
namespace {

double Clamp01(double x) { return std::min(1.0, std::max(0.0, x)); }

template <size_t N>
int IndexOf(const std::array<const char*, N>& names, const std::string& name, const char* kind) {
    for (size_t i = 0; i < N; ++i) {
        if (name == names[i]) return static_cast<int>(i);
    }
    throw std::invalid_argument(std::string("unknown ") + kind + " '" + name + "'");
}

}  // namespace

int GripStateIndex(const std::string& name) { return IndexOf(kGripStates, name, "grip state"); }

int BrakeCoolingIndex(const std::string& name) {
    return IndexOf(kBrakeCooling, name, "brake cooling");
}

double WetGripFactor(const TireCompound& tire, const ConditionsCalibration& cal, double rain_frac) {
    const double dry = tire.wet_grip_factors[0];
    const double damp = tire.wet_grip_factors[1];
    const double wet = tire.wet_grip_factors[2];
    const double r = Clamp01(rain_frac);
    if (r <= cal.damp_rain_frac) return dry + (damp - dry) * r / cal.damp_rain_frac;
    if (r <= cal.wet_rain_frac) {
        const double f = (r - cal.damp_rain_frac) / (cal.wet_rain_frac - cal.damp_rain_frac);
        return damp + (wet - damp) * f;
    }
    const double f = (r - cal.wet_rain_frac) / (1.0 - cal.wet_rain_frac);
    return wet * (1.0 + (cal.standing_water_factor - 1.0) * f);
}

double Wetness(const ConditionsCalibration& cal, double rain_frac) {
    return Clamp01(rain_frac / cal.wet_rain_frac);
}

double TrackTempFactor(const TireCompound& tire, const ConditionsCalibration& cal,
                       const Environment& env) {
    const double error = env.track_temp_k - tire.optimal_track_temp_k;
    const double dry_factor =
        std::max(cal.track_temp_min_factor, 1.0 - cal.track_temp_loss_per_k2 * error * error);
    return 1.0 + (dry_factor - 1.0) * (1.0 - Wetness(cal, env.rain_frac));
}

double SurfaceFactor(const ConditionsCalibration& cal, const Environment& env) {
    const double state = cal.grip_state_factors[GripStateIndex(env.grip_state)];
    return state * (1.0 - cal.roughness_grip_loss * Clamp01(env.roughness_frac));
}

double EvolutionFactor(const ConditionsCalibration& cal, const Environment& env, int lap_index) {
    if (!env.track_evolution) return 1.0;
    return 1.0 + std::min(cal.evolution_max_gain, cal.evolution_gain_per_lap * lap_index);
}

double WearFactor(const TireCompound& tire, int lap_index) {
    return std::max(0.0, 1.0 - tire.grip_loss_per_lap * lap_index);
}

double GripFactor(const CarParams& car, const Environment& env, const ConditionsCalibration& cal,
                  int lap_index) {
    const TireCompound& tire = car.tire;
    return WetGripFactor(tire, cal, env.rain_frac) * TrackTempFactor(tire, cal, env) *
        SurfaceFactor(cal, env) * EvolutionFactor(cal, env, lap_index) * WearFactor(tire, lap_index);
}

double DragFactor(const CarParams& car, const ConditionsCalibration& cal) {
    return cal.brake_cooling_drag_factors[BrakeCoolingIndex(car.setup.brake_cooling)];
}

double BrakeForceFactor(const CarParams& car, const ConditionsCalibration& cal) {
    return cal.brake_cooling_brake_factors[BrakeCoolingIndex(car.setup.brake_cooling)];
}

double FloorFactor(const ConditionsCalibration& cal, const Environment& env) {
    return 1.0 - cal.roughness_floor_loss * Clamp01(env.roughness_frac);
}

double HeadwindMs(const Environment& env, const ConditionsCalibration& cal, double heading_rad) {
    return env.wind_speed_m_s * std::sin(heading_rad + cal.wind_from_rad);
}

double FuelAfterLaps(double start_fuel_kg, const ConditionsCalibration& cal, double lap_length_m,
                     int laps) {
    return std::max(0.0, start_fuel_kg - cal.fuel_burn_kg_per_m * lap_length_m * laps);
}

double TireTemperatureK(const TireCompound& tire, const Environment& env,
                        const ConditionsCalibration& cal, double a_x_m_s2, double a_y_m_s2) {
    const double load_g = PyHypot(a_x_m_s2, a_y_m_s2) / units::kG;
    return tire.optimal_temp_k + cal.tire_temp_k_per_g * (load_g - cal.tire_temp_reference_g) +
        cal.tire_temp_track_coupling * (env.track_temp_k - tire.optimal_track_temp_k) -
        cal.tire_temp_rain_cooling_k * Clamp01(env.rain_frac);
}

}  // namespace apex::physics::conditions
