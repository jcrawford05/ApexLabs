#include "widgets.h"

#include <algorithm>
#include <string>
#include <cfloat>
#include <cmath>
#include <cstdio>

namespace ui {

namespace {

ImU32 Lighten(ImU32 color, float amount) {
    ImVec4 value = ImGui::ColorConvertU32ToFloat4(color);
    value.x += (1.0F - value.x) * amount;
    value.y += (1.0F - value.y) * amount;
    value.z += (1.0F - value.z) * amount;
    return ImGui::ColorConvertFloat4ToU32(value);
}

ImU32 WithAlpha(ImU32 color, float alpha) {
    ImVec4 value = ImGui::ColorConvertU32ToFloat4(color);
    value.w *= alpha;
    return ImGui::ColorConvertFloat4ToU32(value);
}

ImDrawList* DrawList() {
    return ImGui::GetWindowDrawList();
}

}  // namespace

ImVec2 TextSize(Face face, float size, const char* text) {
    return theme::Font(face, size)->CalcTextSizeA(
        theme::LineHeight(face, size), FLT_MAX, 0.0F, text);
}

void TextAt(
    ImDrawList* draw_list,
    ImVec2 position,
    Face face,
    float size,
    ImU32 color,
    const char* text) {
    draw_list->AddText(
        theme::Font(face, size),
        theme::LineHeight(face, size),
        position,
        color,
        text);
}

void Text(Face face, float size, ImU32 color, const char* text) {
    const ImVec2 measured = TextSize(face, size, text);
    TextAt(DrawList(), ImGui::GetCursorScreenPos(), face, size, color, text);
    ImGui::Dummy(measured);
}

void TextWrapped(
    Face face,
    float size,
    ImU32 color,
    const char* text,
    float wrap_width) {
    if (wrap_width <= 0.0F) {
        wrap_width = ImGui::GetContentRegionAvail().x;
    }
    ImFont* font = theme::Font(face, size);
    const float line_height = theme::LineHeight(face, size);
    const ImVec2 measured =
        font->CalcTextSizeA(line_height, FLT_MAX, wrap_width, text);
    DrawList()->AddText(
        font,
        line_height,
        ImGui::GetCursorScreenPos(),
        color,
        text,
        nullptr,
        wrap_width);
    ImGui::Dummy(ImVec2(wrap_width, measured.y));
}

void KeyValue(
    const char* key,
    const char* value,
    ImU32 value_color,
    Face key_face,
    float key_size,
    Face value_face,
    float value_size,
    ImU32 key_color) {
    const ImVec2 key_size_px = TextSize(key_face, key_size, key);
    const ImVec2 value_size_px = TextSize(value_face, value_size, value);
    const float height = std::max(key_size_px.y, value_size_px.y);
    const ImVec2 position = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    TextAt(
        DrawList(),
        ImVec2(position.x, position.y + (height - key_size_px.y) * 0.5F),
        key_face,
        key_size,
        key_color,
        key);
    TextAt(
        DrawList(),
        ImVec2(
            position.x + width - value_size_px.x,
            position.y + (height - value_size_px.y) * 0.5F),
        value_face,
        value_size,
        value_color,
        value);
    ImGui::Dummy(ImVec2(width, height));
}

void Space(float height) {
    ImGui::Dummy(ImVec2(0.0F, height));
}

void Divider(ImU32 color, float thickness) {
    const ImVec2 position = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    DrawList()->AddRectFilled(
        position,
        ImVec2(position.x + width, position.y + thickness),
        color);
    ImGui::Dummy(ImVec2(width, thickness));
}

void BeginCard(
    const char* id,
    ImU32 background,
    ImU32 border,
    float rounding,
    ImVec2 padding,
    float width) {
    if (width <= 0.0F) {
        width = ImGui::GetContentRegionAvail().x;
    }
    ImGui::PushStyleColor(ImGuiCol_ChildBg, background);
    ImGui::PushStyleColor(ImGuiCol_Border, border);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, rounding);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, border ? 1.0F : 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, padding);
    ImGui::BeginChild(
        id,
        ImVec2(width, 0.0F),
        ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding |
            (border ? ImGuiChildFlags_Borders : 0),
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
}

void EndCard() {
    ImGui::EndChild();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
}

void IconPlus(ImDrawList* draw_list, ImVec2 center, float size, ImU32 color) {
    const float half = size * 0.5F;
    draw_list->AddLine(
        ImVec2(center.x - half, center.y),
        ImVec2(center.x + half, center.y),
        color,
        2.0F);
    draw_list->AddLine(
        ImVec2(center.x, center.y - half),
        ImVec2(center.x, center.y + half),
        color,
        2.0F);
}

void IconImport(ImDrawList* draw_list, ImVec2 center, float size, ImU32 color) {
    const float half = size * 0.5F;
    draw_list->AddLine(
        ImVec2(center.x - half * 0.7F, center.y - half),
        ImVec2(center.x + half * 0.7F, center.y - half),
        color,
        1.6F);
    draw_list->AddLine(
        ImVec2(center.x, center.y - half * 0.65F),
        ImVec2(center.x, center.y + half),
        color,
        1.6F);
    draw_list->AddLine(
        ImVec2(center.x, center.y - half * 0.65F),
        ImVec2(center.x - half * 0.45F, center.y - half * 0.2F),
        color,
        1.6F);
    draw_list->AddLine(
        ImVec2(center.x, center.y - half * 0.65F),
        ImVec2(center.x + half * 0.45F, center.y - half * 0.2F),
        color,
        1.6F);
}

void IconSwap(ImDrawList* draw_list, ImVec2 center, float size, ImU32 color) {
    const float half = size * 0.5F;
    const float upper = center.y - half * 0.35F;
    const float lower = center.y + half * 0.35F;
    draw_list->AddLine(
        ImVec2(center.x - half, upper),
        ImVec2(center.x + half, upper),
        color,
        1.6F);
    draw_list->AddLine(
        ImVec2(center.x + half, upper),
        ImVec2(center.x + half * 0.55F, upper - half * 0.4F),
        color,
        1.6F);
    draw_list->AddLine(
        ImVec2(center.x - half, lower),
        ImVec2(center.x + half, lower),
        color,
        1.6F);
    draw_list->AddLine(
        ImVec2(center.x - half, lower),
        ImVec2(center.x - half * 0.55F, lower + half * 0.4F),
        color,
        1.6F);
}

void IconArrowRight(
    ImDrawList* draw_list,
    ImVec2 center,
    float size,
    ImU32 color,
    float thickness) {
    const float half = size * 0.5F;
    draw_list->AddLine(
        ImVec2(center.x - half, center.y),
        ImVec2(center.x + half, center.y),
        color,
        thickness);
    draw_list->AddLine(
        ImVec2(center.x + half, center.y),
        ImVec2(center.x + half * 0.25F, center.y - half * 0.7F),
        color,
        thickness);
    draw_list->AddLine(
        ImVec2(center.x + half, center.y),
        ImVec2(center.x + half * 0.25F, center.y + half * 0.7F),
        color,
        thickness);
}

void IconWeather(
    ImDrawList* draw_list,
    ImVec2 top_left,
    float scale,
    bool rain) {
    auto Point = [&](float x, float y) {
        return ImVec2(top_left.x + x * scale, top_left.y + y * scale);
    };
    const ImU32 sun = theme::kRed;
    const ImU32 cloud = theme::Hex(0xB8BCC4);
    const ImU32 background = theme::setup::kMap;
    const ImVec2 sun_center = Point(30.0F, 28.0F);
    for (int i = 0; i < 8; ++i) {
        const float angle = i * 3.14159265F / 4.0F;
        const ImVec2 direction(std::cos(angle), std::sin(angle));
        draw_list->AddLine(
            ImVec2(
                sun_center.x + direction.x * 15.0F * scale,
                sun_center.y + direction.y * 15.0F * scale),
            ImVec2(
                sun_center.x + direction.x * 21.0F * scale,
                sun_center.y + direction.y * 21.0F * scale),
            sun,
            2.0F * scale);
    }
    draw_list->AddCircle(sun_center, 11.0F * scale, sun, 32, 2.0F * scale);

    struct Blob {
        float x;
        float y;
        float radius;
    };
    const Blob blobs[] = {
        {44.0F, 50.0F, 11.0F},
        {58.0F, 38.0F, 16.0F},
        {76.0F, 44.0F, 13.0F},
        {86.0F, 54.0F, 10.0F},
    };
    constexpr float kOutline = 2.0F;
    for (const Blob& blob : blobs) {
        draw_list->AddCircleFilled(
            Point(blob.x, blob.y),
            (blob.radius + kOutline) * scale,
            cloud,
            40);
    }
    draw_list->AddRectFilled(
        Point(44.0F, 50.0F - kOutline),
        Point(86.0F, 64.0F + kOutline),
        cloud,
        10.0F * scale);
    for (const Blob& blob : blobs) {
        draw_list->AddCircleFilled(
            Point(blob.x, blob.y),
            blob.radius * scale,
            background,
            40);
    }
    draw_list->AddRectFilled(
        Point(44.0F, 50.0F),
        Point(86.0F, 64.0F),
        background,
        8.0F * scale);
    if (rain) {
        for (int i = 0; i < 4; ++i) {
            const float x = 52.0F + i * 9.0F;
            draw_list->AddLine(
                Point(x, 68.0F),
                Point(x - 3.0F, 76.0F),
                theme::Hex(0x6FA8FF),
                2.0F * scale);
        }
    }
}

void IconClose(ImDrawList* draw_list, ImVec2 center, float size, ImU32 color) {
    const float half = size * 0.5F;
    draw_list->AddLine(
        ImVec2(center.x - half, center.y - half),
        ImVec2(center.x + half, center.y + half),
        color,
        1.4F);
    draw_list->AddLine(
        ImVec2(center.x - half, center.y + half),
        ImVec2(center.x + half, center.y - half),
        color,
        1.4F);
}

void IconChevronDown(
    ImDrawList* draw_list, ImVec2 center, float size, ImU32 color) {
    const float half = size * 0.5F;
    draw_list->AddTriangleFilled(
        ImVec2(center.x - half, center.y - half * 0.45F),
        ImVec2(center.x + half, center.y - half * 0.45F),
        ImVec2(center.x, center.y + half * 0.55F),
        color);
}

void IconHelpCircle(
    ImDrawList* draw_list,
    ImVec2 top_left,
    float size,
    ImU32 color) {
    ImFont* font = theme::Font(Face::Lucide, size);
    const float line_height = theme::LineHeight(Face::Lucide, size);
    const ImVec2 glyph_size =
        font->CalcTextSizeA(line_height, FLT_MAX, 0.0F, theme::kIconCircleHelp);
    draw_list->AddText(
        font,
        line_height,
        ImVec2(
            top_left.x + (size - glyph_size.x) * 0.5F,
            top_left.y + (size - glyph_size.y) * 0.5F),
        color,
        theme::kIconCircleHelp);
}

bool HelpTip(const char* id, const char* tip) {
    if (!tip || tip[0] == '\0') {
        return false;
    }

    constexpr float kIconSize = 14.0F;
    ImGui::PushID(id);
    const ImVec2 position = ImGui::GetCursorScreenPos();
    bool hovered = false;
    HitArea("##icon", ImVec2(kIconSize, kIconSize), &hovered);
    SetHandCursorIfHovered();

    IconHelpCircle(
        DrawList(),
        position,
        kIconSize,
        hovered ? theme::kRed : theme::setup::kMuted2);

    ImGuiStorage* storage = ImGui::GetStateStorage();
    const ImGuiID open_id = ImGui::GetID("tip_open");
    bool open = storage->GetBool(open_id, false) || hovered;

    bool open_help = false;
    if (open) {
        constexpr float kTipWidth = 248.0F;
        // Keep a tiny overlap so the cursor can move from the icon into the tip
        // without crossing a dead zone that closes the popup.
        ImGui::SetNextWindowPos(
            ImVec2(position.x, position.y + kIconSize - 2.0F),
            ImGuiCond_Always);
        ImGui::SetNextWindowSizeConstraints(
            ImVec2(kTipWidth, 0.0F),
            ImVec2(kTipWidth, FLT_MAX));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0F, 10.0F));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0F);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::Hex(0x1B1D22));
        ImGui::PushStyleColor(ImGuiCol_Border, theme::Hex(0x3A3F48));
        ImGui::PushStyleColor(ImGuiCol_Text, theme::Hex(0xE8EAED));
        if (ImGui::Begin(
                "##helptip",
                nullptr,
                ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                    ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                    ImGuiWindowFlags_AlwaysAutoResize |
                    ImGuiWindowFlags_NoFocusOnAppearing)) {
            const bool tip_hovered = ImGui::IsWindowHovered(
                ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
            open = hovered || tip_hovered;

            TextWrapped(
                Face::PlexRegular,
                11.0F,
                theme::Hex(0xD5D8DE),
                tip,
                kTipWidth - 24.0F);
            Space(8.0F);

            const char* link = "Open Help";
            const ImVec2 link_size = TextSize(Face::PlexSemiBold, 12.0F, link);
            bool link_hovered = false;
            if (HitArea(
                    "##open_help",
                    ImVec2(link_size.x + 4.0F, link_size.y + 4.0F),
                    &link_hovered)) {
                open_help = true;
                open = false;
            }
            SetHandCursorIfHovered();
            {
                const ImVec2 link_pos = ImGui::GetItemRectMin();
                TextAt(
                    DrawList(),
                    ImVec2(link_pos.x + 2.0F, link_pos.y + 2.0F),
                    Face::PlexSemiBold,
                    12.0F,
                    link_hovered ? theme::kRed : theme::Hex(0x9AA3B2),
                    link);
            }
        }
        ImGui::End();
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar(3);
    }

    storage->SetBool(open_id, open && !open_help);
    ImGui::PopID();
    return open_help;
}

bool Pill(
    const char* id,
    const char* label,
    bool selected,
    PillStyle style,
    bool enabled) {
    const ImVec2 text_size = TextSize(Face::PlexSemiBold, style.font_size, label);
    const ImVec2 size(
        text_size.x + style.pad_x * 2.0F + 2.0F,
        text_size.y + style.pad_y * 2.0F + 2.0F);
    const ImVec2 position = ImGui::GetCursorScreenPos();
    bool hovered = false;
    ImGui::BeginDisabled(!enabled);
    const bool pressed = HitArea(id, size, &hovered);
    ImGui::EndDisabled();
    if (enabled) {
        SetHandCursorIfHovered();
    }

    ImU32 background =
        selected ? theme::setup::kPillActive : theme::setup::kPill;
    ImU32 border =
        selected ? theme::setup::kPillActiveBorder : theme::setup::kPillBorder;
    ImU32 text =
        selected ? theme::setup::kPillActiveText : theme::setup::kPillText;
    if (hovered && enabled && !selected) {
        border = Lighten(border, 0.12F);
        text = Lighten(text, 0.3F);
    }
    if (!enabled) {
        text = WithAlpha(text, 0.45F);
    }

    ImDrawList* draw_list = DrawList();
    draw_list->AddRectFilled(
        position,
        ImVec2(position.x + size.x, position.y + size.y),
        background,
        style.rounding);
    draw_list->AddRect(
        position,
        ImVec2(position.x + size.x, position.y + size.y),
        border,
        style.rounding);
    TextAt(
        draw_list,
        ImVec2(position.x + 1.0F + style.pad_x, position.y + 1.0F + style.pad_y),
        Face::PlexSemiBold,
        style.font_size,
        text,
        label);
    return pressed && enabled;
}

bool CategoryCard(
    const char* id,
    const char* title,
    const char* subtitle,
    bool selected,
    float width) {
    const ImVec2 size(width, 58.0F);
    const ImVec2 position = ImGui::GetCursorScreenPos();
    bool hovered = false;
    const bool pressed = HitArea(id, size, &hovered);
    SetHandCursorIfHovered();

    ImDrawList* draw_list = DrawList();
    ImU32 background = selected ? theme::setup::kCardActive : theme::setup::kCard;
    ImU32 border =
        selected ? theme::setup::kCardActiveBorder : theme::setup::kCardBorder;
    if (hovered && !selected) {
        background = Lighten(background, 0.03F);
        border = Lighten(border, 0.08F);
    }

    const ImVec2 end(position.x + size.x, position.y + size.y);
    draw_list->AddRectFilled(position, end, background, 9.0F);
    draw_list->AddRect(position, end, border, 9.0F);
    if (selected) {
        draw_list->AddRectFilled(
            ImVec2(position.x, position.y + 11.0F),
            ImVec2(position.x + 3.0F, position.y + 45.0F),
            theme::kRed,
            2.0F);
    }

    TextAt(
        draw_list,
        ImVec2(position.x + 14.0F, position.y + 12.0F),
        selected ? Face::PlexSemiBold : Face::PlexRegular,
        12.0F,
        selected ? theme::kWhite : theme::setup::kCardTitle,
        title);
    TextAt(
        draw_list,
        ImVec2(position.x + 14.0F, position.y + 31.0F),
        Face::PlexRegular,
        9.0F,
        selected ? theme::setup::kActiveSub : theme::setup::kMuted3,
        subtitle);
    return pressed;
}

bool SetupSlider(
    const char* id,
    const char* label,
    float* value,
    float min,
    float max,
    const char* value_fmt,
    const char* min_label,
    const char* max_label,
    bool compact,
    float step,
    bool* out_interacted,
    const char* tip,
    bool* out_open_help) {
    const float label_size = compact ? 10.0F : 11.0F;
    const float bar_height = compact ? 5.0F : 6.0F;
    const float gap = compact ? 4.0F : 5.0F;
    const float hit_pad = 8.0F;
    const float width = ImGui::GetContentRegionAvail().x;

    char buffer[48];
    std::snprintf(buffer, sizeof(buffer), value_fmt, *value);

    ImGui::PushID(id);
    if (tip && tip[0] != '\0') {
        constexpr float kTipIcon = 14.0F;
        const ImVec2 key_size_px = TextSize(Face::PlexRegular, label_size, label);
        const ImVec2 value_size_px =
            TextSize(Face::PlexSemiBold, label_size, buffer);
        const float height =
            std::max(key_size_px.y, std::max(value_size_px.y, kTipIcon));
        const ImVec2 position = ImGui::GetCursorScreenPos();
        TextAt(
            DrawList(),
            ImVec2(position.x, position.y + (height - key_size_px.y) * 0.5F),
            Face::PlexRegular,
            label_size,
            theme::setup::kLabel,
            label);
        ImGui::SetCursorScreenPos(ImVec2(
            position.x + key_size_px.x + 6.0F,
            position.y + (height - kTipIcon) * 0.5F));
        const bool open_help = HelpTip("##tip", tip);
        if (out_open_help && open_help) {
            *out_open_help = true;
        }
        TextAt(
            DrawList(),
            ImVec2(
                position.x + width - value_size_px.x,
                position.y + (height - value_size_px.y) * 0.5F),
            Face::PlexSemiBold,
            label_size,
            theme::setup::kValue,
            buffer);
        ImGui::SetCursorScreenPos(position);
        ImGui::Dummy(ImVec2(width, height));
    } else {
        KeyValue(
            label,
            buffer,
            theme::setup::kValue,
            Face::PlexRegular,
            label_size,
            Face::PlexSemiBold,
            label_size,
            theme::setup::kLabel);
    }
    Space(gap);

    // Hit target is centered on the visible track (not the labels beneath it).
    const ImVec2 bar = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(bar.x, bar.y - hit_pad));
    bool hovered = false;
    bool held = false;
    HitArea(
        "##bar",
        ImVec2(width, bar_height + hit_pad * 2.0F),
        &hovered,
        &held);
    if (out_interacted) {
        *out_interacted = hovered || held;
    }
    if (hovered || held) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    bool changed = false;
    if (held) {
        float t = std::clamp((ImGui::GetIO().MousePos.x - bar.x) / width, 0.0F, 1.0F);
        float next = min + t * (max - min);
        if (step > 0.0F) {
            next = std::round(next / step) * step;
        }
        next = std::clamp(next, min, max);
        if (next != *value) {
            *value = next;
            changed = true;
        }
    }

    const float t = (max > min)
        ? std::clamp((*value - min) / (max - min), 0.0F, 1.0F)
        : 0.0F;
    ImDrawList* draw_list = DrawList();
    draw_list->AddRectFilled(
        bar,
        ImVec2(bar.x + width, bar.y + bar_height),
        theme::setup::kTrack,
        3.0F);
    if (t > 0.0F) {
        draw_list->AddRectFilled(
            bar,
            ImVec2(bar.x + std::max(width * t, bar_height), bar.y + bar_height),
            theme::kRed,
            3.0F);
    }
    {
        const ImVec2 knob(bar.x + width * t, bar.y + bar_height * 0.5F);
        const float radius = held ? 7.0F : (hovered ? 6.0F : 5.0F);
        draw_list->AddCircleFilled(knob, radius, theme::kWhite, 24);
        draw_list->AddCircle(
            knob,
            radius,
            theme::kRed,
            24,
            held || hovered ? 2.0F : 1.5F);
    }

    ImGui::SetCursorScreenPos(ImVec2(bar.x, bar.y + bar_height));
    ImGui::Dummy(ImVec2(width, 0.0F));
    Space(gap);

    const ImVec2 range = ImGui::GetCursorScreenPos();
    const ImVec2 max_size = TextSize(Face::PlexRegular, 8.0F, max_label);
    TextAt(draw_list, range, Face::PlexRegular, 8.0F, theme::setup::kRange, min_label);
    TextAt(
        draw_list,
        ImVec2(range.x + width - max_size.x, range.y),
        Face::PlexRegular,
        8.0F,
        theme::setup::kRange,
        max_label);
    ImGui::Dummy(ImVec2(width, max_size.y));
    ImGui::PopID();
    return changed;
}

void SectionLabel(const char* text, const char* tip, bool* out_open_help) {
    constexpr float kTipIcon = 14.0F;
    const ImVec2 position = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const ImVec2 text_size = TextSize(Face::PlexSemiBold, 9.0F, text);
    const float height = std::max(text_size.y, tip ? kTipIcon : text_size.y);
    TextAt(
        DrawList(),
        ImVec2(position.x, position.y + (height - text_size.y) * 0.5F),
        Face::PlexSemiBold,
        9.0F,
        theme::setup::kMuted2,
        text);
    if (tip && tip[0] != '\0') {
        ImGui::SetCursorScreenPos(ImVec2(
            position.x + text_size.x + 6.0F,
            position.y + (height - kTipIcon) * 0.5F));
        ImGui::PushID(text);
        const bool open_help = HelpTip("##section_tip", tip);
        ImGui::PopID();
        if (out_open_help && open_help) {
            *out_open_help = true;
        }
    }
    ImGui::SetCursorScreenPos(position);
    ImGui::Dummy(ImVec2(width, height));
}

bool BigRedButton(const char* id, const char* label, ImVec2 size) {
    const ImVec2 position = ImGui::GetCursorScreenPos();
    bool hovered = false;
    bool held = false;
    const bool pressed = HitArea(id, size, &hovered, &held);
    SetHandCursorIfHovered();
    const ImU32 background = held
        ? theme::kRedDark
        : (hovered ? theme::Hex(0xF2160F) : theme::kRed);
    ImDrawList* draw_list = DrawList();
    draw_list->AddRectFilled(
        position,
        ImVec2(position.x + size.x, position.y + size.y),
        background,
        12.0F);
    const ImVec2 text_size = TextSize(Face::PlexSemiBold, 20.0F, label);
    TextAt(
        draw_list,
        ImVec2(
            position.x + (size.x - text_size.x) * 0.5F,
            position.y + (size.y - text_size.y) * 0.5F),
        Face::PlexSemiBold,
        20.0F,
        theme::kWhite,
        label);
    return pressed;
}

bool BigOutlineButton(const char* id, const char* label, ImVec2 size) {
    const ImVec2 position = ImGui::GetCursorScreenPos();
    bool hovered = false;
    bool held = false;
    const bool pressed = HitArea(id, size, &hovered, &held);
    SetHandCursorIfHovered();
    ImDrawList* draw_list = DrawList();
    const ImVec2 end(position.x + size.x, position.y + size.y);
    if (hovered || held) {
        draw_list->AddRectFilled(
            position,
            end,
            held ? theme::setup::kGroup : theme::setup::kSummary,
            12.0F);
    }
    draw_list->AddRect(
        position,
        end,
        hovered ? theme::Hex(0x6E7580) : theme::setup::kPanelBorder,
        12.0F,
        0,
        1.5F);
    const ImVec2 text_size = TextSize(Face::PlexSemiBold, 16.0F, label);
    TextAt(
        draw_list,
        ImVec2(
            position.x + (size.x - text_size.x) * 0.5F,
            position.y + (size.y - text_size.y) * 0.5F),
        Face::PlexSemiBold,
        16.0F,
        theme::setup::kTitle,
        label);
    return pressed;
}

bool Button(
    const char* id,
    const char* label,
    ButtonKind kind,
    float font_size,
    float pad_x,
    float pad_y) {
    const bool subtle = kind == ButtonKind::Subtle;
    const Face face = subtle ? Face::PlexSemiBold : Face::PlexSemiBold;
    const bool outlined =
        kind == ButtonKind::Outline || kind == ButtonKind::Danger;
    const ImVec2 text_size = TextSize(face, font_size, label);
    const float border = outlined ? 1.0F : 0.0F;
    const ImVec2 size(
        text_size.x + pad_x * 2.0F + border * 2.0F,
        text_size.y + pad_y * 2.0F + border * 2.0F);
    const ImVec2 position = ImGui::GetCursorScreenPos();
    bool hovered = false;
    bool held = false;
    const bool pressed = HitArea(id, size, &hovered, &held);
    SetHandCursorIfHovered();
    ImDrawList* draw_list = DrawList();
    const ImVec2 end(position.x + size.x, position.y + size.y);
    ImU32 text = theme::app::kText;
    switch (kind) {
        case ButtonKind::Primary:
            draw_list->AddRectFilled(
                position,
                end,
                held ? theme::kRedDark
                     : (hovered ? theme::Hex(0xF2160F) : theme::kRed),
                8.0F);
            break;
        case ButtonKind::Outline:
            if (hovered) {
                draw_list->AddRectFilled(
                    position, end, theme::app::kRaised, 8.0F);
            }
            draw_list->AddRect(
                position,
                end,
                hovered ? theme::Hex(0x4A4A52) : theme::app::kControlBorder,
                8.0F);
            break;
        case ButtonKind::Danger:
            if (hovered) {
                draw_list->AddRectFilled(
                    position, end, theme::Hex(0xE10600, 28), 8.0F);
            }
            draw_list->AddRect(position, end, theme::kRed, 8.0F);
            text = theme::app::kLost;
            break;
        case ButtonKind::Subtle:
            draw_list->AddRectFilled(
                position,
                end,
                hovered ? theme::Hex(0x2A2A30) : theme::app::kRaised,
                8.0F);
            text = hovered ? theme::app::kText : theme::app::kMuted;
            break;
    }
    TextAt(
        draw_list,
        ImVec2(position.x + border + pad_x, position.y + border + pad_y),
        face,
        font_size,
        text,
        label);
    return pressed;
}

bool Segmented(
    const char* id,
    const char* const* items,
    int count,
    int* selected) {
    ImGui::PushID(id);
    float widths[8] = {};
    float total = 3.0F + 3.0F + 2.0F;
    for (int i = 0; i < count && i < 8; ++i) {
        const Face face =
            (i == *selected) ? Face::PlexSemiBold : Face::SpaceMedium;
        widths[static_cast<size_t>(i)] =
            TextSize(face, 13.0F, items[i]).x + 28.0F;
        total += widths[static_cast<size_t>(i)] + (i > 0 ? 2.0F : 0.0F);
    }
    const float line_h = theme::LineHeight(Face::SpaceMedium, 13.0F);
    const float option_h = line_h + 12.0F;
    const ImVec2 position = ImGui::GetCursorScreenPos();
    const ImVec2 size(total, option_h + 8.0F);
    ImDrawList* draw_list = DrawList();
    draw_list->AddRectFilled(
        position,
        ImVec2(position.x + size.x, position.y + size.y),
        theme::app::kRaised,
        8.0F);
    draw_list->AddRect(
        position,
        ImVec2(position.x + size.x, position.y + size.y),
        theme::app::kControlBorder,
        8.0F);
    bool changed = false;
    float x = position.x + 4.0F;
    for (int i = 0; i < count && i < 8; ++i) {
        ImGui::SetCursorScreenPos(ImVec2(x, position.y + 4.0F));
        ImGui::PushID(i);
        bool hovered = false;
        if (HitArea(
                "##opt",
                ImVec2(widths[static_cast<size_t>(i)], option_h),
                &hovered) &&
            *selected != i) {
            *selected = i;
            changed = true;
        }
        SetHandCursorIfHovered();
        ImGui::PopID();
        const bool selected_option = (*selected == i);
        if (selected_option) {
            draw_list->AddRectFilled(
                ImVec2(x, position.y + 4.0F),
                ImVec2(
                    x + widths[static_cast<size_t>(i)],
                    position.y + 4.0F + option_h),
                theme::kRed,
                6.0F);
        } else if (hovered) {
            draw_list->AddRectFilled(
                ImVec2(x, position.y + 4.0F),
                ImVec2(
                    x + widths[static_cast<size_t>(i)],
                    position.y + 4.0F + option_h),
                theme::Hex(0x2A2A30),
                6.0F);
        }
        TextAt(
            draw_list,
            ImVec2(x + 14.0F, position.y + 4.0F + 6.0F),
            selected_option ? Face::PlexSemiBold : Face::SpaceMedium,
            13.0F,
            selected_option
                ? theme::kWhite
                : (hovered ? theme::app::kText : theme::app::kMuted),
            items[i]);
        x += widths[static_cast<size_t>(i)] + 2.0F;
    }
    ImGui::SetCursorScreenPos(position);
    ImGui::Dummy(size);
    ImGui::PopID();
    return changed;
}

bool Toggle(const char* id, bool* value) {
    const ImVec2 size(40.0F, 22.0F);
    const ImVec2 position = ImGui::GetCursorScreenPos();
    bool hovered = false;
    const bool pressed = HitArea(id, size, &hovered);
    SetHandCursorIfHovered();
    if (pressed) {
        *value = !*value;
    }
    ImGuiStorage* storage = ImGui::GetStateStorage();
    const ImGuiID anim_id = ImGui::GetItemID();
    float t = storage->GetFloat(anim_id, *value ? 1.0F : 0.0F);
    const float target = *value ? 1.0F : 0.0F;
    t += (target - t) * std::min(1.0F, ImGui::GetIO().DeltaTime * 18.0F);
    if (std::fabs(target - t) < 0.01F) {
        t = target;
    }
    storage->SetFloat(anim_id, t);
    ImDrawList* draw_list = DrawList();
    const ImU32 off =
        hovered ? theme::Hex(0x45454D) : theme::app::kControlBorder;
    const ImVec4 a = ImGui::ColorConvertU32ToFloat4(off);
    const ImVec4 b = ImGui::ColorConvertU32ToFloat4(theme::kRed);
    const ImVec4 mix(
        a.x + (b.x - a.x) * t,
        a.y + (b.y - a.y) * t,
        a.z + (b.z - a.z) * t,
        1.0F);
    draw_list->AddRectFilled(
        position,
        ImVec2(position.x + size.x, position.y + size.y),
        ImGui::ColorConvertFloat4ToU32(mix),
        11.0F);
    const float knob_x = position.x + 11.0F + t * 18.0F;
    draw_list->AddCircleFilled(
        ImVec2(knob_x, position.y + 11.0F), 8.0F, theme::kWhite, 24);
    return pressed;
}

namespace {
// Shortens text with a trailing ellipsis so it fits in max_width.
std::string FitText(Face face, float size, const char* text, float max_width) {
    std::string out = text;
    if (TextSize(face, size, out.c_str()).x <= max_width) {
        return out;
    }
    const char* ellipsis = "\xE2\x80\xA6";
    while (!out.empty()) {
        out.pop_back();
        // Don't leave half a UTF-8 character behind.
        while (!out.empty() && (static_cast<unsigned char>(out.back()) & 0xC0) == 0x80) {
            out.pop_back();
        }
        if (!out.empty() && (static_cast<unsigned char>(out.back()) & 0x80) != 0) {
            out.pop_back();
            continue;
        }
        while (!out.empty() && out.back() == ' ') {
            out.pop_back();
        }
        if (TextSize(face, size, (out + ellipsis).c_str()).x <= max_width) {
            break;
        }
    }
    return out + ellipsis;
}
}  // namespace

bool Dropdown(
    const char* id,
    const char* const* items,
    int count,
    int* selected,
    float width) {
    ImGui::PushID(id);
    const ImVec2 position = ImGui::GetCursorScreenPos();
    const ImVec2 size(width, 38.0F);
    bool hovered = false;
    if (HitArea("##box", size, &hovered)) {
        ImGui::OpenPopup("##list");
    }
    SetHandCursorIfHovered();
    ImDrawList* draw_list = DrawList();
    draw_list->AddRectFilled(
        position,
        ImVec2(position.x + size.x, position.y + size.y),
        hovered ? theme::Hex(0x26262C) : theme::app::kRaised,
        8.0F);
    draw_list->AddRect(
        position,
        ImVec2(position.x + size.x, position.y + size.y),
        hovered ? theme::Hex(0x4A4A52) : theme::app::kControlBorder,
        8.0F);
    const char* label =
        (*selected >= 0 && *selected < count) ? items[*selected] : "";
    // Leave room for the chevron.
    const std::string shown = FitText(Face::PlexSemiBold, 13.0F, label, size.x - 13.0F - 32.0F);
    TextAt(
        draw_list,
        ImVec2(position.x + 13.0F, position.y + 11.0F),
        Face::PlexSemiBold,
        13.0F,
        theme::app::kText,
        shown.c_str());
    IconChevronDown(
        draw_list,
        ImVec2(position.x + size.x - 16.0F, position.y + 19.0F),
        7.0F,
        theme::app::kMuted);

    bool changed = false;
    ImGui::SetNextWindowPos(ImVec2(position.x, position.y + size.y + 4.0F));
    ImGui::SetNextWindowSize(ImVec2(width, 0.0F));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4, 4));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 2));
    if (ImGui::BeginPopup("##list")) {
        for (int i = 0; i < count; ++i) {
            const ImVec2 item_pos = ImGui::GetCursorScreenPos();
            ImGui::PushID(i);
            bool item_hovered = false;
            if (HitArea("##item", ImVec2(width - 8.0F, 32.0F), &item_hovered)) {
                if (*selected != i) {
                    changed = true;
                }
                *selected = i;
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopID();
            ImDrawList* popup_draw_list = ImGui::GetWindowDrawList();
            if (item_hovered || i == *selected) {
                popup_draw_list->AddRectFilled(
                    item_pos,
                    ImVec2(item_pos.x + width - 8.0F, item_pos.y + 32.0F),
                    item_hovered ? theme::Hex(0x2E2E35) : theme::Hex(0x26262C),
                    6.0F);
            }
            if (i == *selected) {
                popup_draw_list->AddRectFilled(
                    ImVec2(item_pos.x + 4.0F, item_pos.y + 9.0F),
                    ImVec2(item_pos.x + 7.0F, item_pos.y + 23.0F),
                    theme::kRed,
                    2.0F);
            }
            TextAt(
                popup_draw_list,
                ImVec2(item_pos.x + 13.0F, item_pos.y + 8.0F),
                Face::PlexSemiBold,
                13.0F,
                theme::app::kText,
                FitText(Face::PlexSemiBold, 13.0F, items[i], width - 8.0F - 13.0F - 10.0F).c_str());
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    ImGui::SetCursorScreenPos(position);
    ImGui::Dummy(size);
    ImGui::PopID();
    return changed;
}

bool Chip(const char* id, const char* label, bool selected) {
    const ImVec2 text_size = TextSize(Face::PlexSemiBold, 12.0F, label);
    const ImVec2 size(text_size.x + 24.0F, text_size.y + 12.0F);
    const ImVec2 position = ImGui::GetCursorScreenPos();
    bool hovered = false;
    const bool pressed = HitArea(id, size, &hovered);
    SetHandCursorIfHovered();
    const ImU32 background = selected
        ? theme::kRed
        : (hovered ? theme::Hex(0x2A2A30) : theme::app::kRaised);
    const ImU32 text = selected
        ? theme::kWhite
        : (hovered ? theme::app::kText : theme::app::kMuted);
    DrawList()->AddRectFilled(
        position,
        ImVec2(position.x + size.x, position.y + size.y),
        background,
        size.y * 0.5F);
    TextAt(
        DrawList(),
        ImVec2(position.x + 12.0F, position.y + 6.0F),
        Face::PlexSemiBold,
        12.0F,
        text,
        label);
    return pressed;
}

bool NumberInput(
    const char* id,
    float* value,
    const char* fmt,
    const char* unit,
    float width,
    float min,
    float max) {
    ImGui::PushID(id);
    const ImVec2 position = ImGui::GetCursorScreenPos();
    const float height = 36.0F;
    ImDrawList* draw_list = DrawList();
    draw_list->AddRectFilled(
        position,
        ImVec2(position.x + width, position.y + height),
        theme::app::kRaised,
        8.0F);
    const ImVec2 unit_size = TextSize(Face::PlexRegular, 12.0F, unit);
    const float field_w = width - 25.0F - 8.0F - unit_size.x;

    ImGui::SetCursorScreenPos(ImVec2(position.x + 13.0F, position.y + 9.5F));
    ImGui::PushFont(theme::Font(Face::PlexSemiBold, 13.0F));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0F, 0.0F));
    ImGui::SetNextItemWidth(field_w);
    const bool changed = ImGui::InputFloat(
        "##v",
        value,
        0.0F,
        0.0F,
        fmt,
        ImGuiInputTextFlags_AutoSelectAll);
    const bool active = ImGui::IsItemActive();
    const bool hovered = ImGui::IsItemHovered();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(3);
    ImGui::PopFont();
    if (changed) {
        *value = std::clamp(*value, min, max);
    }

    const ImU32 border = active
        ? theme::kRed
        : (hovered ? theme::Hex(0x4A4A52) : theme::app::kControlBorder);
    draw_list->AddRect(
        position,
        ImVec2(position.x + width, position.y + height),
        border,
        8.0F);
    TextAt(
        draw_list,
        ImVec2(position.x + width - 12.0F - unit_size.x, position.y + 10.5F),
        Face::PlexRegular,
        12.0F,
        theme::app::kMuted,
        unit);
    ImGui::SetCursorScreenPos(position);
    ImGui::Dummy(ImVec2(width, height));
    ImGui::PopID();
    return changed;
}

bool TickSlider(
    const char* id,
    float* value,
    float min,
    float max,
    int ticks,
    float width,
    float step) {
    const ImVec2 position = ImGui::GetCursorScreenPos();
    const ImVec2 size(width, 16.0F);
    bool hovered = false;
    bool held = false;
    HitArea(id, size, &hovered, &held);
    if (hovered || held) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    const float pad = 7.0F;
    const float x0 = position.x + pad;
    const float x1 = position.x + width - pad;
    bool changed = false;
    if (held) {
        const float t = std::clamp(
            (ImGui::GetIO().MousePos.x - x0) / (x1 - x0),
            0.0F,
            1.0F);
        float next = min + t * (max - min);
        if (step > 0.0F) {
            next = std::round(next / step) * step;
        }
        next = std::clamp(next, min, max);
        if (next != *value) {
            *value = next;
            changed = true;
        }
    }
    const float t = std::clamp((*value - min) / (max - min), 0.0F, 1.0F);
    const float cy = position.y + 8.0F;
    ImDrawList* draw_list = DrawList();
    draw_list->AddRectFilled(
        ImVec2(x0, cy - 1.5F),
        ImVec2(x1, cy + 1.5F),
        theme::app::kControlBorder,
        2.0F);
    for (int i = 0; i < ticks; ++i) {
        const float tx = x0 +
            (x1 - x0) * (ticks > 1 ? static_cast<float>(i) / (ticks - 1) : 0.0F);
        draw_list->AddLine(
            ImVec2(tx, cy - 4.0F),
            ImVec2(tx, cy + 4.0F),
            theme::Hex(0x5A5A62),
            1.0F);
    }
    const float knob_x = x0 + (x1 - x0) * t;
    draw_list->AddRectFilled(
        ImVec2(x0, cy - 1.5F),
        ImVec2(knob_x, cy + 1.5F),
        theme::kRed,
        2.0F);
    draw_list->AddCircleFilled(
        ImVec2(knob_x, cy + 1.0F),
        7.5F,
        IM_COL32(0, 0, 0, 90),
        24);
    draw_list->AddCircleFilled(
        ImVec2(knob_x, cy),
        7.0F,
        hovered || held ? theme::Hex(0xFFFFFF) : theme::Hex(0xF4F4F5),
        24);
    return changed;
}

void StatusDot(ImDrawList* draw_list, ImVec2 center, float radius, ImU32 color) {
    draw_list->AddCircleFilled(center, radius, color, 16);
}

void Badge(const char* text, ImU32 color) {
    const ImVec2 text_size = TextSize(Face::PlexSemiBold, 10.0F, text);
    const ImVec2 size(text_size.x + 14.0F, text_size.y + 6.0F);
    const ImVec2 position = ImGui::GetCursorScreenPos();
    DrawList()->AddRect(
        position,
        ImVec2(position.x + size.x, position.y + size.y),
        color,
        4.0F);
    TextAt(
        DrawList(),
        ImVec2(position.x + 7.0F, position.y + 3.0F),
        Face::PlexSemiBold,
        10.0F,
        color,
        text);
    ImGui::Dummy(size);
}

bool HitArea(const char* id, ImVec2 size, bool* hovered, bool* held) {
    const bool pressed = ImGui::InvisibleButton(
        id,
        ImVec2(std::max(size.x, 1.0F), std::max(size.y, 1.0F)));
    if (hovered) {
        *hovered = ImGui::IsItemHovered();
    }
    if (held) {
        *held = ImGui::IsItemActive();
    }
    return pressed;
}

void SetHandCursorIfHovered() {
    if (ImGui::IsItemHovered()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
}

}  // namespace ui
