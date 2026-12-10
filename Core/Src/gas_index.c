/*
 * Copyright (c) 2022, Sensirion AG
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 * * Redistributions of source code must retain the above copyright notice, this
 *   list of conditions and the following disclaimer.
 *
 * * Redistributions in binary form must reproduce the above copyright notice,
 *   this list of conditions and the following disclaimer in the documentation
 *   and/or other materials provided with the distribution.
 *
 * * Neither the name of Sensirion AG nor the names of its
 *   contributors may be used to endorse or promote products derived from
 *   this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */
/* Adapted from Sensirion's floating-point Gas Index Algorithm 3.2.0:
 * https://github.com/Sensirion/gas-index-algorithm/tree/master/sensirion_gas_index_algorithm
 * Upstream C blob 73d56599122e18d295c9b505975728b73c3712d9.
 * Fixed default settings, one-second sampling; state/tuning API omitted. */
#include "gas_index.h"
#include <math.h>
#include <string.h>

static float sigmoid(float sample, float x0, float k)
{
    float x = k * (sample - x0);
    if (x < -50.0f) return 1.0f;
    if (x > 50.0f) return 0.0f;
    return 1.0f / (1.0f + expf(x));
}

void gas_index_init(GasIndex *g, bool nox)
{
    memset(g, 0, sizeof(*g));
    g->nox = nox;
    g->std = g->model_std = 50.0f;
}

static float model_index(const GasIndex *g)
{
    float offset = g->nox ? 1.0f : 100.0f;
    if (g->nox && !g->initialized) return offset;
    float denominator = g->nox ? 2000.0f : -(g->model_std + 220.0f);
    float model = ((g->raw - g->model_mean) / denominator) * 230.0f;
    /* With the factory index offsets, the upstream sigmoid shift is zero. */
    return 500.0f * sigmoid(model, g->nox ? 614.0f : 213.0f,
                           g->nox ? -0.0101f : -0.0065f);
}

static float adaptive_lowpass(GasIndex *g, float sample)
{
    if (!g->lowpass_initialized) {
        g->fast = g->slow = g->filtered = sample;
        g->lowpass_initialized = true;
    }
    const float a1 = 1.0f / 21.0f, a2 = 1.0f / 501.0f;
    g->fast = (1.0f - a1) * g->fast + a1 * sample;
    g->slow = (1.0f - a2) * g->slow + a2 * sample;
    float factor = expf(-0.2f * fabsf(g->fast - g->slow));
    float tau = 480.0f * factor + 20.0f;
    float a3 = 1.0f / (1.0f + tau);
    g->filtered = (1.0f - a3) * g->filtered + a3 * sample;
    return g->filtered;
}

static void update_estimator(GasIndex *g)
{
    if (!g->initialized) {
        g->initialized = true;
        g->offset = g->raw;
        g->mean = 0.0f;
        return;
    }
    if (fabsf(g->mean) >= 100.0f) {
        g->offset += g->mean;
        g->mean = 0.0f;
    }
    float raw = g->raw - g->offset;
    if (g->gamma_uptime < 32766.0f) g->gamma_uptime += 1.0f;
    if (g->gating_uptime < 32766.0f) g->gating_uptime += 1.0f;
    const float initial_mean = (3600.0f * (g->nox ? 4.75f : 0.75f));
    const float initial_variance = (3600.0f * (g->nox ? 5.70f : 1.45f));
    const float gating_threshold = g->nox ? 30.0f : 340.0f;
    const float gamma_mean = (512.0f / 3600.0f) / (12.0f + 1.0f / 3600.0f);
    const float gamma_variance = (64.0f / 3600.0f) / (12.0f + 1.0f / 3600.0f);
    const float gamma_initial_mean = 512.0f / (1.0f + (g->nox ? 1200.0f : 20.0f));
    const float gamma_initial_variance = 64.0f / 2501.0f;
    float sigmoid_mean = sigmoid(g->gamma_uptime, initial_mean, 0.01f);
    float mean_gain = gamma_mean + (gamma_initial_mean - gamma_mean) * sigmoid_mean;
    float mean_threshold = gating_threshold + (510.0f - gating_threshold) *
                           sigmoid(g->gating_uptime, initial_mean, 0.01f);
    float gate_mean = sigmoid(g->index, mean_threshold, 0.09f);
    mean_gain *= gate_mean;
    float variance_gain = gamma_variance + (gamma_initial_variance - gamma_variance) *
                          (sigmoid(g->gamma_uptime, initial_variance, 0.01f) - sigmoid_mean);
    float variance_threshold = gating_threshold + (510.0f - gating_threshold) *
                               sigmoid(g->gating_uptime, initial_variance, 0.01f);
    variance_gain *= sigmoid(g->index, variance_threshold, 0.09f);
    g->gating_minutes += (1.0f / 60.0f) * ((1.0f - gate_mean) * 1.3f - 0.3f);
    if (g->gating_minutes < 0.0f) g->gating_minutes = 0.0f;
    if (g->gating_minutes > (g->nox ? 720.0f : 180.0f)) g->gating_uptime = 0.0f;
    float delta = (raw - g->mean) / 64.0f;
    float c = g->std + fabsf(delta);
    float scale = c > 1440.0f ? (c / 1440.0f) * (c / 1440.0f) : 1.0f;
    g->std = sqrtf(scale * (64.0f - variance_gain)) *
             sqrtf(g->std * (g->std / (64.0f * scale)) +
                   ((variance_gain * delta) / scale) * delta);
    g->mean += (mean_gain * delta) / 8.0f;
}

int32_t gas_index_process(GasIndex *g, uint16_t raw)
{
    /* Invalid raw words are rejected by the caller, never replayed as new samples. */
    if (raw == 0U || raw >= 65000U) return 0;
    if (g->uptime <= 45.0f) {
        g->uptime += 1.0f;
        return 0;
    }
    int32_t minimum = g->nox ? 10000 : 20000;
    int32_t sample = raw;
    if (sample < minimum + 1) sample = minimum + 1;
    if (sample > minimum + 32767) sample = minimum + 32767;
    g->raw = (float)(sample - minimum);
    g->index = adaptive_lowpass(g, model_index(g));
    if (g->index < 0.5f) g->index = 0.5f;
    update_estimator(g);
    g->model_std = g->std;
    g->model_mean = g->mean + g->offset;
    return (int32_t)(g->index + 0.5f);
}
