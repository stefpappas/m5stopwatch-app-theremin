/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#include "app_theremin.h"

#include <icon_theremin.h>
#include <hal/hal.h>
#include <mooncake.h>
#include <mooncake_log.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace mooncake;

namespace {
float g_sine[1024];

constexpr float k_two_pi = 6.28318531f;
constexpr float k_pi     = 3.14159265f;

inline float fast_sin(float ph)
{
    return g_sine[((int)(ph * 162.97466f)) & 1023];
}

struct Scale {
    const char* name;
    int steps[12];
    int count;
};

const Scale k_scales[] = {
    {"major pent", {0, 2, 4, 7, 9}, 5},
    {"minor pent", {0, 3, 5, 7, 10}, 5},
    {"chromatic", {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}, 12},
    {"whole tone", {0, 2, 4, 6, 8, 10}, 6},
};
constexpr int k_scale_count = sizeof(k_scales) / sizeof(k_scales[0]);

constexpr int k_base_midi = 60;

const float k_glide_rates[4] = {0.0f, 240.0f, 90.0f, 30.0f};

float midi_to_hz(int midi)
{
    return 440.0f * powf(2.0f, (midi - 69) / 12.0f);
}

int clamp_note_index(int index, int total)
{
    if (index < 0) return 0;
    if (index >= total) return total - 1;
    return index;
}

}  // namespace

AppTheremin::AppTheremin()
{
    setAppInfo().name = "Theremin";
    setAppInfo().icon = const_cast<mcui::render::SurfaceView*>(&stopwatch_assets::icon_theremin);
}

void AppTheremin::onCreate()
{
    mclog::tagInfo(getAppInfo().name, "on create");
}

void AppTheremin::onOpen()
{
    mclog::tagInfo(getAppInfo().name, "on open");

    _key_manager = std::make_unique<input::KeyManager>();

    // Let a previous synth task finish if the app was reopened quickly.
    for (int i = 0; i < 150 && _synth_running.load(); ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    _playing.store(false);
    _quit.store(false);
    _neutral_ready = false;
    _note_index    = 0;
    _tilt_deg      = 0.0f;
    _last_index    = -1;
    _last_scale    = -1;
    _last_playing  = false;
    _tof_enabled   = false;
    _tof_ok        = false;
    _tof_mm        = 0;
    _tof_valid     = false;
    _tof_last_valid_ms = 0;
    _tof_hist_idx  = 0;
    _tof_hist_count = 0;
    _tof_filt      = 0.0f;
    _tof_filt_init = false;

    for (int i = 0; i < 1024; ++i) {
        g_sine[i] = sinf((float)i * k_two_pi / 1024.0f);
    }

    _view = std::make_unique<view::ThereminView>();
    _scene = {};
    std::snprintf(_scene.scale, sizeof(_scene.scale), "%s", k_scales[_scale_index].name);
    std::snprintf(_scene.glide, sizeof(_scene.glide), "glide %d", _glide_index);
    std::snprintf(_scene.calib, sizeof(_scene.calib), "neutral");

    calibrate();
    update_ui(true);

    if (!_synth_running.load()) {
        if (xTaskCreate(synth_task, "theremin_synth", 8192, this, 1, nullptr) == pdPASS) {
            _synth_running.store(true);
        } else {
            mclog::tagError(k_tag, "could not start the synth task");
        }
    }
}

void AppTheremin::change_scale()
{
    _scale_index = (_scale_index + 1) % k_scale_count;
    _note_index  = 0;
    mclog::tagInfo(k_tag, "scale {} ({} notes)", k_scales[_scale_index].name,
                   k_scales[_scale_index].count * k_scale_notes);
    update_ui(true);
}

void AppTheremin::calibrate()
{
    _neutral_ready = false;
    _cal_count     = 0;
    for (int i = 0; i < 3; ++i) {
        _lp[i]      = 0.0f;
        _cal_sum[i] = 0.0f;
    }
    mclog::tagInfo(k_tag, "calibrating neutral pose");
}

void AppTheremin::apply_action(int action)
{
    switch (action) {
        case view::kThereminPlay:
            _playing.store(!_playing.load());
            update_ui(true);
            break;
        case view::kThereminGlide:
            _glide_index = (_glide_index + 1) % 4;
            _glide_rate.store(k_glide_rates[_glide_index]);
            update_ui(true);
            mclog::tagInfo(k_tag, "glide {} st/s", (int)k_glide_rates[_glide_index]);
            break;
        case view::kThereminCalib:
            calibrate();
            break;
        case view::kThereminCalibLong:
            _mode = (_mode + 1) % 3;
            {
                static const char* const modes[] = {"normal", "scale flipped", "modulators flipped"};
                mclog::tagInfo(k_tag, "tilt mode: {}", modes[_mode]);
            }
            break;
        case view::kThereminScale:
            change_scale();
            break;
        case view::kThereminScaleLong:
            _axis_swap  = !_axis_swap;
            _axes_ready = false;
            mclog::tagInfo(k_tag, "pitch axis: {}", _axis_swap ? "front-back" : "side-side");
            break;
        case view::kThereminTof:
            if (!_tof_enabled) {
                mclog::tagInfo(k_tag, "enabling ToF");
                _tof_mm      = 0;
                _tof_valid   = false;
                _tof_hist_idx  = 0;
                _tof_hist_count = 0;
                _tof_filt      = 0.0f;
                _tof_filt_init = false;
                _tof_ok      = _tof.begin();
                _tof_enabled = true;
                if (!_tof_ok) {
                    mclog::tagError(k_tag, "ToF begin failed");
                }
            } else {
                mclog::tagInfo(k_tag, "disabling ToF");
                _tof.end();
                _tof_enabled = false;
                _tof_ok      = false;
                _tof_valid   = false;
            }
            update_ui(true);
            break;
        default:
            break;
    }
}

void AppTheremin::sample_imu()
{
    GetHAL().updateImuData();
    const auto& imu = GetHAL().getImuData();

    float a[3] = {imu.accelX, imu.accelY, imu.accelZ};
    if (std::fabs(a[0]) + std::fabs(a[1]) + std::fabs(a[2]) < 0.05f) {
        return;
    }

    if (!_neutral_ready && _lp[0] == 0.0f && _lp[1] == 0.0f && _lp[2] == 0.0f) {
        _lp[0] = a[0];
        _lp[1] = a[1];
        _lp[2] = a[2];
    } else {
        for (int i = 0; i < 3; ++i) {
            _lp[i] += 0.15f * (a[i] - _lp[i]);
        }
    }

    if (!_neutral_ready) {
        _cal_sum[0] += _lp[0];
        _cal_sum[1] += _lp[1];
        _cal_sum[2] += _lp[2];
        ++_cal_count;

        if (_cal_count >= 20) {
            float norm = sqrtf(_cal_sum[0] * _cal_sum[0] + _cal_sum[1] * _cal_sum[1] +
                               _cal_sum[2] * _cal_sum[2]);
            if (norm > 0.1f) {
                _n0[0]         = _cal_sum[0] / norm;
                _n0[1]         = _cal_sum[1] / norm;
                _n0[2]         = _cal_sum[2] / norm;
                _neutral_ready = true;
                _axes_ready    = false;
                mclog::tagInfo(k_tag, "neutral set: {} {} {}", _n0[0], _n0[1], _n0[2]);
            }
            _cal_count = 0;
        }
        _last_ui = 0;  // refresh the hint immediately
        return;
    }

    if (!_axes_ready) {
        auto flatten = [this](const float src[3], float dst[3]) {
            const float d = src[0] * _n0[0] + src[1] * _n0[1] + src[2] * _n0[2];
            dst[0]        = src[0] - d * _n0[0];
            dst[1]        = src[1] - d * _n0[1];
            dst[2]        = src[2] - d * _n0[2];
            float len     = sqrtf(dst[0] * dst[0] + dst[1] * dst[1] + dst[2] * dst[2]);
            if (len < 0.001f) {
                return false;
            }
            for (int i = 0; i < 3; ++i) {
                dst[i] /= len;
            }
            return true;
        };

        const float dev_x[3] = {1.0f, 0.0f, 0.0f};
        const float dev_y[3] = {0.0f, 1.0f, 0.0f};
        if (!flatten(dev_x, _ax1) || !flatten(dev_y, _ax2)) {
            const float helper[3] = {0.0f, 0.0f, 1.0f};
            _ax1[0] = _n0[1] * helper[2] - _n0[2] * helper[1];
            _ax1[1] = _n0[2] * helper[0] - _n0[0] * helper[2];
            _ax1[2] = _n0[0] * helper[1] - _n0[1] * helper[0];
            float len = sqrtf(_ax1[0] * _ax1[0] + _ax1[1] * _ax1[1] + _ax1[2] * _ax1[2]);
            if (len < 0.001f) {
                return;
            }
            for (int i = 0; i < 3; ++i) {
                _ax1[i] /= len;
            }
            _ax2[0] = _n0[1] * _ax1[2] - _n0[2] * _ax1[1];
            _ax2[1] = _n0[2] * _ax1[0] - _n0[0] * _ax1[2];
            _ax2[2] = _n0[0] * _ax1[1] - _n0[1] * _ax1[0];
            len     = sqrtf(_ax2[0] * _ax2[0] + _ax2[1] * _ax2[1] + _ax2[2] * _ax2[2]);
            if (len < 0.001f) {
                return;
            }
            for (int i = 0; i < 3; ++i) {
                _ax2[i] /= len;
            }
        }
        _axes_ready = true;
    }

    float g[3]        = {_lp[0], _lp[1], _lp[2]};
    const float glen = sqrtf(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);
    if (glen < 0.1f) {
        return;
    }
    for (int i = 0; i < 3; ++i) {
        g[i] /= glen;
    }

    const float along_x = std::clamp(g[0] * _ax1[0] + g[1] * _ax1[1] + g[2] * _ax1[2], -1.0f, 1.0f);
    const float along_y = std::clamp(g[0] * _ax2[0] + g[1] * _ax2[1] + g[2] * _ax2[2], -1.0f, 1.0f);

    const float note_axis = _axis_swap ? along_y : along_x;
    const float mod_axis  = _axis_swap ? along_x : along_y;

    float axis_a = -asinf(note_axis) * 180.0f / k_pi;
    float axis_b = asinf(mod_axis) * 180.0f / k_pi;

    if (_mode == 1) {
        axis_a = -axis_a;
        axis_b = -axis_b;
    } else if (_mode == 2) {
        const float swap = axis_a;
        axis_a           = axis_b;
        axis_b           = swap;
    }

    _tilt_deg      = axis_a;
    _tilt_vert_deg = axis_b;

    const Scale& scale = k_scales[_scale_index];
    const int total    = scale.count * k_scale_notes;

    const float span  = k_tilt_full_deg * 2.0f;
    const float where = (std::clamp(axis_a, -k_tilt_full_deg, k_tilt_full_deg) + k_tilt_full_deg) / span;
    _note_index       = clamp_note_index((int)lroundf(where * (total - 1)), total);

    const int octave = _note_index / scale.count;
    const int step   = _note_index % scale.count;
    const int midi   = k_base_midi + octave * 12 + scale.steps[step];
    _target_freq.store(midi_to_hz(midi));

    const float amount = std::clamp(std::fabs(axis_b) / k_mod_full_deg, 0.0f, 1.0f);
    _mod_up.store(axis_b > 0.0f ? amount : 0.0f);
    _mod_down.store(axis_b < 0.0f ? amount : 0.0f);
}

void AppTheremin::update_ui(bool force)
{
    const Scale& scale = k_scales[_scale_index];
    const int total    = scale.count * k_scale_notes;
    const int index    = clamp_note_index(_note_index, total);

    const int octave = index / scale.count;
    const int step   = index % scale.count;
    const int midi   = k_base_midi + octave * 12 + scale.steps[step];
    const int pc     = midi % 12;
    const int oct    = midi / 12 - 1;
    static const char* const k_note_names[12] = {"C",  "C#", "D",  "D#", "E",  "F",
                                                 "F#", "G",  "G#", "A",  "A#", "B"};

    const auto update_status = [&]() {
        _scene.tof_enabled = _tof_enabled;
        if (!_tof_enabled) {
            std::snprintf(_scene.tof, sizeof(_scene.tof), "tof off");
        } else if (!_tof_ok) {
            std::snprintf(_scene.tof, sizeof(_scene.tof), "tof missing");
        } else {
            std::snprintf(_scene.tof, sizeof(_scene.tof), "tof on");
        }

        if (_tof_enabled) {
            if (!_tof_ok) {
                std::snprintf(_scene.tilt, sizeof(_scene.tilt), "tof unavailable");
            } else if (_tof_valid) {
                std::snprintf(_scene.tilt, sizeof(_scene.tilt), "tof %dmm", _tof_mm);
            } else {
                std::snprintf(_scene.tilt, sizeof(_scene.tilt), "tof out of range");
            }
        } else if (!_neutral_ready) {
            std::snprintf(_scene.tilt, sizeof(_scene.tilt), "relax the arm");
        } else {
            std::snprintf(_scene.tilt, sizeof(_scene.tilt), "%+.0fdeg v%d%% s%d%%", _tilt_deg,
                          (int)(_mod_up.load() *100.0f), (int)(_mod_down.load() * 100.0f));
        }
    };

    const bool playing = _playing.load();
    if (!force && index == _last_index && _scale_index == _last_scale &&
        playing == _last_playing) {
        update_status();
        return;
    }
    _last_index   = index;
    _last_scale   = _scale_index;
    _last_playing = playing;

    std::snprintf(_scene.note, sizeof(_scene.note), "%s%d", k_note_names[pc], oct);
    std::snprintf(_scene.freq, sizeof(_scene.freq), "%.0f Hz", midi_to_hz(midi));
    std::snprintf(_scene.scale, sizeof(_scene.scale), "%s", scale.name);
    std::snprintf(_scene.glide, sizeof(_scene.glide), "glide %d", _glide_index);
    std::snprintf(_scene.calib, sizeof(_scene.calib), "neutral");
    _scene.ladder_total = total;
    _scene.ladder_index = index;
    _scene.playing      = playing;
    update_status();
}

void AppTheremin::onRunning()
{
    if (_key_manager) {
        const input::KeyEvent event = _key_manager->update();
        if (event == input::KeyEvent::GoHome) {
            close();
            return;
        }
        if (event == input::KeyEvent::GoPrevious || event == input::KeyEvent::GoNext) {
            const int delta = (event == input::KeyEvent::GoPrevious) ? 10 : -10;
            const int was   = GetHAL().getSpeakerVolume();
            const int next  = std::clamp(was + delta, 0, 100);
            GetHAL().setSpeakerVolume(next, true);
            if (next != was) {
                mclog::tagInfo(k_tag, "volume {}", next);
            }
        }
    }

    if (!_view) {
        return;
    }

    const uint32_t now = GetHAL().millis();

    if (now - _last_sample >= 20) {
        _last_sample = now;
        sample_imu();

        if (_tof_enabled && _tof_ok) {
            int mm   = 0;
            bool got = false;
            while (_tof.poll(mm)) {
                got = true;
            }
            if (got) {
                if (mm >= 3 && mm <= 2000) {
                    // Median(5) + slow EMA so the pitch does not jump on sensor noise.
                    _tof_hist[_tof_hist_idx] = mm;
                    _tof_hist_idx            = (_tof_hist_idx + 1) % 5;
                    if (_tof_hist_count < 5) _tof_hist_count++;
                    int sorted[5];
                    for (int i = 0; i < _tof_hist_count; ++i) sorted[i] = _tof_hist[i];
                    for (int i = 1; i < _tof_hist_count; ++i) {
                        int v = sorted[i];
                        int j = i - 1;
                        while (j >= 0 && sorted[j] > v) {
                            sorted[j + 1] = sorted[j];
                            --j;
                        }
                        sorted[j + 1] = v;
                    }
                    const int median = sorted[_tof_hist_count / 2];
                    if (!_tof_filt_init) {
                        _tof_filt      = float(median);
                        _tof_filt_init = true;
                    } else {
                        _tof_filt += 0.25f * (float(median) - _tof_filt);
                    }
                    _tof_mm    = int(_tof_filt + 0.5f);
                    _tof_valid = true;
                    _tof_last_valid_ms = now;
                } else if (_tof_valid && (now - _tof_last_valid_ms) > 400) {
                    _tof_valid = false;
                }
            }
            if (_tof_valid) {
                // Closer hand = higher note; refreshed every loop so the IMU tilt pitch
                // does not briefly overwrite the ToF pitch between samples.
                const float min_d = 40.0f;
                const float max_d = 800.0f;
                const float d     = std::clamp(_tof_filt, min_d, max_d);
                const float where = (max_d - d) / (max_d - min_d);
                const int t_total = k_scales[_scale_index].count * k_scale_notes;
                _note_index = clamp_note_index((int)lroundf(where * (t_total - 1)), t_total);
                const int oct  = _note_index / k_scales[_scale_index].count;
                const int st   = _note_index % k_scales[_scale_index].count;
                const int midi = k_base_midi + oct * 12 + k_scales[_scale_index].steps[st];
                _target_freq.store(midi_to_hz(midi));
            }
        }

        if (now - _last_ui >= 150) {
            _last_ui = now;
            update_ui(false);
        }
        if (now - _last_log >= 2000) {
            _last_log = now;
            const auto& imu = GetHAL().getImuData();
            mclog::tagInfo(k_tag,
                           "tilt {:+.0f}/{:+.0f} deg  note {}  {} Hz  vib {}% sub {}%  acc {:.2f} {:.2f} {:.2f}",
                           _tilt_deg, _tilt_vert_deg, _note_index, (int)_target_freq.load(),
                           (int)(_mod_up.load() * 100.0f), (int)(_mod_down.load() * 100.0f),
                           imu.accelX, imu.accelY, imu.accelZ);
        }
    }

    const int action = _view->update(_scene);
    if (action != view::kThereminNone) {
        apply_action(action);
    }
}

void AppTheremin::synth_task(void* arg)
{
    auto* self = static_cast<AppTheremin*>(arg);
    self->synth_loop();
    self->_synth_running.store(false);
    vTaskDelete(nullptr);
}

void AppTheremin::synth_loop()
{
    const int sample_rate = GetHAL().getAudioSampleRate();
    if (sample_rate <= 0) {
        mclog::tagError(k_tag, "no sample rate, silent");
        return;
    }

    GetHAL().audioStreamBegin();

    std::vector<int16_t> block(256);
    double phase     = 0.0;
    float phase2     = 0.0f;
    float phase3     = 0.0f;
    float lp         = 0.0f;
    float bend_now   = 1.0f;
    float breath_now = 1.0f;
    const float bend_coeff = 1.0f - expf(-1.0f / (0.004f * sample_rate));
    float freq  = _target_freq.load();
    float amp   = 0.0f;
    float t_sec = 0.0f;

    const float amp_coeff = 1.0f - expf(-1.0f / (0.030f * sample_rate));

    while (!_quit.load()) {
        const float target_freq = _target_freq.load();
        const float target_amp  = _playing.load() ? 0.95f : 0.0f;

        const float mod_up   = _mod_up.load();
        const float mod_down = _mod_down.load();

        float cents = 5.0f * sinf(2.0f * (float)M_PI * 0.31f * t_sec) +
                      2.5f * sinf(2.0f * (float)M_PI * 0.87f * t_sec);
        if (mod_up > 0.001f) {
            cents += 34.0f * mod_up * sinf(2.0f * (float)M_PI * 5.4f * t_sec);
        }
        {
            const float block_s   = (float)block.size() / (float)sample_rate;
            const float target_st = 12.0f * log2f(std::max(target_freq, 20.0f) / 440.0f);
            const float cur_st    = 12.0f * log2f(std::max(freq, 20.0f) / 440.0f);
            const float rate      = _glide_rate.load();
            const float step      = (rate < 1.0f) ? (target_st - cur_st)
                                                  : std::clamp(target_st - cur_st, -rate * block_s,
                                                               rate * block_s);
            freq = 440.0f * powf(2.0f, (cur_st + step) / 12.0f);
        }

        const float volume_trim = 1.0f - 0.30f * (GetHAL().getSpeakerVolume() / 100.0f);

        const float tone_hz = std::clamp(freq * 7.0f, 1500.0f, 0.45f * (float)sample_rate);
        const float lp_a    = 1.0f - expf(-2.0f * (float)M_PI * tone_hz / (float)sample_rate);
        const float bend    = powf(2.0f, cents / 1200.0f);
        const float block_breath = 1.0f + 0.05f * sinf(2.0f * (float)M_PI * 0.7f * t_sec);

        for (std::size_t i = 0; i < block.size(); ++i) {
            amp += (target_amp - amp) * amp_coeff;
            t_sec += 1.0f / sample_rate;

            bend_now += (bend - bend_now) * bend_coeff;
            breath_now += (block_breath - breath_now) * bend_coeff;
            const float step_hz = freq * bend_now;

            phase += k_two_pi * step_hz / sample_rate;
            if (phase > k_two_pi) {
                phase -= k_two_pi;
            }
            phase2 += k_two_pi * step_hz * 1.0042f / sample_rate;
            if (phase2 > k_two_pi) {
                phase2 -= k_two_pi;
            }

            const float f1 = fast_sin(phase);
            const float f2 = fast_sin(phase2);
            float s = 0.62f * (f1 + f2) + 0.20f * fast_sin(phase * 2.0f + 0.4f) +
                      0.09f * fast_sin(phase * 3.0f + 0.2f) + 0.04f * fast_sin(phase * 4.0f + 0.9f);

            lp += lp_a * (s - lp);
            s = lp;

            if (mod_down > 0.001f) {
                phase3 += k_two_pi * (step_hz * 0.5f) / sample_rate;
                if (phase3 > k_two_pi) {
                    phase3 -= k_two_pi;
                }
                s += 0.45f * mod_down * fast_sin(phase3);
            }

            block[i] = static_cast<int16_t>(32767.0f * tanhf(amp * breath_now * 1.15f * s) *
                                            volume_trim);
        }

        GetHAL().audioStreamWrite(block.data(), block.size());
    }

    GetHAL().audioStreamEnd();
    mclog::tagInfo(k_tag, "synth stopped");
}

void AppTheremin::onClose()
{
    mclog::tagInfo(getAppInfo().name, "on close");

    _playing.store(false);
    _quit.store(true);

    for (int i = 0; i < 15 && _synth_running.load(); ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    _tof.end();
    _tof_enabled = false;
    _tof_ok      = false;
    _key_manager.reset();
    _view.reset();
}
