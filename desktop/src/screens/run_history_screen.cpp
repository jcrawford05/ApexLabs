// Run History: saved and autosaved simulation runs.
#include <cstdio>
#include <string>

#include "app.h"
#include "imgui.h"
#include "run_result.h"
#include "theme.h"
#include "widgets.h"

using namespace theme;

void DrawRunHistoryScreen(App& app) {
    DrawTopNav(app, "Autosaved and named runs");
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(32, 24));
    ImGui::BeginChild("##runhistory", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float W = ImGui::GetContentRegionAvail().x;

    {
        ImVec2 h = ImGui::GetCursorScreenPos();
        ui::TextAt(dl, h, Face::SpaceBold, 28, app::kText, "Run History");
        ui::TextAt(
            dl,
            ImVec2(h.x, h.y + 40),
            Face::PlexRegular,
            13,
            app::kMuted,
            app.db ? "Autosaved and named runs, newest first. Named saves are highlighted."
                   : "No database is open. Choose a database location in Settings.");
        ImGui::SetCursorScreenPos(ImVec2(h.x, h.y + 56));
        ImGui::Dummy(ImVec2(W, 0));
    }
    ui::Space(20);

    ui::BeginCard("##history", app::kCard, app::kCardBorder, 12, ImVec2(24, 20), W);
    {
        ImDrawList* cdl = ImGui::GetWindowDrawList();
        const float w = ImGui::GetContentRegionAvail().x;
        const float cols[] = {0, 55, 140, 280, 430, 560};
        const char* heads[] = {"RUN", "DATE", "CAR", "TRACK SETUP", "RUN NAME", "LAP"};
        ImVec2 p = ImGui::GetCursorScreenPos();
        for (int i = 0; i < 6; ++i) {
            ui::TextAt(
                cdl,
                ImVec2(p.x + cols[i] + 10, p.y),
                Face::PlexSemiBold,
                11,
                app::kMuted,
                heads[i]);
        }
        ImGui::Dummy(ImVec2(w, 22));
        if (app.history.empty()) {
            ui::Text(Face::PlexRegular, 13, app::kMuted, "No saved runs yet.");
        }
        const int latest = app.history.empty() ? 0 : app.history.front().run_id;
        bool retain_pending_delete = false;
        for (const RunSummary& r : app.history) {
            ImVec2 q = ImGui::GetCursorScreenPos();
            const float h = 40;
            ImGui::PushID(r.run_id);
            bool hovered = ImGui::IsMouseHoveringRect(q, ImVec2(q.x + w, q.y + h));
            if (r.user_saved) {
                cdl->AddRectFilled(q, ImVec2(q.x + w, q.y + h), theme::Hex(0x1B1111), 6);
                cdl->AddRect(q, ImVec2(q.x + w, q.y + h), theme::Hex(0x681D1A), 6);
            } else if (hovered) {
                cdl->AddRectFilled(q, ImVec2(q.x + w, q.y + h), app::kRaised, 6);
            }
            char id[16];
            std::snprintf(id, sizeof(id), "#%d", r.run_id);
            ui::TextAt(
                cdl,
                ImVec2(q.x + cols[0] + 10, q.y + 12),
                Face::PlexSemiBold,
                13,
                r.user_saved ? theme::kRed : app::kText,
                id);
            ui::TextAt(
                cdl,
                ImVec2(q.x + cols[1] + 10, q.y + 12),
                Face::PlexRegular,
                13,
                app::kMuted,
                r.date.size() > 5 ? r.date.c_str() + 5 : r.date.c_str());
            const char* car_label = r.has_saved_car ? r.vehicle_name.c_str() : "";
            ui::TextAt(
                cdl,
                ImVec2(q.x + cols[2] + 10, q.y + 12),
                Face::PlexSemiBold,
                13,
                app::kText,
                car_label);
            ui::TextAt(
                cdl,
                ImVec2(q.x + cols[3] + 10, q.y + 12),
                Face::PlexRegular,
                13,
                app::kMuted,
                r.track_setup_name.c_str());
            ui::TextAt(
                cdl,
                ImVec2(q.x + cols[4] + 10, q.y + 12),
                Face::PlexSemiBold,
                13,
                app::kText,
                r.display_name.c_str());
            std::string lap = FormatLapTime(r.lap_time_s);
            ui::TextAt(
                cdl,
                ImVec2(q.x + cols[5] + 10, q.y + 12),
                Face::PlexSemiBold,
                13,
                app::kText,
                lap.c_str());

            const bool arming = app.pending_delete_run == r.run_id;
            const char* del_label = arming ? "Confirm delete" : "Delete";
            float x = q.x + w - 8;
            auto place = [&](const char* label) {
                x -= ui::TextSize(Face::PlexSemiBold, 12, label).x + 24;
                ImGui::SetCursorScreenPos(ImVec2(x, q.y + 6));
                x -= 6;
            };
            int run_to_delete = 0;
            int run_to_open = 0;
            place(del_label);
            if (ui::Button(
                    "##del",
                    del_label,
                    arming ? ui::ButtonKind::Danger : ui::ButtonKind::Subtle,
                    12,
                    12,
                    6)) {
                retain_pending_delete = true;
                if (arming) {
                    run_to_delete = r.run_id;
                } else {
                    app.pending_delete_run = r.run_id;
                }
            } else if (ImGui::IsItemHovered()) {
                retain_pending_delete = true;
            }
            place("Open");
            if (ui::Button("##open", "Open", ui::ButtonKind::Subtle, 12, 12, 6)) {
                run_to_open = r.run_id;
            }
            if (r.run_id == latest) {
                const char* tag = "Latest";
                float tw = ui::TextSize(Face::PlexSemiBold, 11, tag).x;
                ui::TextAt(
                    cdl,
                    ImVec2(x - 4 - tw, q.y + 13),
                    Face::PlexSemiBold,
                    11,
                    app::kMuted,
                    tag);
            } else {
                place("Compare");
                if (ui::Button("##cmp", "Compare", ui::ButtonKind::Subtle, 12, 12, 6)) {
                    app.compare_a = latest;
                    app.compare_b = r.run_id;
                    app.GoTo(Screen::Compare);
                }
            }
            if (run_to_open || run_to_delete) {
                ImGui::PopID();
                if (run_to_open) {
                    app.pending_delete_run = 0;
                    app.OpenRun(run_to_open);
                }
                if (run_to_delete) {
                    app.pending_delete_run = 0;
                    app.DeleteRun(run_to_delete);
                }
                break;
            }
            ImGui::PopID();
            ImGui::SetCursorScreenPos(ImVec2(q.x, q.y + h));
            ImGui::Dummy(ImVec2(w, 2));
        }
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !retain_pending_delete) {
            app.pending_delete_run = 0;
        }
    }
    ui::EndCard();

    ImGui::EndChild();
    ImGui::PopStyleVar();
}
