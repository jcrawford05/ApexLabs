// Help screen with section nav (Settings-style) and topic-aware scroll from tips.
#include "app.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

#include "imgui.h"
#include "theme.h"
#include "widgets.h"

using namespace theme;

namespace {

constexpr int kSectionCount = 6;
const char* const kNav[] = {
    "General",
    "Vehicle",
    "Track",
    "Results",
    "Comparison",
    "Import / Export",
};

void BeginHelpGroup(const char* id, float width) {
    ui::BeginCard(id, app::kCard, app::kCardBorder, 12.0F, ImVec2(24.0F, 20.0F), width);
}

void EndHelpGroup() {
    ui::EndCard();
}

void SectionTitle(const char* title, const char* blurb) {
    ui::Text(Face::PlexSemiBold, 18.0F, app::kText, title);
    ui::Space(6.0F);
    ui::TextWrapped(Face::PlexRegular, 13.0F, app::kMuted, blurb);
    ui::Space(16.0F);
}

void Topic(const char* title, const char* body) {
    ui::Text(Face::PlexSemiBold, 14.0F, app::kTextSoft, title);
    ui::Space(4.0F);
    ui::TextWrapped(Face::PlexRegular, 13.0F, app::kMuted, body);
    ui::Space(14.0F);
}

bool TopicMatches(const std::string& topic, const char* prefix) {
    return topic.compare(0, std::strlen(prefix), prefix) == 0;
}

int SectionForTopic(const std::string& topic) {
    if (topic.empty()) {
        return -1;
    }
    if (TopicMatches(topic, "front_") || TopicMatches(topic, "rear_") ||
        TopicMatches(topic, "tire_") || TopicMatches(topic, "power_") ||
        TopicMatches(topic, "ballast") || TopicMatches(topic, "brake_") ||
        TopicMatches(topic, "final_") || TopicMatches(topic, "shift_")) {
        return 1;
    }
    if (topic == "circuit" || TopicMatches(topic, "weather") ||
        TopicMatches(topic, "air_") || TopicMatches(topic, "track_") ||
        TopicMatches(topic, "humidity") || TopicMatches(topic, "wind_") ||
        TopicMatches(topic, "rain_") || TopicMatches(topic, "simulation_") ||
        TopicMatches(topic, "start_") || TopicMatches(topic, "starting_")) {
        return 2;
    }
    if (TopicMatches(topic, "result")) {
        return 3;
    }
    if (TopicMatches(topic, "compare")) {
        return 4;
    }
    if (TopicMatches(topic, "import") || TopicMatches(topic, "export")) {
        return 5;
    }
    return 0;
}

void DrawGeneral() {
    SectionTitle(
        "General",
        "Apex Labs is a Formula-style setup and lap-simulation workspace. You "
        "configure a car and track, run a simulation, then inspect and compare results.");
    Topic(
        "Typical workflow",
        "Start a new configuration from the home screen, tune the car in Car Setup, "
        "set circuit and conditions in Track Setup, then run the simulation. Results "
        "shows the latest lap. Use Comparison to put two saved runs side by side, and "
        "Import / Export to move setups and runs as JSON.");
    Topic(
        "Tips (?)",
        "On Car Setup and Track Setup, circle-help icons sit next to adjustable "
        "controls. Hover for a short performance tip. Open Help jumps here and scrolls "
        "to the matching section when a topic is available.");
    Topic(
        "Settings",
        "App-wide defaults live under Settings: physics time step, telemetry spacing, "
        "units, reference lap, and where the SQLite database is stored. Car- and "
        "track-specific values stay on their setup screens.");
    Topic(
        "Saving",
        "Use Save Setup on Car or Track Setup to keep your current in-memory edits. "
        "Completed runs can be written to the database when autosave is enabled, and "
        "exported as JSON from Results or Import / Export.");
}

void DrawVehicle() {
    SectionTitle(
        "Vehicle",
        "Car Setup controls aero, tires, powertrain, chassis ballast, and brakes. "
        "The 3D viewport mirrors wing and ride-height changes while you edit.");
    Topic(
        "Aerodynamics",
        "Front and rear wing angle trade cornering grip for straight-line speed. "
        "Ride heights set floor load and rake: lower usually means more downforce and "
        "sensitivity; the floor-load readout is derived from those choices rather than "
        "set directly.");
    Topic(
        "Tires",
        "Compound chooses the grip-versus-life tradeoff. Pressures change the contact "
        "patch: lower often adds mechanical grip and heat; higher can sharpen response "
        "but reduce bite.");
    Topic(
        "Powertrain",
        "Power map picks Qualifying, Race, or Save delivery. Final drive shortens or "
        "lengthens gearing (acceleration vs top speed). Shift point keeps the engine "
        "near peak power or backs off for durability.");
    Topic(
        "Chassis & brakes",
        "Ballast adds mass but lets you bias weight front or rear. Brake bias moves "
        "locking risk between axles. Cooling ducts trade drag for thermal stability "
        "on long braking zones.");
}

void DrawTrack() {
    SectionTitle(
        "Track",
        "Track Setup chooses the circuit, weather, surface grip, and how the "
        "simulation run is staged.");
    Topic(
        "Circuit",
        "The selected course defines layout length, sectors, and the reference lap "
        "used for deltas. Saved courses from the database appear as selectable pills.");
    Topic(
        "Weather",
        "Presets fill temperature, humidity, wind, and rain together. Hotter tracks "
        "warm tires faster; rain and humidity cut grip; wind changes straight-line "
        "speed and stability.");
    Topic(
        "Surface",
        "Track state (green, rubbered-in, dusty) sets baseline grip. Roughness unsettles "
        "the car. Evolving surfaces gain grip lap by lap; static keeps every lap "
        "comparable.");
    Topic(
        "Simulation run",
        "Laps, start type (flying vs standing), and starting fuel shape the run. More "
        "fuel adds mass; standing starts emphasize launch traction; longer runs expose "
        "tire and track evolution.");
}

void DrawResults() {
    SectionTitle(
        "Results",
        "Results shows the latest simulated lap: map coloring, sector and section "
        "times, and telemetry traces.");
    Topic(
        "Reading a run",
        "The overview lists lap time, top speed, weather, and setup context. The track "
        "map can color by delta vs reference, speed, or throttle/brake. Click a section "
        "for local detail.");
    Topic(
        "Reference lap",
        "Deltas are measured against the reference chosen in Settings (for example a "
        "saved run or pole reference when available). Neutral bands hide tiny gaps so "
        "real losses stand out.");
    Topic(
        "Telemetry",
        "Charts follow the channel you select (speed, throttle, brake, tire temp). "
        "Sample spacing from Settings controls how dense the stored points are.");
    Topic(
        "Next steps",
        "Export JSON to share the run, open Comparison to stack it against another "
        "result, or return to setup and re-run after changes. Physics re-runs require "
        "the simulation engine to be connected.");
}

void DrawComparison() {
    SectionTitle(
        "Comparison",
        "Comparison puts two saved runs side by side so you can see where time was "
        "won or lost.");
    Topic(
        "Picking runs",
        "Choose run A and run B from history. Prefer the same circuit when you want a "
        "clean setup delta; mixed tracks are still useful for broader checks.");
    Topic(
        "What to look for",
        "Compare lap and sector times, top speed, and speed traces along the lap. "
        "Setup summaries highlight aero, tire, and ballast differences that explain "
        "the gap.");
    Topic(
        "Units",
        "Speed and temperature labels follow Settings. Changing units updates the "
        "display without rewriting stored run data.");
}

void DrawImportExport() {
    SectionTitle(
        "Import / Export",
        "Move cars, tracks, and runs as JSON files, and browse activity from this "
        "session.");
    Topic(
        "Export",
        "Export the current car setup, track setup, or a run to the configured export "
        "folder. Run exports can optionally include telemetry when that Settings option "
        "is enabled.");
    Topic(
        "Import",
        "Import JSON through the file picker or by dropping a file on the window. "
        "Compatible car and track files update the live setup; run files can be opened "
        "into Results when parsing succeeds.");
    Topic(
        "Database",
        "The SQLite database (path in Settings) stores reusable cars, courses, and run "
        "history. Autosave writes completed simulations there so Comparison and Import "
        "history stay populated.");
    Topic(
        "File tips",
        "Keep exports versioned with clear names. Floor load on cars is recomputed from "
        "wings and ride heights on load, even if an older file stored a separate value.");
}

}  // namespace

void DrawHelpScreen(App& app) {
    DrawTopNav(app, "Help");

    static int active_section = 0;
    static int scroll_to = -1;
    static std::string last_topic;

    if (app.help_topic != last_topic) {
        last_topic = app.help_topic;
        const int mapped = SectionForTopic(app.help_topic);
        if (mapped >= 0) {
            active_section = mapped;
            scroll_to = mapped;
        }
    }

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(32.0F, 24.0F));
    ImGui::BeginChild(
        "##help",
        ImVec2(0.0F, 0.0F),
        ImGuiChildFlags_AlwaysUseWindowPadding);
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    const float width = ImGui::GetContentRegionAvail().x;

    {
        const ImVec2 header = ImGui::GetCursorScreenPos();
        ui::TextAt(draw_list, header, Face::SpaceBold, 28.0F, app::kText, "Help");
        ui::TextAt(
            draw_list,
            ImVec2(header.x, header.y + 40.0F),
            Face::PlexRegular,
            13.0F,
            app::kMuted,
            "Guides for setup, results, and sharing files. Use the tips on Car and "
            "Track Setup for quick context.");
        ImGui::Dummy(ImVec2(0.0F, 56.0F));
    }
    ui::Space(20.0F);

    const ImVec2 body = ImGui::GetCursorScreenPos();
    const float nav_w = 240.0F;
    const float gap = 20.0F;
    const float groups_w = width - nav_w - gap;
    const float scroll_y = ImGui::GetScrollY();
    const float content_top = ImGui::GetWindowPos().y;
    float section_top[kSectionCount] = {};

    ImGui::SetCursorScreenPos(ImVec2(body.x + nav_w + gap, body.y));
    ImGui::BeginGroup();
    {
        section_top[0] = ImGui::GetCursorScreenPos().y;
        BeginHelpGroup("##help_general", groups_w);
        DrawGeneral();
        EndHelpGroup();
        ui::Space(16.0F);

        section_top[1] = ImGui::GetCursorScreenPos().y;
        BeginHelpGroup("##help_vehicle", groups_w);
        DrawVehicle();
        EndHelpGroup();
        ui::Space(16.0F);

        section_top[2] = ImGui::GetCursorScreenPos().y;
        BeginHelpGroup("##help_track", groups_w);
        DrawTrack();
        EndHelpGroup();
        ui::Space(16.0F);

        section_top[3] = ImGui::GetCursorScreenPos().y;
        BeginHelpGroup("##help_results", groups_w);
        DrawResults();
        EndHelpGroup();
        ui::Space(16.0F);

        section_top[4] = ImGui::GetCursorScreenPos().y;
        BeginHelpGroup("##help_compare", groups_w);
        DrawComparison();
        EndHelpGroup();
        ui::Space(16.0F);

        section_top[5] = ImGui::GetCursorScreenPos().y;
        BeginHelpGroup("##help_import", groups_w);
        DrawImportExport();
        EndHelpGroup();
        ui::Space(24.0F);
    }
    ImGui::EndGroup();

    {
        int current = 0;
        const float marker = content_top + 80.0F;
        for (int i = 0; i < kSectionCount; ++i) {
            if (section_top[i] <= marker) {
                current = i;
            }
        }
        if (scroll_to < 0) {
            active_section = current;
        }
    }

    {
        const float sticky = std::max(body.y, content_top + 24.0F);
        ImGui::SetCursorScreenPos(ImVec2(body.x, sticky));
        const float item_h =
            10.0F * 2.0F + LineHeight(Face::PlexSemiBold, 14.0F);
        const float nav_h =
            12.0F * 2.0F + item_h * static_cast<float>(kSectionCount) +
            4.0F * static_cast<float>(kSectionCount - 1);
        const ImVec2 nav = ImGui::GetCursorScreenPos();
        draw_list = ImGui::GetWindowDrawList();
        draw_list->AddRectFilled(
            nav,
            ImVec2(nav.x + nav_w, nav.y + nav_h),
            app::kCard,
            12.0F);
        draw_list->AddRect(
            nav,
            ImVec2(nav.x + nav_w, nav.y + nav_h),
            app::kCardBorder,
            12.0F);
        for (int i = 0; i < kSectionCount; ++i) {
            const ImVec2 item(
                nav.x + 12.0F,
                nav.y + 12.0F + static_cast<float>(i) * (item_h + 4.0F));
            ImGui::SetCursorScreenPos(item);
            ImGui::PushID(i);
            bool hovered = false;
            if (ui::HitArea("##nav", ImVec2(nav_w - 24.0F, item_h), &hovered)) {
                scroll_to = i;
                active_section = i;
            }
            ui::SetHandCursorIfHovered();
            ImGui::PopID();
            const bool selected = active_section == i;
            if (selected || hovered) {
                draw_list->AddRectFilled(
                    item,
                    ImVec2(item.x + nav_w - 24.0F, item.y + item_h),
                    app::kRaised,
                    8.0F);
            }
            if (selected) {
                draw_list->AddRectFilled(
                    ImVec2(item.x + 12.0F, item.y + item_h * 0.5F - 8.0F),
                    ImVec2(item.x + 15.0F, item.y + item_h * 0.5F + 8.0F),
                    kRed,
                    2.0F);
            }
            ui::TextAt(
                draw_list,
                ImVec2(item.x + 25.0F, item.y + 10.0F),
                selected ? Face::PlexSemiBold : Face::SpaceMedium,
                14.0F,
                selected ? app::kText
                         : (hovered ? app::kTextSoft : app::kMuted),
                kNav[i]);
        }
    }

    if (scroll_to >= 0) {
        float target =
            scroll_y + (section_top[scroll_to] - content_top) - 24.0F;
        target = std::clamp(target, 0.0F, ImGui::GetScrollMaxY());
        const float y = ImGui::GetScrollY();
        float next =
            y + (target - y) * std::min(1.0F, ImGui::GetIO().DeltaTime * 14.0F);
        if (std::fabs(target - next) < 1.0F) {
            next = target;
            scroll_to = -1;
        }
        ImGui::SetScrollY(next);
    }

    ImGui::EndChild();
    ImGui::PopStyleVar();
}
