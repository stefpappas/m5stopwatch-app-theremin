/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <cstdint>
#include <cstring>
#include <UiMontserrat24.h>
#include <UiMontserrat28.h>
#include <mooncake_ui/render/canvas.h>

namespace view {

inline constexpr int ThereminMaxPips     = 24;
inline constexpr int ThereminSceneCommands = 48;

struct ThereminScene {
    char note[12]     = "C4";
    char freq[16]     = "262 Hz";
    char tilt[64]     = "relax the arm";
    char glide[16]    = "glide 2";
    char scale[20]    = "major pent";
    char calib[16]    = "neutral";
    int ladder_total  = 10;
    int ladder_index  = 0;
    bool playing      = false;
    char tof[24]      = "tof off";
    bool tof_enabled  = false;
};

inline void draw_theremin_scene(mcui::render::Canvas& canvas, const mcui::render::Rect& screen,
                                const ThereminScene& scene)
{
    using namespace mcui::render;

    constexpr auto Bg         = Color::FromHex(0x000000);
    constexpr auto White      = Color::FromHex(0xffffff);
    constexpr auto Dim        = Color::FromHex(0x7f8e9d);
    constexpr auto Hint       = Color::FromHex(0x5d6b7a);
    constexpr auto PipOff     = Color::FromHex(0x1b2330);
    constexpr auto PipOn      = Color::FromHex(0x54d2f0);
    constexpr auto PlayIdle   = Color::FromHex(0x17242f);
    constexpr auto PlayActive = Color::FromHex(0x1b4a3a);
    constexpr auto BorderIdle = Color::FromHex(0x2c4557);
    constexpr auto BorderOn   = Color::FromHex(0x46c08a);
    constexpr auto BtnBg      = Color::FromHex(0x121a22);
    constexpr auto BtnBorder  = Color::FromHex(0x2a3b4c);
    constexpr auto BtnText    = Color::FromHex(0xc9d6e4);

    const int cx = screen.x + screen.width / 2;
    const int cy = screen.y + screen.height / 2;

    canvas.FillRect(1, screen, Bg);

    // Top ToF enable/disable pill.
    {
        const int w = 190, h = 34;
        const int x = cx - w / 2, y = 21;
        canvas.RoundRect(13, {int16_t(x), int16_t(y), int16_t(w), int16_t(h)}, 17,
                         scene.tof_enabled ? PlayActive : BtnBg, 1,
                         scene.tof_enabled ? BorderOn : BtnBorder);
        const auto tsize = UiMontserrat24.MeasureText(scene.tof, std::strlen(scene.tof));
        canvas.Text(14, {int16_t(cx - tsize.width / 2),
                         int16_t(y + h / 2 - UiMontserrat24.line_height / 2)},
                    scene.tof, UiMontserrat24, BtnText);
    }

    const auto centered_text = [&](uint32_t id, int center_x, int top_y, const char* str,
                                   const BitmapFont& font, Color color) {
        const auto size = font.MeasureText(str, std::strlen(str));
        canvas.Text(id, {int16_t(center_x - size.width / 2), int16_t(top_y)}, str, font, color);
    };

    centered_text(2, cx, cy - 132, scene.note, UiMontserrat28, White);
    centered_text(3, cx, cy - 94, scene.freq, UiMontserrat24, Dim);

    // Ladder pips: one per note in the scale, the current note lit.
    const int total = scene.ladder_total < 1   ? 1
                      : scene.ladder_total > ThereminMaxPips ? ThereminMaxPips
                                                             : scene.ladder_total;
    constexpr int pip = 10;
    constexpr int gap = 3;
    const int span    = total * pip + (total - 1) * gap;
    const int x0      = cx - span / 2;
    const int pip_top = cy - 48;
    for (int i = 0; i < total; ++i) {
        canvas.RoundRect(40 + i, {int16_t(x0 + i * (pip + gap)), int16_t(pip_top), pip, pip}, 5,
                         i == scene.ladder_index ? PipOn : PipOff);
    }

    centered_text(4, cx, cy - 12, scene.tilt, UiMontserrat24, Hint);

    // Play / stop.
    const int play_cy = cy + 78;
    canvas.RoundRect(5, {int16_t(cx - 56), int16_t(play_cy - 56), 112, 112}, 56,
                     scene.playing ? PlayActive : PlayIdle, 2,
                     scene.playing ? BorderOn : BorderIdle);
    centered_text(6, cx, play_cy - UiMontserrat24.line_height / 2,
                  scene.playing ? "stop" : "play", UiMontserrat24, Color::FromHex(0xdce7f2));

    // Bottom buttons.
    const auto draw_button = [&](uint32_t id, int center_x, int center_y, const char* text) {
        canvas.RoundRect(id, {int16_t(center_x - 70), int16_t(center_y - 16), 140, 32}, 16, BtnBg, 1,
                         BtnBorder);
        centered_text(id + 1, center_x, center_y - UiMontserrat24.line_height / 2, text,
                      UiMontserrat24, BtnText);
    };
    draw_button(7, cx - 73, cy + 152, scene.calib);
    draw_button(9, cx, cy + 190, scene.glide);
    draw_button(11, cx + 73, cy + 152, scene.scale);
}

}  // namespace view
