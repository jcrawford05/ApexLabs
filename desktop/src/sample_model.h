// Sample laps until the physics engine is connected.
//
// Starts from the track's real reference lap (OpenF1 pole lap) and scales each
// segment for the car: corners by grip (tyres + downforce, weighted by corner
// speed), straights by power over drag, braking by brakes and grip, and every
// segment a little for mass. Also lists, per section, the settings that moved
// the time most against a baseline car. It is a rough stand-in, labelled as
// sample data everywhere it shows.
#pragma once

#include <string>

#include "run_result.h"
#include "track_setup.h"
#include "vehicle.h"

// False (with a reason) if the track has no usable reference lap.
bool MakeModelRun(
    const Track& track,
    const Vehicle& vehicle,
    const Weather& weather,
    RunResult* out,
    std::string* why_not);
