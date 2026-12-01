// App <-> local database: opening the file, saving and loading runs, cars and
// tracks, import / export, and persisting Settings.
#include <algorithm>
#include <cstdio>
#include <filesystem>

#include <SDL3/SDL.h>

#include "app.h"
#include "storage.h"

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
        {"reference_lap", p.reference_lap},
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
    p.reference_lap = get_int("reference_lap", p.reference_lap, 0, kReferenceLapCount - 1);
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

void SeedNewDatabase(apex::db::Database& db, const std::string& base_directory) {
    if (!db.ListCourses().empty()) {
        return;
    }
    db.SaveCourse(storage::TrackToJson(MakeDemoCircuit()), /*is_template=*/true);
    std::string text;
    if (storage::ReadTextFile(
            base_directory + "assets/database/tire_catalog.json", &text, nullptr)) {
        const json catalog = json::parse(text, nullptr, false);
        if (catalog.is_object()) {
            db.SaveTireCatalog(catalog);
        }
    }
}

// The reference run the Settings "Reference lap" option asks for, from history.
const RunSummary* PickReference(const App& app) {
    const RunSummary* best = nullptr;
    for (const RunSummary& r : app.history) {
        if (r.track_name != app.track.name) {
            continue;
        }
        const bool same_car = r.vehicle_name == app.vehicle.name;
        switch (app.prefs.reference_lap) {
            case 1:  // fastest, same car and track
                if (same_car && (!best || r.lap_time_s < best->lap_time_s)) {
                    best = &r;
                }
                break;
            case 2:  // fastest, any car on this track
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
        SeedNewDatabase(*db, base_directory);
    } catch (const std::exception& e) {
        db.reset();
        db_error = e.what();
        return false;
    }
    return true;
}

void App::RefreshHistory() {
    history.clear();
    saved_cars.clear();
    saved_courses.clear();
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
    } catch (const std::exception& e) {
        ShowToast(std::string("Couldn't read the database: ") + e.what(), 5.0);
    }
}

json App::CurrentCarJson() const {
    return storage::VehicleToJson(vehicle, kRegulations[prefs.regulation]);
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
    // Until the physics engine is connected, every run uses the sample lap
    // numbers, labelled as sample data, with the current car, track and weather.
    RunResult next = MakeSampleRun();
    next.sample_data = true;
    next.saved = false;
    next.run_id = 0;
    next.engine_version = storage::kSampleEngineVersion;
    next.vehicle_name = vehicle.name;
    next.track_name = track.name;
    next.weather_preset = WeatherPresetName(weather.preset);
    next.air_c = weather.air_c;
    next.track_c = weather.track_c;

    // Keep only results for segments this track has.
    next.sections.erase(
        std::remove_if(
            next.sections.begin(),
            next.sections.end(),
            [&](const SectionResult& s) {
                return std::none_of(
                    track.segments.begin(),
                    track.segments.end(),
                    [&](const Segment& g) { return g.seq == s.seq; });
            }),
        next.sections.end());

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
    if (const RunSummary* ref = PickReference(*this)) {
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
    run_car = CurrentCarJson();
    GoTo(Screen::Results);

    if (db && prefs.autosave_runs) {
        if (SaveCurrentRun()) {
            ShowToast(
                "Run #" + std::to_string(run.run_id) +
                    " saved. It uses sample lap data until the physics engine is connected.",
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
        ShowToast("Run #" + std::to_string(run.run_id) + " is already saved.");
        return true;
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
        try {
            db->SaveCar(run_car);
        } catch (const apex::db::Error&) {
            // A read-only car can't be updated; the run keeps its own snapshot.
        }
        const json payload = storage::RunToJson(run, /*include_telemetry=*/true);
        run.run_id = static_cast<int>(db->SaveRun(payload, run_car));
        run.saved = true;
        if (const int keep = KeepTelemetryRuns(prefs.keep_telemetry); keep > 0) {
            db->TrimTelemetry(keep);
        }
    } catch (const std::exception& e) {
        ShowToast(std::string("Couldn't save the run: ") + e.what(), 5.0);
        Log(*this, std::string("Run not saved: ") + e.what(), false);
        return false;
    }
    Log(*this, "Saved run #" + std::to_string(run.run_id) + ".", true);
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

void App::SaveSetup() {
    saved_vehicle = vehicle;
    saved_track = track;
    saved_weather = weather;
    saved_surface = surface;
    saved_sim = sim;
    if (!db) {
        ShowToast("Setup kept for this session. No database is open, so it isn't saved to disk.", 4.0);
        return;
    }
    std::string track_error;
    try {
        db->SaveCar(CurrentCarJson());
    } catch (const std::exception& e) {
        ShowToast(std::string("Couldn't save the car: ") + e.what(), 5.0);
        return;
    }
    const bool track_ok = EnsureTrackSaved(&track_error);
    RefreshHistory();
    if (track_ok) {
        ShowToast("Saved \"" + vehicle.name + "\" and \"" + track.name + "\".");
    } else {
        ShowToast("Car saved. Track not saved: " + track_error, 5.0);
    }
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
        ShowToast("Loaded track \"" + name + "\".");
    }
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
void LoadStoredPreferences(App& app) {
    LoadConfig(app.prefs);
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
    if (!app.history.empty()) {
        // Show the latest saved run instead of the built-in sample.
        app.OpenRun(app.history.front().run_id);
        app.screen = Screen::Start;
    }
}
