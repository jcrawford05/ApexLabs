// App <-> local database: opening the file, saving and loading runs, cars and
// tracks, import / export, and persisting Settings.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <map>

#include <SDL3/SDL.h>

#include "app.h"
#include "imgui.h"
#include "sample_model.h"
#include "sim_bridge.h"
#include "storage.h"
#include "theme.h"
#include "widgets.h"

using nlohmann::json;
using storage::ExpandHome;

namespace {

constexpr int kMaxHistoryRuns = 200;
constexpr const char* kPreferencesKey = "preferences";

std::string TimeLabel() {
    SDL_Time time = 0;
    SDL_DateTime dt{};
    if (!SDL_GetCurrentTime(&time) || !SDL_TimeToDateTime(time, &dt, true)) {
        return "";
    }
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "%02d:%02d", dt.hour, dt.minute);
    return buffer;
}

void Log(App& app, const std::string& text, bool ok) {
    app.import_log.insert(app.import_log.begin(), {text, ok, TimeLabel()});
    if (app.import_log.size() > 32) {
        app.import_log.resize(32);
    }
}

std::string FileName(const std::string& path) {
    return path.substr(path.find_last_of("/\\") + 1);
}

// Small config file beside the app's preferences folder. Only the database
// location lives here, since everything else is stored in the database.
std::string ConfigPath() {
    char* pref = SDL_GetPrefPath("ApexLabs", "ApexLabs");
    if (!pref) {
        return {};
    }
    std::string path = std::string(pref) + "config.json";
    SDL_free(pref);
    return path;
}

void LoadConfig(Preferences& prefs) {
    std::string text;
    const std::string path = ConfigPath();
    if (path.empty() || !storage::ReadTextFile(path, &text, nullptr)) {
        return;
    }
    const json config = json::parse(text, nullptr, false);
    if (config.is_object() && config.contains("database_path") &&
        config["database_path"].is_string()) {
        prefs.database_path = config["database_path"].get<std::string>();
    }
}

void SaveConfig(const Preferences& prefs) {
    const std::string path = ConfigPath();
    if (!path.empty()) {
        storage::WriteTextFile(
            path, json{{"database_path", prefs.database_path}}.dump(2), nullptr);
    }
}

json PreferencesToJson(const Preferences& p) {
    return {
        {"regulation", p.regulation},
        {"time_step", p.time_step},
        {"telemetry_spacing_m", p.telemetry_spacing_m},
        {"default_wet", p.default_wet},
        {"default_air_c", p.default_air_c},
        {"default_track_c", p.default_track_c},
        {"reference_mode", p.reference_lap},
        {"speed_unit", static_cast<int>(p.speed_unit)},
        {"temp_unit", static_cast<int>(p.temp_unit)},
        {"default_map_coloring", static_cast<int>(p.default_map_coloring)},
        {"neutral_band_s", p.neutral_band_s},
        {"show_section_numbers", p.show_section_numbers},
        {"autosave_runs", p.autosave_runs},
        {"keep_telemetry", p.keep_telemetry},
        {"telemetry_in_exports", p.telemetry_in_exports},
    };
}

void PreferencesFromJson(const json& j, Preferences& p) {
    if (!j.is_object()) {
        return;
    }
    auto get_int = [&](const char* key, int fallback, int lo, int hi) {
        return j.contains(key) && j[key].is_number_integer()
            ? std::clamp(j[key].get<int>(), lo, hi)
            : fallback;
    };
    auto get_float = [&](const char* key, float fallback) {
        return j.contains(key) && j[key].is_number() ? j[key].get<float>() : fallback;
    };
    auto get_bool = [&](const char* key, bool fallback) {
        return j.contains(key) && j[key].is_boolean() ? j[key].get<bool>() : fallback;
    };
    p.regulation = get_int("regulation", p.regulation, 0, kRegulationCount - 1);
    p.time_step = get_int("time_step", p.time_step, 0, 2);
    p.telemetry_spacing_m = get_float("telemetry_spacing_m", p.telemetry_spacing_m);
    p.default_wet = get_bool("default_wet", p.default_wet);
    p.default_air_c = get_float("default_air_c", p.default_air_c);
    p.default_track_c = get_float("default_track_c", p.default_track_c);
    p.reference_lap = get_int("reference_mode", p.reference_lap, 0, kReferenceLapCount - 1);
    p.speed_unit = static_cast<SpeedUnit>(
        get_int("speed_unit", static_cast<int>(p.speed_unit), 0, 2));
    p.temp_unit = static_cast<TempUnit>(
        get_int("temp_unit", static_cast<int>(p.temp_unit), 0, 1));
    p.default_map_coloring = static_cast<MapColoring>(get_int(
        "default_map_coloring", static_cast<int>(p.default_map_coloring), 0, 2));
    p.neutral_band_s = get_float("neutral_band_s", p.neutral_band_s);
    p.show_section_numbers = get_bool("show_section_numbers", p.show_section_numbers);
    p.autosave_runs = get_bool("autosave_runs", p.autosave_runs);
    p.keep_telemetry = get_int("keep_telemetry", p.keep_telemetry, 0, kKeepTelemetryCount - 1);
    p.telemetry_in_exports = get_bool("telemetry_in_exports", p.telemetry_in_exports);
}

// Settings > "Keep telemetry for" index -> run count (0 = keep all).
int KeepTelemetryRuns(int index) {
    static const int kRuns[] = {10, 50, 200, 0};
    return kRuns[std::clamp(index, 0, kKeepTelemetryCount - 1)];
}

// Set once the default data below has been added, so it is only added once per
// database (runs the user deletes later don't come back).
constexpr const char* kDefaultDataKey = "default_data_version";
// 1: Demo Circuit + sample history. 2: real OpenF1 tracks replace it.
constexpr int kDefaultDataVersion = 2;

json ReadDefaultFile(const std::string& base_directory, const char* name) {
    std::string text;
    if (!storage::ReadTextFile(
            base_directory + "assets/database/" + name, &text, nullptr)) {
        return json();
    }
    const json data = json::parse(text, nullptr, false);
    return data.is_object() ? data : json();
}

// The built-in tracks, generated from real OpenF1 laps
// (database/tools/generate_openf1_tracks.py). The first is the default track.
const char* const kBuiltInTracks[] = {"monza.json", "monaco.json", "silverstone.json"};

// Sample runs seeded on the built-in tracks: which saved car, and the date.
struct SeedRunSpec {
    const char* track;
    const char* car;
    const char* date;
};
const SeedRunSpec kSeedRuns[] = {
    {"Monza", "Baseline", "2026-11-03"},
    {"Monza", "Low Drag Monza Setup", "2026-11-05"},
    {"Monaco", "Baseline", "2026-11-10"},
    {"Monaco", "Soft Sprint Trial", "2026-11-14"},
    {"Silverstone", "Baseline", "2026-11-17"},
    {"Silverstone", "Soft Sprint Trial", "2026-11-21"},
};

// Version 1 seeded a hand-made "Demo Circuit" with sample runs. The real
// tracks replace it: drop its sample runs, and the track if nothing else uses it.
void RemoveDemoCircuit(apex::db::Database& db) {
    const std::string demo = "Demo Circuit";
    if (!db.LoadCourse(demo)) {
        return;
    }
    apex::db::RunFilter filter;
    filter.course_name = demo;
    bool kept_runs = false;
    for (const apex::db::RunRow& row : db.ListRuns(filter)) {
        const auto full = db.LoadRun(row.run_id);
        if (full && storage::IsSampleEngine(full->value("engine_version", std::string()))) {
            db.DeleteRun(row.run_id);
        } else {
            kept_runs = true;
        }
    }
    if (!kept_runs) {
        db.DeleteCourse(demo);
    }
}

// Demo data for a database: tyre catalog, the sample cars, the built-in
// tracks and a few sample runs on each, labelled as sample data.
void SeedDefaultData(apex::db::Database& db, const std::string& base_directory) {
    int version = 0;
    if (auto seeded = db.GetSetting(kDefaultDataKey); seeded && seeded->is_number()) {
        version = seeded->get<int>();
    }
    if (version >= kDefaultDataVersion) {
        return;
    }
    db.Transaction([&] {
        RemoveDemoCircuit(db);
        const json catalog = ReadDefaultFile(base_directory, "tire_catalog.json");
        if (catalog.is_object()) {
            db.SaveTireCatalog(catalog);
        }
        auto save_car = [&](const json& car) {
            if (car.is_object() && car.contains("name") && !db.LoadCar(car["name"])) {
                db.SaveCar(car);
            }
        };
        save_car(ReadDefaultFile(base_directory, "sample_vehicle.json"));
        const json cars = ReadDefaultFile(base_directory, "sample_cars.json");
        for (const json& car : cars.value("cars", json::array())) {
            save_car(car);
        }
        for (const char* file : kBuiltInTracks) {
            const json course = ReadDefaultFile(base_directory, (std::string("tracks/") + file).c_str());
            if (course.is_object() && course.contains("name")) {
                db.SaveCourse(course, /*is_template=*/true);
            }
        }

        // Sample runs from the physics engine (the sample model if it can't
        // run one); each is compared with the run before it on the same track.
        std::map<std::string, RunResult> previous;
        for (const SeedRunSpec& spec : kSeedRuns) {
            auto course = db.LoadCourse(spec.track);
            auto car = db.LoadCar(spec.car);
            if (!course || !car) {
                continue;
            }
            const Track track = storage::TrackFromJson(*course);
            const Vehicle vehicle = storage::VehicleFromJson(*car);
            RunResult run;
            if (MakePhysicsRun(track, vehicle, Weather{}, SurfaceSettings{}, SimulationSettings{},
                               PhysicsDataDir(base_directory), &run, nullptr)) {
                run.engine_version = kPhysicsEngineVersion;
            } else if (MakeModelRun(track, vehicle, Weather{}, &run, nullptr)) {
                run.engine_version = storage::kSampleEngineVersion;
            } else {
                continue;
            }
            auto prev = previous.find(spec.track);
            if (prev != previous.end()) {
                const RunResult& ref = prev->second;
                run.lap_delta_s = run.lap_time_s - ref.lap_time_s;
                for (int s = 0; s < 3; ++s) {
                    run.sector_deltas_s[s] = run.sector_times_s[s] - ref.sector_times_s[s];
                }
                for (size_t i = 0; i < run.sections.size() && i < ref.sections.size(); ++i) {
                    run.sections[i].delta_s = run.sections[i].time_s - ref.sections[i].time_s;
                }
                run.telemetry.reference_speed_kmh = ref.telemetry.speed_kmh;
            }
            json saved = storage::RunToJson(run, /*include_telemetry=*/true);
            saved["date"] = spec.date;
            db.SaveRun(saved, *car);
            previous[spec.track] = run;
        }
        db.SetSetting(kDefaultDataKey, kDefaultDataVersion);
    });
}

// The reference run the Settings "Reference lap" option asks for, from history.
// Sets the run's deltas against the track's real pole lap. False if the
// track has no reference lap (hand-made tracks).
bool CompareWithPole(const Track& track, RunResult& r) {
    const ReferenceLap& ref = track.reference;
    if (!ref.Valid(track.segments.size()) || r.sections.size() != ref.section_times_s.size()) {
        return false;
    }
    r.reference_is_pole = true;
    r.lap_delta_s = r.lap_time_s - ref.lap_time_s;
    for (int i = 0; i < 3; ++i) {
        r.sector_deltas_s[i] = r.sector_times_s[i] - ref.sector_times_s[i];
    }
    for (size_t i = 0; i < r.sections.size(); ++i) {
        r.sections[i].delta_s = r.sections[i].time_s - ref.section_times_s[i];
    }
    // Pole lap speed on the run's telemetry spacing, for the grey trace.
    const auto& t = ref.telemetry;
    std::vector<float>& out = r.telemetry.reference_speed_kmh;
    out.assign(r.telemetry.speed_kmh.size(), 0.0F);
    size_t k = 0;
    for (size_t i = 0; i < out.size(); ++i) {
        const float d = static_cast<float>(i) * r.telemetry.spacing_m;
        while (k + 2 < t.size() && t[k + 1].distance_m < d) {
            ++k;
        }
        const auto& a = t[k];
        const auto& b = t[std::min(k + 1, t.size() - 1)];
        const float span = b.distance_m - a.distance_m;
        const float f = span > 0.0F ? std::clamp((d - a.distance_m) / span, 0.0F, 1.0F) : 0.0F;
        out[i] = a.speed_kmh + (b.speed_kmh - a.speed_kmh) * f;
    }
    return true;
}

const RunSummary* PickReference(const App& app) {
    const RunSummary* best = nullptr;
    for (const RunSummary& r : app.history) {
        if (r.track_name != app.track.name) {
            continue;
        }
        const bool same_car = r.vehicle_name == app.vehicle.name;
        switch (app.prefs.reference_lap) {
            case 2:  // fastest, same car and track
                if (same_car && (!best || r.lap_time_s < best->lap_time_s)) {
                    best = &r;
                }
                break;
            case 3:  // fastest, any car on this track
                if (!best || r.lap_time_s < best->lap_time_s) {
                    best = &r;
                }
                break;
            default:  // previous run, same car and track (pinned: not yet)
                if (same_car) {
                    return &r;  // history is newest first
                }
                break;
        }
    }
    return best;
}

}  // namespace

// ---- Database lifecycle ------------------------------------------------------

bool App::OpenDatabase() {
    db.reset();
    db_error.clear();
    const std::string path = ExpandHome(prefs.database_path);
    std::string error;
    if (!storage::EnsureParentDir(path, &error)) {
        db_error = error;
        return false;
    }
    try {
        db = std::make_unique<apex::db::Database>(
            path, base_directory + "assets/database/schema.sql");
        try {
            SeedDefaultData(*db, base_directory);
        } catch (const std::exception& e) {
            // The database still works without the defaults.
            ShowToast(std::string("Couldn't add the default data: ") + e.what(), 5.0);
        }
    } catch (const std::exception& e) {
        db.reset();
        db_error = e.what();
        return false;
    }
    return true;
}

const Track& App::TrackFor(const std::string& name) {
    if (name.empty() || name == track.name) {
        return track;
    }
    auto it = track_cache.find(name);
    if (it != track_cache.end()) {
        return it->second;
    }
    Track loaded;
    loaded.name = name;
    if (db) {
        try {
            if (auto course = db->LoadCourse(name)) {
                loaded = storage::TrackFromJson(*course);
            }
        } catch (const std::exception&) {
        }
    }
    return track_cache.emplace(name, loaded).first->second;
}

void App::SelectTrack(const std::string& name) {
    if (name == track.name || !db) {
        return;
    }
    try {
        if (auto course = db->LoadCourse(name)) {
            track = storage::TrackFromJson(*course);
            saved_track = track;
            loaded_track_setup_name.clear();
        }
    } catch (const std::exception& e) {
        ShowToast(std::string("Couldn't load the track: ") + e.what(), 5.0);
    }
}

void App::RefreshHistory() {
    track_cache.clear();
    history.clear();
    saved_cars.clear();
    saved_courses.clear();
    saved_track_setups.clear();
    if (!db) {
        return;
    }
    try {
        apex::db::RunFilter filter;
        filter.limit = kMaxHistoryRuns;
        for (const apex::db::RunRow& row : db->ListRuns(filter)) {
            if (auto full = db->LoadRun(row.run_id)) {
                history.push_back(storage::SummaryFromRunJson(*full));
            }
        }
        saved_cars = db->ListCars();
        saved_courses = db->ListCourses();
        saved_track_setups = db->ListTrackSetups();
    } catch (const std::exception& e) {
        ShowToast(std::string("Couldn't read the database: ") + e.what(), 5.0);
    }
}

json App::CurrentCarJson() const {
    return storage::VehicleToJson(vehicle, kRegulations[prefs.regulation]);
}

json App::CurrentTrackSetupJson(const std::string& name) const {
    return storage::TrackSetupToJson(name, track, weather, surface, sim);
}

// Saves the current track, or confirms the saved copy matches it (built-in
// tracks are read-only, and segments that runs use can't be removed).
bool App::EnsureTrackSaved(std::string* error) {
    try {
        db->SaveCourse(storage::TrackToJson(track));
        return true;
    } catch (const std::exception& e) {
        if (auto saved = db->LoadCourse(track.name)) {
            if (storage::SameSegments(storage::TrackFromJson(*saved), track)) {
                return true;
            }
        }
        *error = e.what();
        return false;
    }
}

// ---- Runs ----------------------------------------------------------------------

void App::RunSimulation() {
    // Runs come from the physics engine (sim_bridge.h). If it can't run this
    // lap, the sample model (the track's real reference lap adjusted for this
    // car, labelled as sample data) stands in and the reason is shown.
    RunResult next;
    std::string why_not;
    if (MakePhysicsRun(track, vehicle, weather, surface, sim, PhysicsDataDir(base_directory), &next,
                       &why_not)) {
        next.engine_version = kPhysicsEngineVersion;
    } else {
        std::string sample_why_not;
        if (!MakeModelRun(track, vehicle, weather, &next, &sample_why_not)) {
            ShowToast(why_not + " " + sample_why_not, 5.0);
            return;
        }
        ShowToast(why_not + " Showing sample data instead.", 5.0);
        next.engine_version = storage::kSampleEngineVersion;
    }
    next.saved = false;
    next.run_id = 0;

    // Deltas against the reference run from Settings, if there is one.
    next.reference_run_id = 0;
    next.lap_delta_s = 0.0F;
    for (float& d : next.sector_deltas_s) {
        d = 0.0F;
    }
    for (SectionResult& s : next.sections) {
        s.delta_s = 0.0F;
    }
    next.telemetry.reference_speed_kmh = next.telemetry.speed_kmh;
    next.reference_is_pole = false;
    if (prefs.reference_lap == 0) {
        CompareWithPole(TrackFor(next.track_name), next);
        // The latest run on this track stays the Compare shortcut.
        for (const RunSummary& r : history) {
            if (r.track_name == next.track_name) {
                next.reference_run_id = r.run_id;
                break;
            }
        }
    } else if (const RunSummary* ref = PickReference(*this)) {
        next.reference_run_id = ref->run_id;
        next.lap_delta_s = next.lap_time_s - ref->lap_time_s;
        for (int i = 0; i < 3; ++i) {
            next.sector_deltas_s[i] = next.sector_times_s[i] - ref->sector_times_s[i];
        }
        for (size_t i = 0; i < next.sections.size(); ++i) {
            if (i < ref->section_times_s.size()) {
                next.sections[i].delta_s =
                    next.sections[i].time_s - ref->section_times_s[i];
            }
        }
        if (ref->speed_kmh.size() == next.telemetry.speed_kmh.size()) {
            next.telemetry.reference_speed_kmh = ref->speed_kmh;
        }
    }

    run = next;
    run.track_setup_name = loaded_track_setup_name;
    run_car = CurrentCarJson();
    GoTo(Screen::Results);

    if (db && prefs.autosave_runs) {
        if (SaveCurrentRun()) {
            ShowToast(
                "Run #" + std::to_string(run.run_id) +
                    " autosaved. Use Save run to name and highlight it.",
                4.5);
        }
    } else if (!db) {
        ShowToast("No database is open, so this run isn't saved.", 4.0);
    } else {
        ShowToast("Run ready. Autosave is off — use Save run to keep it.", 4.0);
    }
}

bool App::SaveCurrentRun() {
    if (!db) {
        ShowToast("No database is open. Check Settings > Data & storage.", 4.0);
        return false;
    }
    if (run.saved) {
        return true;
    }
    if (run.sections.empty() && run.lap_time_s <= 0.0F) {
        ShowToast("Nothing to save yet. Run a simulation first.", 4.0);
        return false;
    }
    if (run_car.is_null()) {
        run_car = CurrentCarJson();
    }
    std::string error;
    if (run.track_name == track.name && !EnsureTrackSaved(&error)) {
        ShowToast(error, 5.0);
        Log(*this, "Run not saved: " + error, false);
        return false;
    }
    try {
        // Do not upsert the car into the library here. Runs always keep a
        // car_setup_snapshot; car_id is only set if that name already exists
        // (e.g. the user used Save Vehicle / Load Vehicle).
        json payload = storage::RunToJson(run, /*include_telemetry=*/true);
        payload["is_user_saved"] = false;
        payload["display_name"] = nullptr;
        if (run.track_setup_name.empty()) {
            payload["track_setup_name"] = nullptr;
        } else {
            payload["track_setup_name"] = run.track_setup_name;
        }
        run.run_id = static_cast<int>(db->SaveRun(payload, run_car));
        run.saved = true;
        run.user_saved = false;
        if (const int keep = KeepTelemetryRuns(prefs.keep_telemetry); keep > 0) {
            db->TrimTelemetry(keep);
        }
    } catch (const std::exception& e) {
        ShowToast(std::string("Couldn't save the run: ") + e.what(), 5.0);
        Log(*this, std::string("Run not saved: ") + e.what(), false);
        return false;
    }
    Log(*this, "Autosaved run #" + std::to_string(run.run_id) + ".", true);
    RefreshHistory();
    return true;
}

void App::OpenRun(int run_id) {
    if (!db) {
        return;
    }
    try {
        auto full = db->LoadRun(run_id);
        if (!full) {
            ShowToast("Run #" + std::to_string(run_id) + " isn't in the database.");
            return;
        }
        RunResult loaded = storage::RunFromJson(*full);
        loaded.saved = true;
        loaded.user_saved = full->value("is_user_saved", false);
        loaded.display_name = full->value("display_name", std::string());
        loaded.track_setup_name = full->value("track_setup_name", std::string());
        // Reference: the run's stored deltas don't name one; use the run just
        // before it on the same track for the Compare shortcut.
        loaded.reference_run_id = 0;
        bool past = false;
        for (const RunSummary& r : history) {
            if (r.run_id == run_id) {
                past = true;
            } else if (past && r.track_name == loaded.track_name) {
                loaded.reference_run_id = r.run_id;
                break;
            }
        }
        if (loaded.telemetry.reference_speed_kmh.size() !=
            loaded.telemetry.speed_kmh.size()) {
            loaded.telemetry.reference_speed_kmh = loaded.telemetry.speed_kmh;
        }
        // Saved deltas are against whatever was the reference then; with the
        // pole lap as reference, recompute them against it.
        if (prefs.reference_lap == 0) {
            CompareWithPole(TrackFor(loaded.track_name), loaded);
        }
        run = loaded;
        run_car = full->value("car_snapshot", json());
        GoTo(Screen::Results);
    } catch (const std::exception& e) {
        ShowToast(std::string("Couldn't open the run: ") + e.what(), 5.0);
    }
}

bool App::DeleteRun(int run_id) {
    if (!db) {
        return false;
    }
    try {
        if (!db->DeleteRun(run_id)) {
            return false;
        }
    } catch (const std::exception& e) {
        ShowToast(std::string("Couldn't delete the run: ") + e.what(), 5.0);
        return false;
    }
    if (run.saved && run.run_id == run_id) {
        run.saved = false;
    }
    Log(*this, "Deleted run #" + std::to_string(run_id) + ".", true);
    ShowToast("Run #" + std::to_string(run_id) + " deleted.");
    RefreshHistory();
    return true;
}

// ---- Cars and tracks -------------------------------------------------------------

void App::BeginSaveVehicle() {
    if (!db) {
        ShowToast("No database is open. Check Settings > Data & storage.", 4.0);
        return;
    }
    save_prompt = SavePromptKind::Vehicle;
    save_prompt_hint = "Saved under a unique name in the vehicle library.";
    const std::string suggested = storage::UniqueName(vehicle.name.empty() ? "New Vehicle" : vehicle.name,
                                                      [&](const std::string& n) {
                                                          return n != vehicle.name && db->CarNameTaken(n);
                                                      });
    std::snprintf(save_name_buf, sizeof(save_name_buf), "%s", suggested.c_str());
}

void App::BeginSaveTrackSetup() {
    if (!db) {
        ShowToast("No database is open. Check Settings > Data & storage.", 4.0);
        return;
    }
    save_prompt = SavePromptKind::TrackSetup;
    save_prompt_hint = "Saves circuit, weather, surface, and simulation as one preset.";
    std::string base = loaded_track_setup_name;
    if (base.empty()) {
        base = track.name.empty() ? "New Track Setup" : (track.name + " setup");
    }
    const std::string suggested = storage::UniqueName(base, [&](const std::string& n) {
        return n != loaded_track_setup_name && db->TrackSetupNameTaken(n);
    });
    std::snprintf(save_name_buf, sizeof(save_name_buf), "%s", suggested.c_str());
}

void App::BeginSaveRun() {
    if (!db) {
        ShowToast("No database is open. Check Settings > Data & storage.", 4.0);
        return;
    }
    if (run.sections.empty() && run.lap_time_s <= 0.0F) {
        ShowToast("Nothing to save yet. Run a simulation first.", 4.0);
        return;
    }
    save_prompt = SavePromptKind::Run;
    save_prompt_offer_vehicle = !db->CarNameTaken(vehicle.name);
    save_prompt_offer_track = run.track_setup_name.empty();
    if (save_prompt_offer_vehicle || save_prompt_offer_track) {
        save_prompt_hint =
            "Saving vehicle and track configurations is optional. The run will still be "
            "displayed under run history, but the names of the vehicle and track will be empty.";
    } else {
        save_prompt_hint = "Names this run and highlights it in Run history.";
    }
    const std::string base =
        run.display_name.empty() ? "New Run" : run.display_name;
    const int except_id = run.saved ? run.run_id : 0;
    const std::string suggested = storage::UniqueName(base, [&](const std::string& n) {
        return db->RunDisplayNameTaken(n, except_id);
    });
    std::snprintf(save_name_buf, sizeof(save_name_buf), "%s", suggested.c_str());
    save_vehicle_name_buf[0] = '\0';
    save_track_name_buf[0] = '\0';
}

void App::BeginRenameVehicle(const std::string& current_name) {
    if (!db) {
        ShowToast("No database is open. Check Settings > Data & storage.", 4.0);
        return;
    }
    if (current_name.empty()) {
        return;
    }
    save_prompt = SavePromptKind::RenameVehicle;
    rename_from_name = current_name;
    save_prompt_hint = "Renames this vehicle in the library. Runs keep their original car snapshot.";
    std::snprintf(save_name_buf, sizeof(save_name_buf), "%s", current_name.c_str());
}

void App::BeginRenameTrackSetup(const std::string& current_name) {
    if (!db) {
        ShowToast("No database is open. Check Settings > Data & storage.", 4.0);
        return;
    }
    if (current_name.empty()) {
        return;
    }
    save_prompt = SavePromptKind::RenameTrackSetup;
    rename_from_name = current_name;
    save_prompt_hint = "Renames this track setup. Matching run history labels are updated too.";
    std::snprintf(save_name_buf, sizeof(save_name_buf), "%s", current_name.c_str());
}

void App::CancelSavePrompt() {
    save_prompt = SavePromptKind::None;
    save_prompt_hint.clear();
    save_prompt_offer_vehicle = false;
    save_prompt_offer_track = false;
    rename_from_name.clear();
    save_vehicle_name_buf[0] = '\0';
    save_track_name_buf[0] = '\0';
}

namespace {

std::string TrimName(std::string name) {
    while (!name.empty() && (name.back() == ' ' || name.back() == '\t')) {
        name.pop_back();
    }
    size_t start = 0;
    while (start < name.size() && (name[start] == ' ' || name[start] == '\t')) {
        ++start;
    }
    return name.substr(start);
}

}  // namespace

bool App::ConfirmSavePrompt() {
    if (save_prompt == SavePromptKind::None || !db) {
        CancelSavePrompt();
        return false;
    }
    std::string name = TrimName(save_name_buf);
    if (name.empty()) {
        ShowToast("Enter a name to save.", 3.0);
        return false;
    }

    const SavePromptKind kind = save_prompt;
    try {
        if (kind == SavePromptKind::Vehicle) {
            const std::string unique = storage::UniqueName(name, [&](const std::string& n) {
                return n != vehicle.name && db->CarNameTaken(n);
            });
            vehicle.name = unique;
            json car = CurrentCarJson();
            db->SaveCar(car);
            saved_vehicle = vehicle;
            RefreshHistory();
            CancelSavePrompt();
            if (unique != name) {
                ShowToast("\"" + name + "\" was taken — saved as \"" + unique + "\".", 4.0);
            } else {
                ShowToast("Saved vehicle \"" + unique + "\".");
            }
            Log(*this, "Saved vehicle \"" + unique + "\".", true);
            return true;
        }

        if (kind == SavePromptKind::RenameVehicle) {
            const std::string from = rename_from_name;
            const std::string unique = storage::UniqueName(name, [&](const std::string& n) {
                return n != from && db->CarNameTaken(n);
            });
            db->RenameCar(from, unique);
            if (vehicle.name == from) {
                vehicle.name = unique;
                saved_vehicle = vehicle;
            }
            RefreshHistory();
            CancelSavePrompt();
            if (unique != name) {
                ShowToast("\"" + name + "\" was taken — renamed to \"" + unique + "\".", 4.0);
            } else {
                ShowToast("Renamed vehicle to \"" + unique + "\".");
            }
            Log(*this, "Renamed vehicle \"" + from + "\" → \"" + unique + "\".", true);
            return true;
        }

        if (kind == SavePromptKind::RenameTrackSetup) {
            const std::string from = rename_from_name;
            const std::string unique = storage::UniqueName(name, [&](const std::string& n) {
                return n != from && db->TrackSetupNameTaken(n);
            });
            db->RenameTrackSetup(from, unique);
            if (loaded_track_setup_name == from) {
                loaded_track_setup_name = unique;
            }
            if (run.track_setup_name == from) {
                run.track_setup_name = unique;
            }
            RefreshHistory();
            CancelSavePrompt();
            if (unique != name) {
                ShowToast("\"" + name + "\" was taken — renamed to \"" + unique + "\".", 4.0);
            } else {
                ShowToast("Renamed track setup to \"" + unique + "\".");
            }
            Log(*this, "Renamed track setup \"" + from + "\" → \"" + unique + "\".", true);
            return true;
        }

        if (kind == SavePromptKind::TrackSetup) {
            std::string course_error;
            if (!EnsureTrackSaved(&course_error)) {
                ShowToast(course_error, 5.0);
                return false;
            }
            const std::string unique = storage::UniqueName(name, [&](const std::string& n) {
                return n != loaded_track_setup_name && db->TrackSetupNameTaken(n);
            });
            json payload = CurrentTrackSetupJson(unique);
            if (loaded_track_setup_name == unique && db->TrackSetupNameTaken(unique)) {
                db->UpdateTrackSetup(unique, payload);
            } else {
                db->SaveTrackSetup(payload);
            }
            loaded_track_setup_name = unique;
            saved_track = track;
            saved_weather = weather;
            saved_surface = surface;
            saved_sim = sim;
            RefreshHistory();
            CancelSavePrompt();
            if (unique != name) {
                ShowToast("\"" + name + "\" was taken — saved as \"" + unique + "\".", 4.0);
            } else {
                ShowToast("Saved track setup \"" + unique + "\".");
            }
            Log(*this, "Saved track setup \"" + unique + "\".", true);
            return true;
        }

        if (kind == SavePromptKind::Run) {
            const std::string vehicle_name = TrimName(save_vehicle_name_buf);
            const std::string track_name = TrimName(save_track_name_buf);
            if (save_prompt_offer_vehicle && !vehicle_name.empty()) {
                const std::string unique_car = storage::UniqueName(vehicle_name, [&](const std::string& n) {
                    return db->CarNameTaken(n);
                });
                vehicle.name = unique_car;
                run_car = CurrentCarJson();
                db->SaveCar(run_car);
                saved_vehicle = vehicle;
                run.vehicle_name = unique_car;
            }
            if (save_prompt_offer_track && !track_name.empty()) {
                std::string course_error;
                if (!EnsureTrackSaved(&course_error)) {
                    ShowToast(course_error, 5.0);
                    return false;
                }
                const std::string unique_track = storage::UniqueName(track_name, [&](const std::string& n) {
                    return db->TrackSetupNameTaken(n);
                });
                json payload = CurrentTrackSetupJson(unique_track);
                db->SaveTrackSetup(payload);
                loaded_track_setup_name = unique_track;
                run.track_setup_name = unique_track;
                saved_track = track;
                saved_weather = weather;
                saved_surface = surface;
                saved_sim = sim;
            }

            const int except_id = run.saved ? run.run_id : 0;
            const std::string unique = storage::UniqueName(name, [&](const std::string& n) {
                return db->RunDisplayNameTaken(n, except_id);
            });
            if (!run.saved) {
                if (!SaveCurrentRun()) {
                    return false;
                }
            }
            if (!db->MarkRunUserSaved(run.run_id, unique)) {
                ShowToast("Couldn't mark the run as saved.", 4.0);
                return false;
            }
            if (save_prompt_offer_vehicle && !vehicle_name.empty()) {
                db->AttachRunCar(run.run_id, run_car.is_null() ? CurrentCarJson() : run_car);
            }
            if (save_prompt_offer_track && !run.track_setup_name.empty()) {
                db->SetRunTrackSetupName(run.run_id, run.track_setup_name);
            }
            run.display_name = unique;
            run.user_saved = true;
            run.saved = true;
            RefreshHistory();
            CancelSavePrompt();
            if (unique != name) {
                ShowToast("\"" + name + "\" was taken — saved as \"" + unique + "\".", 4.0);
            } else {
                ShowToast("Saved run \"" + unique + "\" (#" + std::to_string(run.run_id) + ").");
            }
            Log(*this, "Named run #" + std::to_string(run.run_id) + " \"" + unique + "\".", true);
            return true;
        }
    } catch (const std::exception& e) {
        ShowToast(std::string("Couldn't save: ") + e.what(), 5.0);
        return false;
    }
    CancelSavePrompt();
    return false;
}

void App::DrawSaveNamePrompt() {
    if (save_prompt == SavePromptKind::None) {
        return;
    }
    const char* title = "Save";
    if (save_prompt == SavePromptKind::Vehicle) {
        title = "Save vehicle";
    } else if (save_prompt == SavePromptKind::TrackSetup) {
        title = "Save track setup";
    } else if (save_prompt == SavePromptKind::Run) {
        title = "Save run";
    } else if (save_prompt == SavePromptKind::RenameVehicle) {
        title = "Rename vehicle";
    } else if (save_prompt == SavePromptKind::RenameTrackSetup) {
        title = "Rename track setup";
    }

    char modal_id[96];
    std::snprintf(modal_id, sizeof(modal_id), "%s###save_name_prompt", title);
    if (!ImGui::IsPopupOpen(modal_id)) {
        ImGui::OpenPopup(modal_id);
    }
    ImGui::PushStyleColor(ImGuiCol_PopupBg, theme::setup::kPanel);
    ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, IM_COL32(0, 0, 0, 160));
    ImGui::PushStyleColor(ImGuiCol_TitleBg, theme::ToVec4(theme::kRed));
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive, theme::ToVec4(theme::kRed));
    ImGui::PushStyleColor(ImGuiCol_TitleBgCollapsed, theme::ToVec4(theme::kRed));
    ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, theme::ToVec4(theme::Hex(0xE10600, 140)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24.0F, 20.0F));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 12.0F);
    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5F, 0.5F));
    const float modal_w =
        (save_prompt == SavePromptKind::Run &&
         (save_prompt_offer_vehicle || save_prompt_offer_track))
            ? 520.0F
            : 420.0F;
    ImGui::SetNextWindowSize(ImVec2(modal_w, 0.0F), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal(
            modal_id,
            nullptr,
            ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove)) {
        if (!save_prompt_hint.empty()) {
            ui::TextWrapped(
                theme::Face::PlexRegular, 12.0F, theme::Hex(0x737A84), save_prompt_hint.c_str());
            ui::Space(12.0F);
        }

        auto name_field = [](const char* label, char* buf, size_t buf_size, bool* enter_out) {
            ui::Text(theme::Face::PlexSemiBold, 11.0F, theme::Hex(0x9A9AA3), label);
            ui::Space(6.0F);
            ImGui::PushItemWidth(-1.0F);
            ImGui::PushFont(theme::Font(theme::Face::PlexSemiBold, 14.0F));
            const bool enter = ImGui::InputText(
                "##field",
                buf,
                buf_size,
                ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
            ImGui::PopFont();
            ImGui::PopItemWidth();
            if (enter_out && enter) {
                *enter_out = true;
            }
        };

        bool enter = false;
        if (save_prompt == SavePromptKind::Run) {
            ImGui::PushID("run");
            if (ImGui::IsWindowAppearing()) {
                ImGui::SetKeyboardFocusHere();
            }
            name_field("RUN NAME", save_name_buf, sizeof(save_name_buf), &enter);
            ImGui::PopID();
            if (save_prompt_offer_vehicle) {
                ui::Space(12.0F);
                ImGui::PushID("vehicle");
                name_field(
                    "VEHICLE NAME (OPTIONAL)",
                    save_vehicle_name_buf,
                    sizeof(save_vehicle_name_buf),
                    nullptr);
                ImGui::PopID();
            }
            if (save_prompt_offer_track) {
                ui::Space(12.0F);
                ImGui::PushID("track");
                name_field(
                    "TRACK SETUP NAME (OPTIONAL)",
                    save_track_name_buf,
                    sizeof(save_track_name_buf),
                    nullptr);
                ImGui::PopID();
            }
        } else {
            if (ImGui::IsWindowAppearing()) {
                ImGui::SetKeyboardFocusHere();
            }
            name_field("NAME", save_name_buf, sizeof(save_name_buf), &enter);
        }
        ui::Space(16.0F);
        const char* ok_label =
            (save_prompt == SavePromptKind::RenameVehicle ||
             save_prompt == SavePromptKind::RenameTrackSetup)
                ? "Rename"
                : "Save";
        constexpr float kBtnFont = 13.0F;
        constexpr float kBtnPadX = 12.0F;
        constexpr float kBtnPadY = 8.0F;
        const float ok_w =
            ui::TextSize(theme::Face::PlexSemiBold, kBtnFont, ok_label).x + kBtnPadX * 2.0F;
        const float row_y = ImGui::GetCursorPosY();
        if (ui::Button("##save_cancel", "Cancel", ui::ButtonKind::Outline, kBtnFont, kBtnPadX, kBtnPadY)) {
            CancelSavePrompt();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SetCursorPos(ImVec2(ImGui::GetWindowContentRegionMax().x - ok_w, row_y));
        if (ui::Button("##save_ok", ok_label, ui::ButtonKind::Primary, kBtnFont, kBtnPadX, kBtnPadY) ||
            enter) {
            if (ConfirmSavePrompt()) {
                ImGui::CloseCurrentPopup();
            }
        }
        if (save_prompt == SavePromptKind::None) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(6);
}

void App::LoadSavedCar(const std::string& name) {
    if (!db) {
        return;
    }
    if (auto car = db->LoadCar(name)) {
        vehicle = storage::VehicleFromJson(*car);
        saved_vehicle = vehicle;
        ShowToast("Loaded car \"" + name + "\".");
    }
}

void App::LoadSavedTrack(const std::string& name) {
    if (!db) {
        return;
    }
    if (auto course = db->LoadCourse(name)) {
        track = storage::TrackFromJson(*course);
        saved_track = track;
        loaded_track_setup_name.clear();
        ShowToast("Loaded circuit \"" + name + "\".");
    }
}

void App::LoadTrackSetup(const std::string& name) {
    if (!db) {
        return;
    }
    try {
        auto setup = db->LoadTrackSetup(name);
        if (!setup) {
            ShowToast("Track setup \"" + name + "\" isn't in the database.");
            return;
        }
        const std::string course_name = setup->value("course", setup->value("track", std::string()));
        auto course = db->LoadCourse(course_name);
        if (!course) {
            ShowToast("Circuit \"" + course_name + "\" for this setup is missing.", 5.0);
            return;
        }
        track = storage::TrackFromJson(*course);
        weather = storage::WeatherFromJson(setup->value("weather", json::object()));
        surface = storage::SurfaceFromJson(setup->value("surface", json::object()));
        sim = storage::SimulationFromJson(setup->value("simulation", json::object()));
        saved_track = track;
        saved_weather = weather;
        saved_surface = surface;
        saved_sim = sim;
        loaded_track_setup_name = name;
        ShowToast("Loaded track setup \"" + name + "\".");
    } catch (const std::exception& e) {
        ShowToast(std::string("Couldn't load track setup: ") + e.what(), 5.0);
    }
}

bool App::DeleteSavedCar(const std::string& name) {
    if (!db) {
        ShowToast("No database is open. Check Settings > Data & storage.", 4.0);
        return false;
    }
    if (name.empty()) {
        return false;
    }
    try {
        if (!db->DeleteCar(name)) {
            ShowToast("Couldn't delete vehicle \"" + name + "\".", 4.0);
            return false;
        }
    } catch (const std::exception& e) {
        ShowToast(std::string("Couldn't delete vehicle: ") + e.what(), 5.0);
        return false;
    }
    if (vehicle.name == name) {
        vehicle.name.clear();
        saved_vehicle = vehicle;
    }
    if (pending_delete_car == name) {
        pending_delete_car.clear();
    }
    RefreshHistory();
    ShowToast("Deleted vehicle \"" + name + "\".");
    Log(*this, "Deleted vehicle \"" + name + "\".", true);
    return true;
}

bool App::DeleteSavedTrackSetup(const std::string& name) {
    if (!db) {
        ShowToast("No database is open. Check Settings > Data & storage.", 4.0);
        return false;
    }
    if (name.empty()) {
        return false;
    }
    try {
        if (!db->DeleteTrackSetup(name)) {
            ShowToast("Couldn't delete track setup \"" + name + "\".", 4.0);
            return false;
        }
    } catch (const std::exception& e) {
        ShowToast(std::string("Couldn't delete track setup: ") + e.what(), 5.0);
        return false;
    }
    if (loaded_track_setup_name == name) {
        loaded_track_setup_name.clear();
    }
    if (pending_delete_track_setup == name) {
        pending_delete_track_setup.clear();
    }
    RefreshHistory();
    ShowToast("Deleted track setup \"" + name + "\".");
    Log(*this, "Deleted track setup \"" + name + "\".", true);
    return true;
}

// ---- Export ----------------------------------------------------------------------

std::string App::ExportFolder() const {
    const std::filesystem::path db_path =
        std::filesystem::u8path(ExpandHome(prefs.database_path));
    return (db_path.parent_path() / "exports").u8string() + "/";
}

namespace {

void WriteExport(App& app, const std::string& name, const json& data) {
    const std::string path = app.ExportFolder() + name;
    std::string error;
    if (storage::WriteTextFile(path, data.dump(2) + "\n", &error)) {
        app.ShowToast("Exported " + name + " to " + app.ExportFolder(), 4.0);
        Log(app, "Exported " + name + ".", true);
    } else {
        app.ShowToast(error, 5.0);
        Log(app, "Export of " + name + " failed: " + error, false);
    }
}

}  // namespace

void App::ExportRunJson() {
    json data;
    if (db && run.saved) {
        try {
            if (auto full = db->LoadRun(run.run_id)) {
                data = *full;
            }
        } catch (const std::exception&) {
        }
    }
    if (data.is_null()) {
        data = storage::RunToJson(run, true);
        if (!run_car.is_null()) {
            data["car_snapshot"] = run_car;
        }
    }
    data["sample_data"] = run.sample_data;
    if (!prefs.telemetry_in_exports) {
        data["telemetry"] = nullptr;
    }
    char name[64];
    std::snprintf(name, sizeof(name), "run_%d.json", run.run_id);
    WriteExport(*this, name, data);
}

void App::ExportCarJson() {
    WriteExport(*this, FileSlug(vehicle.name) + ".json", CurrentCarJson());
}

void App::ExportTrackJson() {
    WriteExport(*this, FileSlug(track.name) + ".json", storage::TrackToJson(track));
}

// ---- Import ----------------------------------------------------------------------

namespace {

// Saves one run from a file. The car snapshot comes from the file, the saved
// car of that name, or (history files) just the car's name.
void ImportRun(App& app, json r, int* imported) {
    if (!r.contains("track") || !r["track"].is_string()) {
        throw apex::db::Error("a run has no track name");
    }
    const std::string track_name = r["track"].get<std::string>();
    if (!app.db->LoadCourse(track_name)) {
        std::string error;
        if (track_name != app.track.name || !app.EnsureTrackSaved(&error)) {
            throw apex::db::Error(
                "track \"" + track_name + "\" isn't saved. Import the track file first.");
        }
    }
    json car;
    if (r.contains("car_snapshot") && r["car_snapshot"].is_object()) {
        car = r["car_snapshot"];
    } else {
        const std::string car_name = r.value("vehicle", std::string("Unknown car"));
        if (auto saved = app.db->LoadCar(car_name)) {
            car = *saved;
        } else {
            car = {{"schema_version", 1}, {"name", car_name}, {"setup", json::object()}};
        }
    }
    if (!r.contains("weather")) {
        r["weather"] = {{"preset", "Dry"}};
    }
    app.db->SaveRun(r, car);  // new run id; the file's id may already be taken
    ++*imported;
}

}  // namespace

void App::ImportFile(const std::string& path) {
    const std::string file = FileName(path);
    if (!db) {
        ShowToast("No database is open, so " + file + " can't be imported.", 4.0);
        Log(*this, file + ": no database open.", false);
        return;
    }
    std::string text, error;
    if (!storage::ReadTextFile(path, &text, &error)) {
        ShowToast(error, 4.0);
        Log(*this, file + ": " + error, false);
        return;
    }
    const json data = json::parse(text, nullptr, false);
    if (data.is_discarded() || !data.is_object()) {
        ShowToast(file + " isn't a valid JSON object.", 4.0);
        Log(*this, file + ": not valid JSON.", false);
        return;
    }

    std::string result;
    try {
        if (data.contains("segments")) {
            db->SaveCourse(data);
            track = storage::TrackFromJson(data);
            saved_track = track;
            result = "Imported track \"" + track.name + "\" and loaded it.";
        } else if (data.contains("components")) {
            db->SaveCar(data);
            vehicle = storage::VehicleFromJson(data);
            saved_vehicle = vehicle;
            result = "Imported car \"" + vehicle.name + "\" and loaded it.";
        } else if (data.contains("tires")) {
            db->SaveTireCatalog(data);
            result = "Imported the tire catalog.";
        } else if (data.contains("runs") && data["runs"].is_array()) {
            int imported = 0;
            db->Transaction([&] {
                for (const json& r : data["runs"]) {
                    ImportRun(*this, r, &imported);
                }
            });
            result = "Imported " + std::to_string(imported) + " runs.";
        } else if (data.contains("lap_time_s")) {
            int imported = 0;
            ImportRun(*this, data, &imported);
            result = "Imported a run.";
        } else {
            throw apex::db::Error("it isn't a car, track, run or run history file");
        }
    } catch (const std::exception& e) {
        const std::string message = file + ": " + e.what();
        ShowToast("Import failed — " + message, 5.0);
        Log(*this, message, false);
        return;
    }
    RefreshHistory();
    ShowToast(result, 4.0);
    Log(*this, file + ": " + result, true);
}

// ---- Settings --------------------------------------------------------------------

void App::ApplySettings(const Preferences& previous) {
    SaveConfig(prefs);
    if (prefs.database_path != previous.database_path) {
        if (OpenDatabase()) {
            Log(*this, "Opened database " + prefs.database_path + ".", true);
        } else {
            ShowToast("Couldn't open the database: " + db_error, 5.0);
            Log(*this, "Database not opened: " + db_error, false);
        }
        RefreshHistory();
    }
    if (!db) {
        return;
    }
    try {
        db->SetSetting(kPreferencesKey, PreferencesToJson(prefs));
        if (const int keep = KeepTelemetryRuns(prefs.keep_telemetry); keep > 0) {
            db->TrimTelemetry(keep);
        }
    } catch (const std::exception& e) {
        ShowToast(std::string("Settings not saved to the database: ") + e.what(), 5.0);
    }
}

void App::ChooseDatabaseFolder() {
    if (import_event == 0) {
        ShowToast("Couldn't open the folder picker.");
        return;
    }
    SDL_ShowOpenFolderDialog(
        [](void* userdata, const char* const* files, int /*filter*/) {
            if (!files || !files[0]) {
                return;
            }
            SDL_Event event{};
            event.type = *static_cast<Uint32*>(userdata);
            event.user.code = 1;  // database folder (0 = import file)
            event.user.data1 = SDL_strdup(files[0]);
            if (event.user.data1) {
                SDL_PushEvent(&event);
            }
        },
        &import_event,
        window,
        nullptr,
        false);
}

void App::SetDatabaseFolder(const std::string& folder) {
    std::string path = folder;
    if (!path.empty() && path.back() != '/' && path.back() != '\\') {
        path += '/';
    }
    prefs.database_path = path + "apex_labs.db";
    ShowToast("Database location changed. Save changes to switch to it.", 4.0);
}

// Called from App::Init before the rest of startup reads prefs.
// The bundled first built-in track, for when there is no database to load from.
Track BundledDefaultTrack(const std::string& base_directory) {
    const json course = ReadDefaultFile(base_directory, (std::string("tracks/") + kBuiltInTracks[0]).c_str());
    return course.is_object() ? storage::TrackFromJson(course) : Track{};
}

void LoadStoredPreferences(App& app) {
    LoadConfig(app.prefs);
    app.track = BundledDefaultTrack(app.base_directory);
    app.saved_track = app.track;
    if (!app.OpenDatabase()) {
        app.toast = "Couldn't open the database (" + app.db_error +
            "). Runs won't be saved until it's fixed in Settings.";
        app.toast_until = 8.0;
        return;
    }
    try {
        if (auto stored = app.db->GetSetting(kPreferencesKey)) {
            PreferencesFromJson(*stored, app.prefs);
        }
    } catch (const std::exception&) {
    }
    app.RefreshHistory();
    // Start on the latest run's track, else the first built-in track.
    std::string start_track =
        app.history.empty() ? std::string() : app.history.front().track_name;
    if (start_track.empty() || !app.db->LoadCourse(start_track)) {
        start_track.clear();
        for (const apex::db::CourseRow& c : app.saved_courses) {
            if (c.name == "Monza" || start_track.empty()) {
                start_track = c.name;
            }
        }
    }
    if (!start_track.empty()) {
        app.SelectTrack(start_track);
    }
    if (!app.history.empty()) {
        app.OpenRun(app.history.front().run_id);
        app.screen = Screen::Start;
    }
}
