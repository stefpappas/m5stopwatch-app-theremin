/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include "view/theremin_view.h"
#include "../common/tof/tof_sensor.h"
#include <apps/common/key_manager/key_manager.h>
#include <mooncake.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <atomic>
#include <memory>

/**
 * Theremin - a wrist theremin.
 *
 * Hold play, then tilt the arm: the note follows the tilt away from the pose calibrated with
 * the arm relaxed, snapped to a musical scale and glided into with a short portamento.
 */
class AppTheremin : public mooncake::AppAbility {
public:
    AppTheremin();

    void onCreate() override;
    void onOpen() override;
    void onRunning() override;
    void onClose() override;

private:
    static constexpr const char* k_tag = "Theremin";

    static constexpr float k_tilt_full_deg = 85.0f;
    static constexpr float k_mod_full_deg  = 45.0f;
    static constexpr int k_scale_notes     = 2;

    void update_ui(bool force);
    void calibrate();
    void sample_imu();
    void change_scale();
    void apply_action(int action);

    static void synth_task(void* arg);
    void synth_loop();

    TofSensor _tof;
    bool _tof_enabled = false;
    bool _tof_ok      = false;
    int _tof_mm       = 0;
    bool _tof_valid   = false;
    uint32_t _tof_last_valid_ms = 0;
    int _tof_hist[5]  = {};
    int _tof_hist_idx = 0;
    int _tof_hist_count = 0;
    float _tof_filt   = 0.0f;
    bool _tof_filt_init = false;

    std::unique_ptr<input::KeyManager> _key_manager;
    std::unique_ptr<view::ThereminView> _view;
    view::ThereminScene _scene;

    // gesture state (written by the sampler, read by the synth)
    std::atomic<float> _glide_rate{90.0f};
    std::atomic<float> _mod_up{0.0f};
    std::atomic<float> _mod_down{0.0f};
    std::atomic<float> _target_freq{261.63f};
    std::atomic<bool> _playing{false};
    std::atomic<bool> _quit{false};
    std::atomic<bool> _synth_running{false};

    float _ax1[3] = {1.0f, 0.0f, 0.0f};
    float _ax2[3] = {0.0f, 1.0f, 0.0f};
    bool _axes_ready    = false;
    bool _axis_swap     = false;
    int _mode           = 0;  // 0 normal, 1 sign flipped, 2 axes swapped
    float _n0[3]        = {0.0f, 0.0f, 1.0f};
    float _lp[3]        = {0.0f, 0.0f, 1.0f};
    bool _neutral_ready = false;
    int _scale_index    = 0;
    int _glide_index    = 2;
    int _note_index     = 0;
    float _tilt_deg     = 0.0f;
    float _tilt_vert_deg = 0.0f;
    float _cal_sum[3]   = {0.0f, 0.0f, 0.0f};
    int _cal_count      = 0;
    int _last_index     = -1;
    int _last_scale     = -1;
    bool _last_playing  = false;

    uint32_t _last_sample = 0;
    uint32_t _last_ui     = 0;
    uint32_t _last_log    = 0;
};
