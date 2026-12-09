// apexsim: solve a lap (or a run of laps) from the command line, the C++
// twin of `python -m apexphys run`.
//
//   apexsim --car CAR.json --track TRACK.json [--data DIR] [--ds M]
//           [--fuel-kg KG] [--standing-start] [--laps N] [--rain-pct P]

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>

#include "apex/physics/conditions.h"
#include "apex/physics/params.h"
#include "apex/physics/solver.h"
#include "apex/physics/units.h"

namespace ap = apex::physics;

namespace {

std::string FormatLapTime(double seconds) {
    const int minutes = static_cast<int>(seconds / 60.0);
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%d:%06.3f", minutes, seconds - 60.0 * minutes);
    return buffer;
}

int Usage() {
    std::fprintf(stderr,
                 "usage: apexsim --car CAR.json --track TRACK.json [--data DIR] [--ds M]\n"
                 "               [--fuel-kg KG] [--standing-start] [--laps N] [--rain-pct P]\n");
    return 2;
}

}  // namespace

int main(int argc, char** argv) {
    std::string car_path, track_path, data_dir = APEX_PHYSICS_DATA_DIR;
    double ds = -1.0, fuel = -1.0, rain_pct = -1.0;
    int laps = 1;
    bool standing = false;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto value = [&]() -> const char* { return i + 1 < argc ? argv[++i] : nullptr; };
        const char* v = nullptr;
        if (arg == "--standing-start") {
            standing = true;
        } else if (arg == "--car" && (v = value())) {
            car_path = v;
        } else if (arg == "--track" && (v = value())) {
            track_path = v;
        } else if (arg == "--data" && (v = value())) {
            data_dir = v;
        } else if (arg == "--ds" && (v = value())) {
            ds = std::atof(v);
        } else if (arg == "--fuel-kg" && (v = value())) {
            fuel = std::atof(v);
        } else if (arg == "--laps" && (v = value())) {
            laps = std::atoi(v);
        } else if (arg == "--rain-pct" && (v = value())) {
            rain_pct = std::atof(v);
        } else {
            return Usage();
        }
    }
    if (car_path.empty() || track_path.empty()) return Usage();

    try {
        const ap::PhysicsData data = ap::LoadPhysicsData(data_dir);
        const ap::CarParams car = ap::LoadCar(car_path, data);
        const ap::TrackModel track = ap::LoadTrack(track_path);
        ap::Environment env = ap::DefaultEnvironment(data);
        ap::SolverConfig config = ap::DefaultSolverConfig();
        if (ds > 0.0) config.ds_m = ds;
        if (fuel >= 0.0) config.start_fuel_kg = fuel;
        if (laps < 1) throw ap::ParamError("--laps must be at least 1");
        config.laps = laps;
        config.standing_start = standing;
        if (rain_pct >= 0.0) env.rain_frac = ap::units::PctToFrac(std::fmin(rain_pct, 100.0));

        std::printf("Car: %s (era: %s)\n", car.name.c_str(), car.era.name.c_str());
        std::printf("Track: %s, %.0f m, %zu segments\n", track.name.c_str(), track.LengthM(),
                    track.segments.size());
        std::printf("Track-condition grip factor: x%.3f (placeholder model)\n",
                    ap::conditions::GripFactor(car, env, data.calibration.conditions));

        const ap::RunSolution run = ap::SolveRun(car, track, env, data.calibration, config);
        if (run.laps.size() > 1) {
            for (size_t k = 0; k < run.laps.size(); ++k) {
                std::printf("  lap %2zu: %s  fuel %5.1f kg  grip x%.3f\n", k + 1,
                            FormatLapTime(run.laps[k].lap_time_s).c_str(), run.laps[k].fuel_kg,
                            run.laps[k].grip_factor);
            }
            std::printf("Total: %s, fastest lap %d\n", FormatLapTime(run.TotalTimeS()).c_str(),
                        run.FastestLapIndex() + 1);
        }
        const ap::LapSolution& lap = run.FastestLap();
        std::printf("%s: %s\n", run.laps.size() == 1 ? "Lap time" : "Fastest lap",
                    FormatLapTime(lap.lap_time_s).c_str());
        std::printf("Sectors:");
        for (double t : lap.sector_times_s) std::printf("  %.3f s", t);
        std::printf("\nTop speed: %.1f km/h at %.0f m\n", ap::units::MsToKmh(lap.top_speed_m_s),
                    lap.top_speed_at_m);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 2;
    }
    return 0;
}
