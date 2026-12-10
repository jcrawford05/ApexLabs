// Reusable drawing helpers for migrated desktop screens.
// Adapted from ApexLabsDevSpace at commit c0998baaf04bb2bc3c53ec999eb4e05d6ab141f0.
#pragma once

#include "imgui.h"
#include "theme.h"

namespace ui {

using theme::Face;

ImVec2 TextSize(Face face, float size, const char* text);
void Text(Face face, float size, ImU32 color, const char* text);
void TextAt(
    ImDrawList* draw_list,
    ImVec2 position,
    Face face,
    float size,
    ImU32 color,
    const char* text);
void TextWrapped(
    Face face,
    float size,
    ImU32 color,
    const char* text,
    float wrap_width = 0.0F);
void KeyValue(
    const char* key,
    const char* value,
    ImU32 value_color,
    Face key_face,
    float key_size,
    Face value_face,
    float value_size,
    ImU32 key_color);

void Space(float height);
void Divider(ImU32 color, float thickness = 1.0F);
void BeginCard(
    const char* id,
    ImU32 background,
    ImU32 border,
    float rounding,
    ImVec2 padding,
    float width = 0.0F);
void EndCard();

void IconPlus(ImDrawList* draw_list, ImVec2 center, float size, ImU32 color);
void IconImport(ImDrawList* draw_list, ImVec2 center, float size, ImU32 color);
void IconSwap(ImDrawList* draw_list, ImVec2 center, float size, ImU32 color);
void IconArrowRight(
    ImDrawList* draw_list,
    ImVec2 center,
    float size,
    ImU32 color,
    float thickness = 2.0F);
void IconWeather(
    ImDrawList* draw_list,
    ImVec2 top_left,
    float scale,
    bool rain);
void IconClose(ImDrawList* draw_list, ImVec2 center, float size, ImU32 color);
void IconChevronDown(
    ImDrawList* draw_list, ImVec2 center, float size, ImU32 color);
// Draws Lucide circle-help centered in a square of `size` CSS pixels.
void IconHelpCircle(
    ImDrawList* draw_list,
    ImVec2 top_left,
    float size,
    ImU32 color);

struct PillStyle {
    float pad_x = 10.0F;
    float pad_y = 6.0F;
    float rounding = 7.0F;
    float font_size = 10.0F;
};

bool Pill(
    const char* id,
    const char* label,
    bool selected,
    PillStyle style = {},
    bool enabled = true);
bool CategoryCard(
    const char* id,
    const char* title,
    const char* subtitle,
    bool selected,
    float width);
bool SetupSlider(
    const char* id,
    const char* label,
    float* value,
    float min,
    float max,
    const char* value_fmt,
    const char* min_label,
    const char* max_label,
    bool compact = false,
    float step = 0.0F,
    bool* out_interacted = nullptr,
    const char* tip = nullptr,
    bool* out_open_help = nullptr);
void SectionLabel(
    const char* text,
    const char* tip = nullptr,
    bool* out_open_help = nullptr);

// Circle "?" control. Hover shows `tip`; clicking "Open Help" returns true.
bool HelpTip(const char* id, const char* tip);
bool BigRedButton(const char* id, const char* label, ImVec2 size);
bool BigOutlineButton(const char* id, const char* label, ImVec2 size);

// ---- "App" palette widgets (Results, and later Settings) ---------------------
enum class ButtonKind { Primary, Outline, Danger, Subtle };
bool Button(
    const char* id,
    const char* label,
    ButtonKind kind,
    float font_size = 14.0F,
    float pad_x = 16.0F,
    float pad_y = 10.0F);
bool Chip(const char* id, const char* label, bool selected);
bool Segmented(
    const char* id,
    const char* const* items,
    int count,
    int* selected);
bool Toggle(const char* id, bool* value);
bool Dropdown(
    const char* id,
    const char* const* items,
    int count,
    int* selected,
    float width);
bool NumberInput(
    const char* id,
    float* value,
    const char* fmt,
    const char* unit,
    float width,
    float min,
    float max);
bool TickSlider(
    const char* id,
    float* value,
    float min,
    float max,
    int ticks,
    float width,
    float step);
void StatusDot(ImDrawList* draw_list, ImVec2 center, float radius, ImU32 color);
void Badge(const char* text, ImU32 color);

bool HitArea(
    const char* id,
    ImVec2 size,
    bool* hovered = nullptr,
    bool* held = nullptr);
void SetHandCursorIfHovered();

}  // namespace ui
