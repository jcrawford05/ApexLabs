# Save configuration changes

Separated **vehicle**, **track setup**, and **run** saving. Autosave for runs stays on; an explicit **Save run** names a run and highlights it in history. Load pickers were added on the setup screens. Run history shows car, track setup, and run name as separate fields.

---

## Database (schema v4 → **v6**)

Existing databases migrate automatically on open. New files are created at v6 via `database/schema.sql`.

### New table: `track_setups` (v5)

Named **Track Setup page presets**, separate from circuit layouts in `courses`.

| Column | Purpose |
|--------|---------|
| `track_setup_id` | Primary key |
| `name` | Unique display name |
| `course_id` | FK → `courses` (layout only) |
| `weather_json` | Preset, temps, humidity, wind, rain |
| `surface_json` | Grip, roughness, track evolution |
| `simulation_json` | Laps, start type, fuel |
| `created_at` / `updated_at` | Timestamps (`track_setups_touch` trigger) |

Deleting a course is refused while track setups (or runs) still reference it.

### `simulation_runs` columns added

| Column | Version | Purpose |
|--------|---------|---------|
| `display_name` | v5 | User-facing run name (`NULL` for plain autosaves) |
| `is_user_saved` | v5 | `0` = autosave only; `1` = explicit Save run (highlighted) |
| `track_setup_name` | v6 | Track setup loaded at run time (`NULL`/blank if none) |

Autosave inserts a run with `is_user_saved = 0` and no `display_name`. **Save run** sets `display_name` and `is_user_saved = 1` (via `MarkRunUserSaved`).  
`track_setup_name` is copied from the app’s currently loaded track setup when the run is created (blank if the user only picked a circuit).

### Migration (`database/src/apex_db.cpp`)

| Step | Changes |
|------|---------|
| **v4 → v5** | Create `track_setups` (+ touch trigger); add `display_name`, `is_user_saved` on `simulation_runs` |
| **v5 → v6** | `ALTER TABLE simulation_runs ADD COLUMN track_setup_name` |

### New / updated API (`apex_db`)

- Track setups: `SaveTrackSetup`, `UpdateTrackSetup`, `LoadTrackSetup`, `ListTrackSetups`, `DeleteTrackSetup`, `RenameTrackSetup`, `TrackSetupNameTaken`
- Cars: `CarNameTaken`, `RenameCar` (delete already existed; read-only cars are blocked)
- Runs: `MarkRunUserSaved`, `RunDisplayNameTaken`
- `RunRow` / `LoadRun` / `ListRuns` expose `display_name`, `is_user_saved`, and `track_setup_name`

---

## App behavior

### Vehicle (Car Setup)

- **LOAD VEHICLE** — popup picker of cars from `cars` (includes seed/demo cars such as Baseline, Soft Sprint Trial, Low Drag Monza Setup).
- **SAVE VEHICLE** — name dialog; unique name with counter if taken; writes only the car (no longer saves track with it).
- **RESET** still reverts to the last session-saved vehicle snapshot.

### Track (Track Setup)

- **LOAD TRACK SETUP** — popup picker of named presets from `track_setups`.
- **SAVE TRACK SETUP** — name dialog; saves circuit + weather + surface + simulation as one preset (label was renamed from “Save Track”).
- Ensures the underlying course exists in `courses`, then writes/updates `track_setups`.
- Circuit panel **Saved track setups** list and Import/Export library also load presets.
- Import/Export **Saved setups** rows: **Load**, **Rename**, and **Delete** (two-click confirm). Renaming a track setup updates matching `track_setup_name` labels on runs; deleting a vehicle does not remove past run snapshots.

### Runs (Results)

- Autosave unchanged (Settings); toast notes the run is autosaved, not named.
- **Save run** / **Rename save** when a DB is open → name dialog (default `"New Run"`, unique with counter).
- If the vehicle and/or track setup are still unsaved, the same dialog shows optional name fields for them, with the note: *Saving vehicle and track configurations is optional. The run will still be displayed under run history, but the names of the vehicle and track will be empty.*
- Leaving those optional fields blank keeps car / track-setup columns empty in history; filling them saves into the library and links the run.
- Named runs (`is_user_saved`) get a red-tinted highlight in Run history.

### Run History (own screen / tab)

Top nav order: **Comparison → Run History → Import / Export**.  
History was moved out of Import / Export onto `DrawRunHistoryScreen`.

Columns (blank cells stay blank):

| Column | Source |
|--------|--------|
| **RUN** | `#run_id` |
| **DATE** | Created date |
| **CAR** | Library car name if `car_id` is set; otherwise blank |
| **TRACK SETUP** | `track_setup_name` if set; otherwise blank |
| **RUN NAME** | `display_name` (empty until the user names the run) |
| **LAP** | Lap time |

Run save no longer upserts the car into the library. The run always stores `car_setup_snapshot`; `car_id` is only set when that car name already exists (Save Vehicle / Load Vehicle / seed cars). Track setup stays blank unless a preset was loaded/saved.

Older runs from before this change may still have a linked `car_id` if autosave had written the car. Pre-v6 runs with no track setup name leave that column blank.

### Shared

- Name collisions resolve with a counter (`Name`, `Name 2`, `Name 3`, …).
- Combined `SaveSetup()` removed; each domain has its own save/load entry points.
- Shared UI helper: `LoadPickerPill` in `setup_common` for the header load menus.

---

## Files touched (high level)

**Database**

- `database/schema.sql`
- `database/src/apex_db.h`, `database/src/apex_db.cpp`

**Desktop**

- `desktop/src/app.h`, `app.cpp`, `app_storage.cpp`
- `desktop/src/storage.h`, `storage.cpp`, `run_result.h`
- `desktop/src/setup_common.h`, `setup_common.cpp` (`LoadPickerPill`)
- `desktop/src/screens/car_setup_screen.cpp` — Load / Save Vehicle
- `desktop/src/screens/track_setup_screen.cpp` — Load / Save Track Setup; saved-setups list
- `desktop/src/screens/results_screen.cpp` — Save run / Rename save
- `desktop/src/screens/import_export_screen.cpp` — history columns + library lists

**Docs**

- `save_config_changes.md` (this file)
