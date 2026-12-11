/* SPDX-License-Identifier: Apache-2.0
 *
 * emg_classifier.cpp — Minimalist single-file RP2040 EMG runtime:
 *   1. Rolling 52x8 ring buffer + zero-division DC/ring front-end
 *   2. TFLite Micro int8 backbone (7 ops, 12.4 KB arena, zero heap)
 *   3. Button-A step-by-step 3.0s/motion calibration:
 *      D16 flip/rotation auto-alignment + <15ms closed-form Shrinkage-LDA
 */

#include "emg_classifier.h"

#include <math.h>
#include <new>
#include <stdio.h>
#include <string.h>

#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/micro/micro_mutable_op_resolver.h"
#if defined(__has_include) && __has_include("tensorflow/lite/micro/schema/schema_generated.h")
#include "tensorflow/lite/micro/schema/schema_generated.h"
#else
#include "tensorflow/lite/schema/schema_generated.h"
#endif

namespace {

constexpr int kSampleRateHz = 200;
constexpr int kDriveStride = 10;           /* 50 ms = 20 Hz driving */
constexpr int kCalibStride = 20;           /* 100 ms = 10 Hz during 3s calib */
constexpr int kCalibSamples = 600;         /* 3.0 s @ 200 Hz */
constexpr int kCalibSkip = 50;             /* skip first 0.25 s reaction delay */
constexpr int kMaxCalibWins = EMG_MAX_CLASSES * 28; /* 196 max */
constexpr size_t kArenaBytes = 20 * 1024;  /* ~12.4 KB used */

struct Runtime {
  /* TFLite Micro state (static, zero malloc) */
  alignas(16) uint8_t arena[kArenaBytes];
  tflite::MicroMutableOpResolver<7> resolver;
  alignas(alignof(tflite::MicroInterpreter)) uint8_t interp_buf[sizeof(tflite::MicroInterpreter)];
  tflite::MicroInterpreter* interp = nullptr;
  float in_scale = 1.0f, out_scale = 1.0f;
  int32_t in_zp = 0, out_zp = 0;
  int32_t q_mult_128 = 0, q_mult_256 = 0; /* Q16 integer front-end multipliers (0 soft-float!) */
  int embed_ch = 12, embed_dim = EMG_EMBED_DIM;

  /* Rolling 52x8 buffer */
  int8_t ring[EMG_WINDOW_SAMPLES][EMG_CHANNELS];
  int rb_head = 0, rb_filled = 0, rb_since = 0;

  /* Calibration & model state */
  EmgModelSpec model{};
  EmgState state = EMG_STATE_WAIT_START;
  int motion = 0;
  int rec_samples = 0;
  int calib_count = 0;
  int8_t emb_f0[kMaxCalibWins][EMG_EMBED_DIM];
  int8_t emb_f1[kMaxCalibWins][EMG_EMBED_DIM];
  uint8_t labels[kMaxCalibWins];

  /* Learned D16 orientation + LDA final layer weights */
  int flip = 0, shift = 0, half_pod = 0;
  float w3[EMG_MAX_CLASSES * EMG_HEAD_HIDDEN];
  float b3[EMG_MAX_CLASSES];
};

static Runtime g;

static inline float relu6(float x) { return x <= 0.0f ? 0.0f : (x >= 6.0f ? 6.0f : x); }

static inline int8_t quant_q16(int32_t val, int32_t mult_q16, int32_t zp) {
  int32_t q = ((val * mult_q16 + 32768) >> 16) + zp;
  return static_cast<int8_t>(q < -128 ? -128 : (q > 127 ? 127 : q));
}

static bool rb_push(const int8_t s[EMG_CHANNELS], int stride) {
  memcpy(g.ring[g.rb_head], s, EMG_CHANNELS);
  g.rb_head = (g.rb_head + 1) % EMG_WINDOW_SAMPLES;
  if (g.rb_filled < EMG_WINDOW_SAMPLES) {
    if (++g.rb_filled == EMG_WINDOW_SAMPLES) {
      g.rb_since = 0;
      return true;
    }
    return false;
  }
  if (++g.rb_since >= stride) {
    g.rb_since = 0;
    return true;
  }
  return false;
}

static void rb_copy(int8_t win[EMG_WINDOW_SAMPLES][EMG_CHANNELS]) {
  int idx = g.rb_head;
  for (int t = 0; t < EMG_WINDOW_SAMPLES; ++t) {
    memcpy(win[t], g.ring[idx], EMG_CHANNELS);
    if (++idx == EMG_WINDOW_SAMPLES) idx = 0;
  }
}

/* Zero-conv 8-stat ring extractor: [52][8] int8 -> [8 stats][8 pods] int8 (scale=1/64, zp=0) */
static bool run_zeroconv_stats(const int8_t win[EMG_WINDOW_SAMPLES][EMG_CHANNELS],
                               int flip,
                               int8_t out_c8_p8[EMG_EMBED_DIM]) {
  int16_t x_dc[EMG_WINDOW_SAMPLES][EMG_CHANNELS];
  for (int p = 0; p < EMG_CHANNELS; ++p) {
    int sp = flip ? ((8 - p) & 7) : p;
    int32_t sum = 0;
    for (int t = 0; t < EMG_WINDOW_SAMPLES; ++t) sum += win[t][sp];
    int32_t mean = (sum * 630 + 16384) >> 15;
    for (int t = 0; t < EMG_WINDOW_SAMPLES; ++t) x_dc[t][p] = static_cast<int16_t>(win[t][sp] - mean);
  }

  float s_mav[EMG_CHANNELS] = {}, s_sq0[EMG_CHANNELS] = {}, s_pk1[EMG_CHANNELS] = {};
  float s_rel_m[EMG_CHANNELS] = {}, s_rel_p[EMG_CHANNELS] = {};
  float s_wl[EMG_CHANNELS] = {}, s_sq3[EMG_CHANNELS] = {}, s_pk3[EMG_CHANNELS] = {};
  for (int p = 0; p < EMG_CHANNELS; ++p) s_rel_p[p] = -1e9f;

  for (int t = 0; t < EMG_WINDOW_SAMPLES; ++t) {
    int32_t av[EMG_CHANNELS], sum_av = 0;
    for (int p = 0; p < EMG_CHANNELS; ++p) {
      int32_t v = x_dc[t][p];
      av[p] = v < 0 ? -v : v;
      sum_av += av[p];
    }
    const float rmean = static_cast<float>(sum_av >> 3) * (1.0f / 128.0f);
    for (int p = 0; p < EMG_CHANNELS; ++p) {
      float c0 = static_cast<float>(x_dc[t][p]) * (1.0f / 128.0f);
      float c1 = static_cast<float>(av[p]) * (1.0f / 128.0f);
      float c2 = c1 - rmean;
      float c3 = 0.0f;
      if (t > 0) {
        int32_t dv = x_dc[t][p] - x_dc[t - 1][p];
        c3 = static_cast<float>(dv < 0 ? -dv : dv) * (1.0f / 256.0f);
      }
      s_mav[p] += c1;
      s_sq0[p] += c0 * c0;
      if (c1 > s_pk1[p]) s_pk1[p] = c1;
      s_rel_m[p] += c2;
      if (c2 > s_rel_p[p]) s_rel_p[p] = c2;
      s_wl[p] += c3;
      s_sq3[p] += c3 * c3;
      if (c3 > s_pk3[p]) s_pk3[p] = c3;
    }
  }

  const float inv52 = 1.0f / 52.0f;
  for (int p = 0; p < EMG_CHANNELS; ++p) {
    float vals[8] = {
      s_mav[p] * inv52,
      sqrtf(s_sq0[p] * inv52 + 1e-6f),
      s_pk1[p],
      s_rel_m[p] * inv52,
      s_rel_p[p],
      s_wl[p] * inv52,
      sqrtf(s_sq3[p] * inv52 + 1e-6f),
      s_pk3[p]
    };
    for (int c = 0; c < 8; ++c) {
      int32_t q = static_cast<int32_t>(floorf(vals[c] * 64.0f + 0.5f));
      if (q < -128) q = -128;
      if (q > 127) q = 127;
      out_c8_p8[c * EMG_CHANNELS + p] = static_cast<int8_t>(q);
    }
  }
  return true;
}

/* Zero-division DC removal + 4-ch front-end -> TFLite Micro int8 backbone (or zero-conv) -> [C][8] */
static bool run_backbone(const int8_t win[EMG_WINDOW_SAMPLES][EMG_CHANNELS],
                         int flip,
                         int8_t out_c12_p8[EMG_EMBED_DIM]) {
  if (!g.interp) return run_zeroconv_stats(win, flip, out_c12_p8);
  int16_t x_dc[EMG_WINDOW_SAMPLES][EMG_CHANNELS];
  for (int p = 0; p < EMG_CHANNELS; ++p) {
    int sp = flip ? ((8 - p) & 7) : p;
    int32_t sum = 0;
    for (int t = 0; t < EMG_WINDOW_SAMPLES; ++t) sum += win[t][sp];
    int32_t mean = (sum * 630 + 16384) >> 15; /* signed ASRS on Cortex-M0+ */
    for (int t = 0; t < EMG_WINDOW_SAMPLES; ++t) x_dc[t][p] = static_cast<int16_t>(win[t][sp] - mean);
  }

  int8_t* dst = g.interp->input(0)->data.int8;
  const int32_t m128 = g.q_mult_128;
  const int32_t m256 = g.q_mult_256;
  const int32_t zp = g.in_zp;
  for (int t = 0; t < EMG_WINDOW_SAMPLES; ++t) {
    int32_t av[EMG_CHANNELS], sum_av = 0;
    for (int p = 0; p < EMG_CHANNELS; ++p) {
      int32_t v = x_dc[t][p];
      av[p] = v < 0 ? -v : v;
      sum_av += av[p];
    }
    const int32_t rmean = sum_av >> 3;
    for (int p = 0; p < EMG_CHANNELS; ++p) {
      int32_t dv = 0;
      if (t > 0) {
        dv = x_dc[t][p] - x_dc[t - 1][p];
        if (dv < 0) dv = -dv;
      }
      int b = (t * EMG_CHANNELS + p) * 4;
      dst[b + 0] = quant_q16(x_dc[t][p], m128, zp);
      dst[b + 1] = quant_q16(av[p], m128, zp);
      dst[b + 2] = quant_q16(av[p] - rmean, m128, zp);
      dst[b + 3] = quant_q16(dv, m256, zp);
    }
  }

  if (g.interp->Invoke() != kTfLiteOk) return false;

  /* Transpose TFLite NHWC [1,1,8,embed_ch] -> [embed_ch][8] ring embedding */
  const int8_t* src = g.interp->output(0)->data.int8;
  const int ec = g.embed_ch;
  for (int p = 0; p < EMG_CHANNELS; ++p) {
    for (int c = 0; c < ec; ++c) out_c12_p8[c * EMG_CHANNELS + p] = src[p * ec + c];
  }
  return true;
}

static void align_and_hidden(const int8_t emb[EMG_EMBED_DIM],
                             int shift,
                             int half_pod,
                             float h[EMG_HEAD_HIDDEN]) {
  float x[EMG_EMBED_DIM];
  const int ec = g.embed_ch;
  const int ed = g.embed_dim;
  for (int c = 0; c < ec; ++c) {
    int base = c * EMG_CHANNELS;
    for (int p = 0; p < EMG_CHANNELS; ++p) {
      int p0 = (p - shift) & 7;
      float v0 = static_cast<float>(static_cast<int32_t>(emb[base + p0]) - g.out_zp) * g.out_scale;
      if (half_pod) {
        int p1 = (p0 - 1) & 7;
        float v1 = static_cast<float>(static_cast<int32_t>(emb[base + p1]) - g.out_zp) * g.out_scale;
        x[base + p] = 0.5f * (v0 + v1);
      } else {
        x[base + p] = v0;
      }
    }
  }
  for (int i = 0; i < EMG_HEAD_HIDDEN; ++i) {
    const float* row = g.model.head0_weight + i * ed;
    float acc = g.model.head0_bias[i];
    for (int j = 0; j < ed; ++j) acc += row[j] * x[j];
    h[i] = relu6(acc);
  }
}

static void run_d16_and_lda() {
  const int C = g.model.num_classes;
  const int D = EMG_HEAD_HIDDEN;
  const int N = g.calib_count;
  if (N < C) return;

  /* 1. D16 orientation alignment: score 32 (flip, shift, half_pod) hypotheses (<2 ms) */
  float best_score = 1e30f;
  float h[EMG_HEAD_HIDDEN], logits[EMG_MAX_CLASSES];
  for (int f = 0; f < 2; ++f) {
    for (int s = 0; s < 8; ++s) {
      for (int hp = 0; hp < 2; ++hp) {
        float ce = 0.0f;
        for (int n = 0; n < N; ++n) {
          align_and_hidden(f ? g.emb_f1[n] : g.emb_f0[n], s, hp, h);
          float mx = -1e30f;
          for (int c = 0; c < C; ++c) {
            const float* row = g.model.head3_weight + c * D;
            float acc = g.model.head3_bias[c];
            for (int i = 0; i < D; ++i) acc += row[i] * h[i];
            logits[c] = acc;
            if (acc > mx) mx = acc;
          }
          float se = 0.0f;
          for (int c = 0; c < C; ++c) se += expf(logits[c] - mx);
          ce -= (logits[g.labels[n]] - mx - logf(se));
        }
        float score = ce / static_cast<float>(N) + (hp ? 0.05f : 0.0f);
        if (score < best_score) {
          best_score = score;
          g.flip = f;
          g.shift = s;
          g.half_pod = hp;
        }
      }
    }
  }

  /* 2. Closed-form Shrinkage-LDA (lambda = 0.25) via in-place 48x48 Cholesky (<15 ms) */
  static float mu[EMG_MAX_CLASSES][EMG_HEAD_HIDDEN];
  static float cov[EMG_HEAD_HIDDEN][EMG_HEAD_HIDDEN];
  int cnt[EMG_MAX_CLASSES];
  memset(mu, 0, sizeof(mu));
  memset(cov, 0, sizeof(cov));
  memset(cnt, 0, sizeof(cnt));

  for (int n = 0; n < N; ++n) {
    align_and_hidden(g.flip ? g.emb_f1[n] : g.emb_f0[n], g.shift, g.half_pod, h);
    int y = g.labels[n];
    for (int i = 0; i < D; ++i) mu[y][i] += h[i];
    cnt[y]++;
  }
  for (int c = 0; c < C; ++c) {
    float inv = cnt[c] > 0 ? (1.0f / static_cast<float>(cnt[c])) : 0.0f;
    for (int i = 0; i < D; ++i) mu[c][i] *= inv;
  }
  for (int n = 0; n < N; ++n) {
    align_and_hidden(g.flip ? g.emb_f1[n] : g.emb_f0[n], g.shift, g.half_pod, h);
    int y = g.labels[n];
    for (int i = 0; i < D; ++i) {
      float di = h[i] - mu[y][i];
      for (int j = 0; j <= i; ++j) cov[i][j] += di * (h[j] - mu[y][j]);
    }
  }

  float denom = static_cast<float>(N > C ? (N - C) : 1);
  float trace = 0.0f;
  for (int i = 0; i < D; ++i) {
    for (int j = 0; j <= i; ++j) cov[i][j] /= denom;
    trace += cov[i][i];
  }
  const float lam = 0.25f, avg_var = (trace / static_cast<float>(D)) + 1e-4f;
  for (int i = 0; i < D; ++i) {
    for (int j = 0; j < i; ++j) cov[i][j] *= (1.0f - lam);
    cov[i][i] = (1.0f - lam) * cov[i][i] + lam * avg_var;
  }
  for (int i = 0; i < D; ++i) {
    for (int j = 0; j <= i; ++j) {
      float s = cov[i][j];
      for (int k = 0; k < j; ++k) s -= cov[i][k] * cov[j][k];
      cov[i][j] = (i == j) ? sqrtf(s > 1e-6f ? s : 1e-6f) : (s / cov[j][j]);
    }
  }
  float tmp[EMG_HEAD_HIDDEN];
  for (int c = 0; c < C; ++c) {
    for (int i = 0; i < D; ++i) {
      float s = mu[c][i];
      for (int k = 0; k < i; ++k) s -= cov[i][k] * tmp[k];
      tmp[i] = s / cov[i][i];
    }
    float* wc = g.w3 + c * D;
    for (int i = D - 1; i >= 0; --i) {
      float s = tmp[i];
      for (int k = i + 1; k < D; ++k) s -= cov[k][i] * wc[k];
      wc[i] = s / cov[i][i];
    }
    float dot = 0.0f;
    for (int i = 0; i < D; ++i) dot += mu[c][i] * wc[i];
    g.b3[c] = -0.5f * dot;
  }
}

static void fill_ui(EmgOutput* out, EmgBeep beep, uint8_t cmd = 0) {
  memset(out, 0, sizeof(*out));
  out->state = g.state;
  out->command = (g.state == EMG_STATE_DRIVING) ? cmd : 0;
  out->beep = beep;
  const char* name = (g.motion < g.model.num_classes) ? g.model.class_names[g.motion] : "DONE";
  if (g.state == EMG_STATE_WAIT_START) {
    snprintf(out->oled_line1, sizeof(out->oled_line1), "CALIB %d MOTIONS", g.model.num_classes);
    snprintf(out->oled_line2, sizeof(out->oled_line2), "Press A:%s", name);
  } else if (g.state == EMG_STATE_WAIT_NEXT_MOTION) {
    snprintf(out->oled_line1, sizeof(out->oled_line1), "NEXT (%d/%d):%s",
             g.motion + 1, g.model.num_classes, name);
    snprintf(out->oled_line2, sizeof(out->oled_line2), "Press A to record");
  } else if (g.state == EMG_STATE_RECORDING) {
    float rem = static_cast<float>(kCalibSamples - g.rec_samples) / kSampleRateHz;
    snprintf(out->oled_line1, sizeof(out->oled_line1), "HOLD: %s", name);
    snprintf(out->oled_line2, sizeof(out->oled_line2), "Recording %.1fs", rem > 0 ? rem : 0.0f);
  } else {
    snprintf(out->oled_line1, sizeof(out->oled_line1), "CMD: %s", g.model.class_names[cmd]);
    snprintf(out->oled_line2, sizeof(out->oled_line2), "F%d S%d  A:Recalib", g.flip, g.shift);
  }
}

}  // namespace

extern "C" {

bool emg_init(const EmgModelSpec* model, EmgOutput* initial_ui) {
  if (!model) return false;
  if (model->tflite_data && model->tflite_len > 0) {
    const tflite::Model* m = tflite::GetModel(model->tflite_data);
    if (!m || m->version() != TFLITE_SCHEMA_VERSION) return false;

    new (&g.resolver) tflite::MicroMutableOpResolver<7>();
    if (g.resolver.AddAdd() != kTfLiteOk ||
        g.resolver.AddAveragePool2D() != kTfLiteOk ||
        g.resolver.AddConcatenation() != kTfLiteOk ||
        g.resolver.AddConv2D() != kTfLiteOk ||
        g.resolver.AddDepthwiseConv2D() != kTfLiteOk ||
        g.resolver.AddPad() != kTfLiteOk ||
        g.resolver.AddStridedSlice() != kTfLiteOk) {
      return false;
    }

    g.interp = new (g.interp_buf)
        tflite::MicroInterpreter(m, g.resolver, g.arena, sizeof(g.arena));
    if (g.interp->AllocateTensors() != kTfLiteOk) return false;

    g.in_scale = g.interp->input(0)->params.scale;
    g.in_zp = g.interp->input(0)->params.zero_point;
    g.out_scale = g.interp->output(0)->params.scale;
    g.out_zp = g.interp->output(0)->params.zero_point;
    g.q_mult_128 = static_cast<int32_t>(floorf(65536.0f / (128.0f * g.in_scale) + 0.5f));
    g.q_mult_256 = static_cast<int32_t>(floorf(65536.0f / (256.0f * g.in_scale) + 0.5f));
    g.embed_ch = g.interp->output(0)->dims->data[3];
    g.embed_dim = g.embed_ch * EMG_CHANNELS;
    if (g.embed_dim <= 0 || g.embed_dim > EMG_EMBED_DIM) return false;
  } else {
    /* Zero-conv mode (ZeroConv_Stats_5k): 0 B TFLM arena, 8 stats x 8 pods = 64-d */
    g.interp = nullptr;
    g.out_scale = 1.0f / 64.0f;
    g.out_zp = 0;
    g.embed_ch = 8;
    g.embed_dim = 64;
  }

  g.model = *model;
  g.state = EMG_STATE_WAIT_START;
  g.motion = g.rec_samples = g.calib_count = 0;
  g.rb_head = g.rb_filled = g.rb_since = 0;
  g.flip = g.shift = g.half_pod = 0;
  memcpy(g.w3, model->head3_weight, sizeof(float) * model->num_classes * EMG_HEAD_HIDDEN);
  memcpy(g.b3, model->head3_bias, sizeof(float) * model->num_classes);

  if (initial_ui) fill_ui(initial_ui, EMG_BEEP_NONE);
  return true;
}

void emg_on_button_a(EmgOutput* out) {
  if (g.state == EMG_STATE_DRIVING) {
    g.state = EMG_STATE_WAIT_START;
    g.motion = g.calib_count = 0;
    fill_ui(out, EMG_BEEP_START);
    return;
  }
  if (g.state == EMG_STATE_WAIT_START || g.state == EMG_STATE_WAIT_NEXT_MOTION) {
    if (g.state == EMG_STATE_WAIT_START) g.motion = g.calib_count = 0;
    g.state = EMG_STATE_RECORDING;
    g.rec_samples = 0;
    fill_ui(out, EMG_BEEP_START);
    return;
  }
  fill_ui(out, EMG_BEEP_NONE);
}

bool emg_on_sample(const int8_t sample[EMG_CHANNELS], EmgOutput* out) {
  bool ready = rb_push(sample, g.state == EMG_STATE_DRIVING ? kDriveStride : kCalibStride);

  if (g.state == EMG_STATE_RECORDING) {
    g.rec_samples++;
    bool emit = false;
    if (g.rec_samples >= kCalibSkip && g.rb_filled >= EMG_WINDOW_SAMPLES &&
        ((g.rec_samples - kCalibSkip) % kCalibStride == 0) && g.calib_count < kMaxCalibWins) {
      int8_t win[EMG_WINDOW_SAMPLES][EMG_CHANNELS];
      rb_copy(win);
      if (run_backbone(win, 0, g.emb_f0[g.calib_count]) &&
          run_backbone(win, 1, g.emb_f1[g.calib_count])) {
        g.labels[g.calib_count++] = static_cast<uint8_t>(g.motion);
      }
      fill_ui(out, EMG_BEEP_NONE);
      emit = true;
    }
    if (g.rec_samples >= kCalibSamples) {
      if (++g.motion < g.model.num_classes) {
        g.state = EMG_STATE_WAIT_NEXT_MOTION;
        fill_ui(out, EMG_BEEP_DONE);
      } else {
        run_d16_and_lda();
        g.state = EMG_STATE_DRIVING;
        fill_ui(out, EMG_BEEP_READY, 0);
      }
      return true;
    }
    return emit;
  }

  if (g.state == EMG_STATE_DRIVING && ready) {
    int8_t win[EMG_WINDOW_SAMPLES][EMG_CHANNELS], emb[EMG_EMBED_DIM];
    rb_copy(win);
    if (!run_backbone(win, g.flip, emb)) return false;

    float h[EMG_HEAD_HIDDEN];
    align_and_hidden(emb, g.shift, g.half_pod, h);
    uint8_t best = 0;
    float mx = -1e30f;
    for (int c = 0; c < g.model.num_classes; ++c) {
      const float* row = g.w3 + c * EMG_HEAD_HIDDEN;
      float acc = g.b3[c];
      for (int i = 0; i < EMG_HEAD_HIDDEN; ++i) acc += row[i] * h[i];
      if (acc > mx) {
        mx = acc;
        best = static_cast<uint8_t>(c);
      }
    }
    fill_ui(out, EMG_BEEP_NONE, best);
    return true;
  }
  return false;
}

size_t emg_arena_used_bytes(void) {
  return g.interp ? g.interp->arena_used_bytes() : 0;
}

}  // extern "C"
