// Application state and navigation for migrated desktop screens.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "apex_db.h"
#include "run_result.h"
#include "textures.h"
#include "track_preview.h"
#include "track_setup.h"
#include "vehicle.h"
#include "viewport3d.h"

struct SDL_GPUDevice;
struct SDL_GPUCommandBuffer;
struct SDL_GPUSampler;
struct SDL_Window;

enum class Screen {
    Start,
    CarSetup,
    TrackSetup,
    Results,
    Compare,
    RunHistory,
    ImportExport,
    Settings,
    Help,
};

enum class CarPanel {
    Aerodynamics,
    Tires,
    Powertrain,
    Chassis,
    Brakes,
    Count,
};

enum class TrackPanel {
    Circuit,
    Weather,
    Surface,
    Simulation,
    Count,
};

enum class MapColoring { DeltaVsReference, Speed, ThrottleBrake };
enum class TraceChannel { Speed, Throttle, Brake, TireTemp };
enum class SpeedUnit { Kmh, Mph, Ms };
enum class TempUnit { C, F };

// Name dialog for Save vehicle / track setup / run.
enum class SavePromptKind {
    None,
    Vehicle,
    TrackSetup,
    Run,
    RenameVehicle,
    RenameTrackSetup,
};

// App-wide defaults from Settings. Live edits go into App::prefs; Save copies
// them to App::saved_prefs.
struct Preferences {
    int regulation = 0;  // index into kRegulations
    int time_step = 1;   // 0 = 1 ms, 1 = 5 ms, 2 = 10 ms
    float telemetry_spacing_m = 5.0F;
    bool default_wet = false;
    float default_air_c = 24.0F;
    float default_track_c = 38.0F;
    int reference_lap = 0;  // index into kReferenceLaps; 0 = real pole lap
    SpeedUnit speed_unit = SpeedUnit::Kmh;
    TempUnit temp_unit = TempUnit::C;
    MapColoring default_map_coloring = MapColoring::DeltaVsReference;
    float neutral_band_s = 0.05F;
    bool show_section_numbers = true;
    std::string database_path = "~/Documents/ApexLabs/apex_labs.db";
    bool autosave_runs = true;
    int keep_telemetry = 1;  // index into kKeepTelemetry
    bool telemetry_in_exports = false;

    int DifferencesFrom(const Preferences& other) const;
};

extern const char* const kRegulations[];
extern const int kRegulationCount;
extern const char* const kReferenceLaps[];
extern const int kReferenceLapCount;
extern const char* const kKeepTelemetry[];
extern const int kKeepTelemetryCount;

struct App;

const char* SpeedUnitLabel(SpeedUnit unit);
float ConvertSpeed(SpeedUnit unit, float kmh);
float ConvertTemp(TempUnit unit, float celsius);
std::string FormatSpeed(const App& app, float kmh, bool with_unit = true);
std::string FormatTemp(const App& app, float celsius);

struct App {
    struct LogEntry {
        std::string text;
        bool ok = false;
        std::string when;
    };

    Screen screen = Screen::Start;
    CarPanel car_panel = CarPanel::Aerodynamics;
    TrackPanel track_panel = TrackPanel::Circuit;
    bool track_focus = false;
    bool request_quit = false;

    Vehicle vehicle;
    Vehicle saved_vehicle;
    Track track;        // set from the database (or the bundled default) at Init
    Track saved_track;
    Weather weather;
    Weather saved_weather;
    SurfaceSettings surface;
    SurfaceSettings saved_surface;
    SimulationSettings sim;
    SimulationSettings saved_sim;
    Preferences prefs;
    Preferences saved_prefs;
    RunResult run;      // empty until a run is simulated or opened
    // Car snapshot taken when `run` was simulated (saved with it later).
    nlohmann::json run_car;
    std::vector<RunSummary> history;  // newest first, from the database
    std::vector<apex::db::CarRow> saved_cars;
    std::vector<apex::db::CourseRow> saved_courses;
    std::vector<apex::db::TrackSetupRow> saved_track_setups;
    std::string loaded_track_setup_name;  // last track setup loaded/saved, if any

    // Local SQLite storage (database/src/apex_db.h). Null if it couldn't open;
    // the app then keeps working with nothing saved.
    std::unique_ptr<apex::db::Database> db;
    std::string db_error;
    std::string base_directory;
    int pending_delete_run = 0;  // Run history: first click arms, second deletes
    std::string pending_delete_car;
    std::string pending_delete_track_setup;
    std::string rename_from_name;  // library rename dialog target
    std::vector<LogEntry> import_log;
    uint32_t import_event = 0;
    SDL_Window* window = nullptr;

    SavePromptKind save_prompt = SavePromptKind::None;
    char save_name_buf[128] = {};
    char save_vehicle_name_buf[128] = {};
    char save_track_name_buf[128] = {};
    bool save_prompt_offer_vehicle = false;
    bool save_prompt_offer_track = false;
    std::string save_prompt_hint;

    MapColoring map_coloring = MapColoring::DeltaVsReference;
    TraceChannel trace_channel = TraceChannel::Speed;
    int open_section = -1;
    int hover_section = -1;
    int compare_a = 0;
    int compare_b = 0;

    std::string toast;
    double toast_until = 0.0;

    Image logo_wordmark;
    Image logo_badge;
    Image track_line_left;
    Image track_line_right;

    SDL_GPUDevice* gpu_device = nullptr;
    SDL_GPUSampler* image_sampler = nullptr;
    Viewport3D vehicle_viewport;
    TrackPreviewState track_preview;
    int viewport_pixel_w = 0;
    int viewport_pixel_h = 0;

    bool Init(
        SDL_Window* window,
        SDL_GPUDevice* device,
        const std::string& base_directory,
        std::string& error);
    void Shutdown();
    void Frame();
    void RenderViewport(SDL_GPUCommandBuffer* command_buffer);
    void GoTo(Screen destination);
    void OpenHelp(const char* topic = nullptr);
    void ShowToast(const std::string& text, double seconds = 3.0);

    // Topic key for the Help screen (set by OpenHelp / tip "Open Help").
    std::string help_topic;

    // ---- Storage ----
    bool OpenDatabase();               // opens prefs.database_path
    void RefreshHistory();             // history, saved cars, courses, track setups
    void RunSimulation();              // builds the run (sample until the engine lands)
    bool SaveCurrentRun();             // autosave: writes `run` + `run_car` (not highlighted)
    void BeginSaveVehicle();           // opens name dialog
    void BeginSaveTrackSetup();
    void BeginSaveRun();               // name + highlight an existing or new run
    void BeginRenameVehicle(const std::string& current_name);
    void BeginRenameTrackSetup(const std::string& current_name);
    void CancelSavePrompt();
    bool ConfirmSavePrompt();          // applies the dialog; may bump name with a counter
    void OpenRun(int run_id);          // loads a saved run into Results
    bool DeleteRun(int run_id);
    bool DeleteSavedCar(const std::string& name);
    bool DeleteSavedTrackSetup(const std::string& name);
    void LoadSavedCar(const std::string& name);
    void LoadSavedTrack(const std::string& name);  // circuit layout only
    void LoadTrackSetup(const std::string& name);  // full Track Setup page preset
    void ApplySettings(const Preferences& previous);  // after Settings > Save
    void ChooseDatabaseFolder();       // folder picker for Settings
    void SetDatabaseFolder(const std::string& folder);
    bool EnsureTrackSaved(std::string* error);
    void SelectTrack(const std::string& name);  // Track Setup > Circuit
    // The track a run was on (the current track, or loaded from the database).
    const Track& TrackFor(const std::string& name);
    std::map<std::string, Track> track_cache;
    nlohmann::json CurrentCarJson() const;
    nlohmann::json CurrentTrackSetupJson(const std::string& name) const;
    void DrawSaveNamePrompt();  // modal; call once per frame from Frame()

    std::string ExportFolder() const;
    void ExportRunJson();
    void ExportCarJson();
    void ExportTrackJson();
    void ImportFile(const std::string& path);
    void OpenImportDialog();
    const RunSummary* FindRun(int run_id) const;
};

void DrawStartScreen(App& app);
void DrawCarSetupScreen(App& app);
void DrawTrackSetupScreen(App& app);
void DrawResultsScreen(App& app);
void DrawRunHistoryScreen(App& app);
void DrawImportExportScreen(App& app);
void DrawCompareScreen(App& app);
void DrawSettingsScreen(App& app);
void DrawHelpScreen(App& app);
void DrawTopNav(App& app, const char* right_label);
