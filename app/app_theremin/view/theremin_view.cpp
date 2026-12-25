/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#include "theremin_view.h"
#include <hal/hal.h>

namespace {

constexpr auto BackgroundColor = mcui::render::Color::FromHex(0x000000);

bool same_scene(const view::ThereminScene& a, const view::ThereminScene& b)
{
    return std::strcmp(a.note, b.note) == 0 && std::strcmp(a.freq, b.freq) == 0 &&
           std::strcmp(a.tilt, b.tilt) == 0 && std::strcmp(a.glide, b.glide) == 0 &&
           std::strcmp(a.scale, b.scale) == 0 && std::strcmp(a.calib, b.calib) == 0 &&
           a.ladder_total == b.ladder_total && a.ladder_index == b.ladder_index &&
           a.playing == b.playing && a.tof_enabled == b.tof_enabled &&
           std::strcmp(a.tof, b.tof) == 0;
}

}  // namespace

namespace view {

ThereminView::ThereminView()
    : _caps(GetHAL().getMooncakeDisplay().Caps()),
      _strip(_caps.width * StripRows),
      _list(_commands.data(), _commands.size()),
      _compositor(GetHAL().getMooncakeDisplay(), _rasterizer,
                  {.mode              = mcui::render::RenderMode::kPartialStrip,
                   .primary_surface   = {_strip.data(), _caps.width, StripRows, _caps.width, _caps.format},
                   .prev_cmd_storage  = _previous.data(),
                   .prev_cmd_capacity = _previous.size(),
                   .clear_color       = BackgroundColor})
{
}

int ThereminView::update(const ThereminScene& scene)
{
    if (GetHAL().refreshMooncakeFrameIfNeeded(_compositor)) {
        _touch_down  = false;
        _drawn_valid = false;
    }

    const mcui::render::Rect screen{0, 0, _caps.width, _caps.height};
    const uint32_t now = GetHAL().millis();
    const auto touch   = GetHAL().getTouchPoint();
    const bool down =
        touch.num > 0 && screen.Contains({int16_t(touch.x), int16_t(touch.y), 1, 1});

    if (down && !_touch_down) {
        _touch_action = hit_test(touch.x, touch.y);
        _touch_start  = now;
        _long_fired   = false;
    } else if (down && _touch_down) {
        if (!_long_fired && (_touch_action == kThereminCalib || _touch_action == kThereminScale) &&
            now - _touch_start >= 600) {
            _pending_action =
                (_touch_action == kThereminCalib) ? kThereminCalibLong : kThereminScaleLong;
            _long_fired = true;
        }
    } else if (!down && _touch_down) {
        if (!_long_fired && _touch_action != kThereminNone) {
            _pending_action = _touch_action;
        }
        _touch_action = kThereminNone;
        _long_fired   = false;
    }
    _touch_down = down;

    if (!_drawn_valid || !same_scene(scene, _drawn)) {
        render(scene);
        _drawn       = scene;
        _drawn_valid = true;
    }

    const int action = _pending_action;
    _pending_action  = kThereminNone;
    return action;
}

int ThereminView::hit_test(int x, int y) const
{
    const int cx = int(_caps.width) / 2;
    const int cy = int(_caps.height) / 2;
    const auto in_rect = [](int px, int py, int x0, int y0, int w, int h) {
        return px >= x0 && px < x0 + w && py >= y0 && py < y0 + h;
    };

    if (in_rect(x, y, cx - 95, 21, 190, 34)) return kThereminTof;

    const int dx = x - cx;
    const int dy = y - (cy + 78);
    if (dx * dx + dy * dy <= 56 * 56) {
        return kThereminPlay;
    }
    if (in_rect(x, y, cx - 73 - 70, cy + 152 - 16, 140, 32)) return kThereminCalib;
    if (in_rect(x, y, cx - 70, cy + 190 - 16, 140, 32)) return kThereminGlide;
    if (in_rect(x, y, cx + 73 - 70, cy + 152 - 16, 140, 32)) return kThereminScale;
    return kThereminNone;
}

void ThereminView::render(const ThereminScene& scene)
{
    const mcui::render::Rect screen{0, 0, _caps.width, _caps.height};
    _list.Clear();
    mcui::render::Canvas canvas(_list, screen);
    draw_theremin_scene(canvas, screen, scene);
    _compositor.RenderFrame(_list);
}

}  // namespace view
