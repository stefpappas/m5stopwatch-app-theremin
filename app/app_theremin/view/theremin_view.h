/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "theremin_scene.h"
#include <array>
#include <cstdint>
#include <mooncake_ui/render/compositor.h>
#include <mooncake_ui/render/software_rasterizer.h>
#include <vector>

namespace view {

enum ThereminAction : int {
    kThereminNone       = -1,
    kThereminPlay       = 1,
    kThereminGlide      = 2,
    kThereminCalib      = 3,
    kThereminCalibLong  = 4,
    kThereminScale      = 5,
    kThereminScaleLong  = 6,
    kThereminTof        = 7,
};

class ThereminView {
public:
    ThereminView();

    /** @brief push the UI state and poll touch; returns a pending action (or kThereminNone) */
    int update(const ThereminScene& scene);

private:
    static constexpr int16_t StripRows = 16;

    void render(const ThereminScene& scene);
    int hit_test(int x, int y) const;

    bool _touch_down      = false;
    int _touch_action     = kThereminNone;
    bool _long_fired      = false;
    uint32_t _touch_start = 0;
    int _pending_action   = kThereminNone;
    bool _drawn_valid     = false;
    ThereminScene _drawn{};

    const mcui::render::DisplayCaps _caps;
    std::vector<uint16_t> _strip;
    std::array<mcui::render::DrawCmd, ThereminSceneCommands> _commands{};
    std::array<mcui::render::DrawCmd, ThereminSceneCommands> _previous{};
    mcui::render::DisplayList _list;
    mcui::render::SoftwareRasterizer _rasterizer;
    mcui::render::Compositor _compositor;
};

}  // namespace view
