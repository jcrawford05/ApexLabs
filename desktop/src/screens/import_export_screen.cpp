// Import / Export (no Figma frame yet; uses the Results / app palette).
// Adapted from ApexLabsDevSpace import_export_screen.cpp at commit
// c0998baaf04bb2bc3c53ec999eb4e05d6ab141f0. Uses Space Grotesk / IBM Plex Sans.
// File I/O is stubbed until JSON import/export lands; the UI binds live App state.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>

#include <SDL3/SDL.h>

#include "app.h"
#include "imgui.h"
#include "theme.h"
#include "widgets.h"

using namespace theme;

namespace {

// Dashed rounded-ish rectangle for the drop zone.
void DashedRect(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float dash = 8, float gap = 6) {
    auto line = [&](ImVec2 p, ImVec2 q) {
        float len = std::hypot(q.x - p.x, q.y - p.y);
        ImVec2 d((q.x - p.x) / len, (q.y - p.y) / len);
        for (float t = 0; t < len; t += dash + gap) {
            float e = std::min(len, t + dash);
            dl->AddLine(ImVec2(p.x + d.x * t, p.y + d.y * t), ImVec2(p.x + d.x * e, p.y + d.y * e), col, 1.5f);
        }
    };
    line(a, ImVec2(b.x, a.y));
    line(ImVec2(b.x, a.y), b);
    line(b, ImVec2(a.x, b.y));
    line(ImVec2(a.x, b.y), a);
}

void LoadedRow(const char* kind, const std::string& name, const char* note) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    ui::TextAt(dl, ImVec2(p.x, p.y), Face::PlexSemiBold, 13, app::kMuted, kind);
    ui::TextAt(dl, ImVec2(p.x + 70, p.y), Face::PlexSemiBold, 13, app::kText, name.c_str());
    if (note) {
        float nw = ui::TextSize(Face::PlexRegular, 12, note).x;
        ui::TextAt(dl, ImVec2(p.x + w - nw, p.y + 1), Face::PlexRegular, 12, app::kMuted, note);
    }
    ImGui::Dummy(ImVec2(w, LineHeight(Face::PlexSemiBold, 13)));
}

// One export option: title, description, target file name, and a button.
bool ExportRow(const char* id, const char* title, const std::string& detail, const std::string& file, bool last = false) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    const float h = 66;
    ui::TextAt(dl, ImVec2(p.x, p.y + 12), Face::PlexSemiBold, 14, app::kText, title);
    ui::TextAt(dl, ImVec2(p.x, p.y + 32), Face::PlexRegular, 12, app::kMuted, detail.c_str());
    const float bw = ui::TextSize(Face::PlexSemiBold, 14, "Export").x + 34;
    float fw = ui::TextSize(Face::PlexSemiBold, 12, file.c_str()).x;
    ui::TextAt(dl, ImVec2(p.x + w - bw - 14 - fw, p.y + 24), Face::PlexSemiBold, 12, app::kTextSoft, file.c_str());
    ImGui::SetCursorScreenPos(ImVec2(p.x + w - bw, p.y + (h - ui::TextSize(Face::PlexSemiBold, 14, "E").y - 22) * 0.5f));
    bool pressed = ui::Button(id, "Export", ui::ButtonKind::Outline);
    if (!last) dl->AddRectFilled(ImVec2(p.x, p.y + h - 1), ImVec2(p.x + w, p.y + h), app::kCardBorder);
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h));
    ImGui::Dummy(ImVec2(w, 0));
    return pressed;
}

}  // namespace

void DrawImportExportScreen(App& app) {
    DrawTopNav(app, "Files are JSON, schema v1");
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(32, 24));
    ImGui::BeginChild("##importexport", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float W = ImGui::GetContentRegionAvail().x;

    // Header
    {
        ImVec2 h = ImGui::GetCursorScreenPos();
        ui::TextAt(dl, h, Face::SpaceBold, 28, app::kText, "Import / Export");
        ui::TextAt(dl, ImVec2(h.x, h.y + 40), Face::PlexRegular, 13, app::kMuted,
                   "Bring in cars, tracks and runs from teammates, or save yours to share.");
        const char* open = "Open data folder";
        float ow = ui::TextSize(Face::PlexSemiBold, 14, open).x + 34;
        ImGui::SetCursorScreenPos(ImVec2(h.x + W - ow, h.y + 9));
        if (ui::Button("##openfolder", open, ui::ButtonKind::Outline)) {
            std::string url = "file://" + app.ExportFolder();
            if (!SDL_OpenURL(url.c_str())) app.ShowToast("Couldn't open " + app.ExportFolder());
        }
        ImGui::SetCursorScreenPos(ImVec2(h.x, h.y + 56));
        ImGui::Dummy(ImVec2(W, 0));
    }
    ui::Space(20);

    const float gap = 20, col_w = std::floor((W - gap) * 0.5f);
    ImVec2 row = ImGui::GetCursorScreenPos();

    // Import
    ui::BeginCard("##import", app::kCard, app::kCardBorder, 12, ImVec2(24, 20), col_w);
    {
        ui::Text(Face::PlexSemiBold, 18, app::kText, "Import");
        ui::Space(4);
        ui::Text(Face::PlexRegular, 12, app::kMuted, "Car, track or run files. The type is detected from the file.");
        ui::Space(16);
        ImDrawList* cdl = ImGui::GetWindowDrawList();
        ImVec2 z = ImGui::GetCursorScreenPos();
        const float zw = ImGui::GetContentRegionAvail().x, zh = 196;
        bool hovered = false;
        bool clicked = ui::HitArea("##dropzone", ImVec2(zw, zh), &hovered);
        ui::SetHandCursorIfHovered();
        cdl->AddRectFilled(z, ImVec2(z.x + zw, z.y + zh), hovered ? Hex(0x1C1C20) : app::kBg, 10);
        DashedRect(cdl, ImVec2(z.x + 1, z.y + 1), ImVec2(z.x + zw - 1, z.y + zh - 1), hovered ? kRed : app::kControlBorder);
        const ImVec2 ic(z.x + zw * 0.5f, z.y + 58);
        cdl->AddCircleFilled(ic, 24, hovered ? Hex(0x341311) : app::kRaised, 32);
        ui::IconImport(cdl, ic, 18, hovered ? Hex(0xFFB2AE) : app::kTextSoft);
        const char* t1 = "Drop a .json file here";
        const char* t2 = "or click to choose a file";
        ImVec2 s1 = ui::TextSize(Face::PlexSemiBold, 14, t1), s2 = ui::TextSize(Face::PlexRegular, 12, t2);
        ui::TextAt(cdl, ImVec2(ic.x - s1.x * 0.5f, z.y + 100), Face::PlexSemiBold, 14, app::kText, t1);
        ui::TextAt(cdl, ImVec2(ic.x - s2.x * 0.5f, z.y + 122), Face::PlexRegular, 12, app::kMuted, t2);
        const char* t3 = "Accepts: cars  \xC2\xB7  tracks  \xC2\xB7  runs";
        ImVec2 s3 = ui::TextSize(Face::PlexSemiBold, 11, t3);
        ui::TextAt(cdl, ImVec2(ic.x - s3.x * 0.5f, z.y + 156), Face::PlexSemiBold, 11, app::kMuted, t3);
        if (clicked) app.OpenImportDialog();
        ImGui::SetCursorScreenPos(ImVec2(z.x, z.y + zh));
        ImGui::Dummy(ImVec2(zw, 0));
        ui::Space(20);

        ui::Text(Face::PlexSemiBold, 11, app::kMuted, "LOADED NOW");
        ui::Space(10);
        LoadedRow("Car", app.vehicle.name, nullptr);
        ui::Space(8);
        char track_note[48];
        std::snprintf(track_note, sizeof(track_note), "%.2f km, %zu sections", app.track.LengthM() / 1000,
                      app.track.segments.size());
        LoadedRow("Track", app.track.name, track_note);
        ui::Space(8);
        std::string run = "Run #" + std::to_string(app.run.run_id);
        const char* run_note = app.run.sample_data ? (app.run.saved ? "Sample data" : "Sample data, not saved")
                                                   : (app.run.saved ? nullptr : "Not saved");
        LoadedRow("Run", run, run_note);
    }
    ui::EndCard();
    const float import_h = ImGui::GetItemRectSize().y;

    // Export
    ImGui::SetCursorScreenPos(ImVec2(row.x + col_w + gap, row.y));
    ui::BeginCard("##export", app::kCard, app::kCardBorder, 12, ImVec2(24, 20), W - col_w - gap);
    {
        ui::Text(Face::PlexSemiBold, 18, app::kText, "Export");
        ui::Space(4);
        ui::Text(Face::PlexRegular, 12, app::kMuted, "Saves a copy into the data folder. Nothing is uploaded.");
        ui::Space(6);
        char detail[128];
        std::snprintf(detail, sizeof(detail), "%s  \xC2\xB7  %.0f kg  \xC2\xB7  %s tires", app.vehicle.name.c_str(),
                      app.vehicle.TotalMassKg(), app.vehicle.SelectedTire().short_name);
        if (ExportRow("##excar", "Car setup", detail, FileSlug(app.vehicle.name) + ".json")) app.ExportCarJson();
        std::snprintf(detail, sizeof(detail), "%s  \xC2\xB7  %.2f km  \xC2\xB7  %d corners", app.track.name.c_str(),
                      app.track.LengthM() / 1000, app.track.Corners());
        if (ExportRow("##extrack", "Track", detail, FileSlug(app.track.name) + ".json")) app.ExportTrackJson();
        std::snprintf(detail, sizeof(detail), "Run #%d  \xC2\xB7  %s  \xC2\xB7  %s", app.run.run_id,
                      FormatLapTime(app.run.lap_time_s).c_str(), app.prefs.telemetry_in_exports ? "with telemetry" : "times only");
        char runfile[32];
        std::snprintf(runfile, sizeof(runfile), "run_%d.json", app.run.run_id);
        if (ExportRow("##exrun", "Run results", detail, runfile, true)) app.ExportRunJson();
        ui::Space(10);
        ImVec2 t = ImGui::GetCursorScreenPos();
        const float tw = ImGui::GetContentRegionAvail().x;
        ImDrawList* cdl = ImGui::GetWindowDrawList();
        cdl->AddRectFilled(t, ImVec2(t.x + tw, t.y + 48), app::kRaised, 8);
        ui::TextAt(cdl, ImVec2(t.x + 14, t.y + 8), Face::PlexSemiBold, 13, app::kText, "Include telemetry in run exports");
        ui::TextAt(cdl, ImVec2(t.x + 14, t.y + 27), Face::PlexRegular, 11, app::kMuted,
                   "Same as the Settings option. Makes files larger.");
        ImGui::SetCursorScreenPos(ImVec2(t.x + tw - 14 - 40, t.y + 13));
        ui::Toggle("##tel", &app.prefs.telemetry_in_exports);
        ImGui::SetCursorScreenPos(ImVec2(t.x, t.y + 48));
        ImGui::Dummy(ImVec2(tw, 0));
        ui::Space(12);
        std::string where = "Folder: " + app.ExportFolder();
        ui::TextWrapped(Face::PlexRegular, 11, app::kMuted, where.c_str());
    }
    ui::EndCard();
    const float export_h = ImGui::GetItemRectSize().y;
    ImGui::SetCursorScreenPos(ImVec2(row.x, row.y + std::max(import_h, export_h)));
    ImGui::Dummy(ImVec2(W, 0));
    ui::Space(20);

    ui::BeginCard("##activity", app::kCard, app::kCardBorder, 12, ImVec2(24, 20), W);
    {
        ui::Text(Face::PlexSemiBold, 18, app::kText, "Activity");
        ui::Space(4);
        ui::Text(Face::PlexRegular, 12, app::kMuted, "Imports and exports in this session.");
        ui::Space(14);
        if (app.import_log.empty()) {
            ui::Text(Face::PlexRegular, 13, app::kMuted, "Nothing imported or exported yet.");
        }
        ImDrawList* cdl = ImGui::GetWindowDrawList();
        const float w = ImGui::GetContentRegionAvail().x;
        int shown = 0;
        for (const App::LogEntry& e : app.import_log) {
            if (++shown > 8) break;
            ImVec2 q = ImGui::GetCursorScreenPos();
            ui::StatusDot(cdl, ImVec2(q.x + 5, q.y + 8), 4, e.ok ? app::kGained : app::kLost);
            float tw = ui::TextSize(Face::PlexRegular, 11, e.when.c_str()).x;
            ui::TextAt(cdl, ImVec2(q.x + w - tw, q.y + 1), Face::PlexRegular, 11, app::kMuted, e.when.c_str());
            ImGui::SetCursorScreenPos(ImVec2(q.x + 18, q.y));
            ImGui::PushTextWrapPos(q.x + w - tw - 12);
            ImGui::PushFont(Font(Face::PlexRegular, 12));
            ImGui::PushStyleColor(ImGuiCol_Text, e.ok ? app::kTextSoft : app::kLost);
            ImGui::TextWrapped("%s", e.text.c_str());
            ImGui::PopStyleColor();
            ImGui::PopFont();
            ImGui::PopTextWrapPos();
            ui::Space(10);
        }
    }
    ui::EndCard();
    ui::Space(20);

    // Saved setups: cars and tracks stored in the database
    ui::BeginCard("##library", app::kCard, app::kCardBorder, 12, ImVec2(24, 20), W);
    {
        ui::Text(Face::PlexSemiBold, 18, app::kText, "Saved setups");
        ui::Space(4);
        ui::Text(Face::PlexRegular, 12, app::kMuted,
                 "Vehicles and track setups in the database. Save Vehicle / Save Track on the setup screens.");
        ui::Space(14);
        ImDrawList* cdl = ImGui::GetWindowDrawList();
        const float w = ImGui::GetContentRegionAvail().x;
        const float half = std::floor((w - gap) * 0.5f);
        const ImVec2 top = ImGui::GetCursorScreenPos();
        std::string load_car, load_setup;
        std::string rename_car, rename_setup;
        std::string delete_car, delete_setup;
        bool retain_pending_delete = false;

        enum class RowKind { Car, TrackSetup };
        auto row_item = [&](RowKind kind, const std::string& name, const std::string& detail, bool current,
                            float x0, float y, float width) {
            ImGui::PushID(kind == RowKind::Car ? "car" : "tsetup");
            ImGui::PushID(name.c_str());
            const ImVec2 q(x0, y);
            const float h = 40;
            if (ImGui::IsMouseHoveringRect(q, ImVec2(q.x + width, q.y + h)))
                cdl->AddRectFilled(q, ImVec2(q.x + width, q.y + h), app::kRaised, 6);
            ui::TextAt(cdl, ImVec2(q.x + 10, q.y + 5), Face::PlexSemiBold, 13, app::kText, name.c_str());
            ui::TextAt(cdl, ImVec2(q.x + 10, q.y + 22), Face::PlexRegular, 11, app::kMuted, detail.c_str());

            const bool arming =
                (kind == RowKind::Car && app.pending_delete_car == name) ||
                (kind == RowKind::TrackSetup && app.pending_delete_track_setup == name);
            const char* del_label = arming ? "Confirm" : "Delete";
            float x = q.x + width - 8;
            auto place = [&](const char* label) {
                x -= ui::TextSize(Face::PlexSemiBold, 12, label).x + 24;
                ImGui::SetCursorScreenPos(ImVec2(x, q.y + 6));
                x -= 6;
            };

            bool load_clicked = false;
            place(del_label);
            if (ui::Button("##del", del_label, arming ? ui::ButtonKind::Danger : ui::ButtonKind::Subtle, 12, 12,
                           6)) {
                retain_pending_delete = true;
                if (arming) {
                    if (kind == RowKind::Car) {
                        delete_car = name;
                    } else {
                        delete_setup = name;
                    }
                } else if (kind == RowKind::Car) {
                    app.pending_delete_car = name;
                    app.pending_delete_track_setup.clear();
                } else {
                    app.pending_delete_track_setup = name;
                    app.pending_delete_car.clear();
                }
            } else if (ImGui::IsItemHovered()) {
                retain_pending_delete = true;
            }
            place("Rename");
            if (ui::Button("##ren", "Rename", ui::ButtonKind::Subtle, 12, 12, 6)) {
                if (kind == RowKind::Car) {
                    rename_car = name;
                } else {
                    rename_setup = name;
                }
            }
            if (current) {
                const char* tag = "Loaded";
                float tw = ui::TextSize(Face::PlexSemiBold, 11, tag).x;
                ui::TextAt(cdl, ImVec2(x - 4 - tw, q.y + 13), Face::PlexSemiBold, 11, app::kMuted, tag);
            } else {
                place("Load");
                load_clicked = ui::Button("##load", "Load", ui::ButtonKind::Subtle, 12, 12, 6);
            }
            ImGui::PopID();
            ImGui::PopID();
            return load_clicked;
        };

        float y = top.y;
        ui::TextAt(cdl, ImVec2(top.x + 10, y), Face::PlexSemiBold, 11, app::kMuted, "VEHICLES");
        y += 22;
        if (app.saved_cars.empty()) {
            ui::TextAt(cdl, ImVec2(top.x + 10, y + 4), Face::PlexRegular, 13, app::kMuted, "No saved vehicles yet.");
            y += 30;
        }
        for (const apex::db::CarRow& c : app.saved_cars) {
            char detail[96];
            std::snprintf(detail, sizeof(detail), "%.0f kg  \xC2\xB7  %s  \xC2\xB7  updated %s", c.total_mass_kg,
                          c.tire.c_str(), c.updated_at.substr(0, 10).c_str());
            if (row_item(RowKind::Car, c.name, detail, c.name == app.vehicle.name, top.x, y, half)) {
                load_car = c.name;
            }
            y += 42;
        }
        const float cars_bottom = y;

        y = top.y;
        const float tx = top.x + half + gap;
        ui::TextAt(cdl, ImVec2(tx + 10, y), Face::PlexSemiBold, 11, app::kMuted, "TRACK SETUPS");
        y += 22;
        if (app.saved_track_setups.empty()) {
            ui::TextAt(cdl, ImVec2(tx + 10, y + 4), Face::PlexRegular, 13, app::kMuted, "No saved track setups yet.");
            y += 30;
        }
        for (const apex::db::TrackSetupRow& s : app.saved_track_setups) {
            char detail[96];
            std::snprintf(detail, sizeof(detail), "%s  \xC2\xB7  updated %s", s.course_name.c_str(),
                          s.updated_at.substr(0, 10).c_str());
            if (row_item(RowKind::TrackSetup, s.name, detail, s.name == app.loaded_track_setup_name, tx, y,
                         w - half - gap)) {
                load_setup = s.name;
            }
            y += 42;
        }
        ImGui::SetCursorScreenPos(ImVec2(top.x, std::max(cars_bottom, y)));
        ImGui::Dummy(ImVec2(w, 0));
        if (!load_car.empty()) {
            app.pending_delete_car.clear();
            app.LoadSavedCar(load_car);
        }
        if (!load_setup.empty()) {
            app.pending_delete_track_setup.clear();
            app.LoadTrackSetup(load_setup);
        }
        if (!rename_car.empty()) {
            app.pending_delete_car.clear();
            app.BeginRenameVehicle(rename_car);
        }
        if (!rename_setup.empty()) {
            app.pending_delete_track_setup.clear();
            app.BeginRenameTrackSetup(rename_setup);
        }
        if (!delete_car.empty()) {
            app.DeleteSavedCar(delete_car);
        }
        if (!delete_setup.empty()) {
            app.DeleteSavedTrackSetup(delete_setup);
        }
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !retain_pending_delete) {
            app.pending_delete_car.clear();
            app.pending_delete_track_setup.clear();
        }
    }
    ui::EndCard();

    ImGui::EndChild();
    ImGui::PopStyleVar();
}
