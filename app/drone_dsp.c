/* SPDX-License-Identifier: MPL-2.0
 * ALVA DSP Engine - Utopotronik Industrial Audio Systems */
#include "drone_dsp.h"
#include <stdint.h>
#if defined(__EMSCRIPTEN__) || defined(PLAT_HOST)
#include <math.h>
#else
static inline float alva_fabsf(float x) { return x < 0.0f ? -x : x; }
static inline float alva_floorf(float x) { int32_t i = (int32_t)x; return (float)(x < (float)i ? i - 1 : i); }
static inline float alva_sinf(float x) {
    x -= 6.2831853f * alva_floorf((x + 3.14159265f) * 0.15915494f);
    float y = 1.27323954f * x - 0.405284735f * x * alva_fabsf(x);
    return 0.225f * (y * alva_fabsf(y) - y) + y;
}
static inline float alva_cosf(float x) { return alva_sinf(x + 1.5707963f); }
static inline float alva_expf(float x) {
    if (x < -12.0f) return 0.0f; if (x > 12.0f) x = 12.0f;
    union { float f; int32_t i; } u; u.i = (int32_t)(12102203.0f * x + 1064866805.0f); return u.f;
}
static inline float alva_log2f(float x) {
    if (x <= 1e-6f) return -20.0f;
    union { float f; uint32_t i; } u = { x };
    float y = (float)(u.i & 0x7FFFFFu) * 1.1920929e-7f;
    return (float)((int32_t)(u.i >> 23) - 127) + y - 0.34657359f * y * (y - 1.0f);
}
static inline float alva_powf(float a, float b) { return alva_expf(b * alva_log2f(a) * 0.69314718f); }
#define fabsf alva_fabsf
#define floorf alva_floorf
#define sinf alva_sinf
#define cosf alva_cosf
#define expf alva_expf
#define log2f alva_log2f
#define powf alva_powf
#endif
#if defined(__EMSCRIPTEN__) || defined(__APPLE__) || defined(__linux__)
#if defined(__EMSCRIPTEN__) || defined(__APPLE__) || defined(__linux__)
#include <string.h>
#else
static inline void *alva_memset(void *dst, int c, unsigned long n) {
    unsigned char *p = (unsigned char *)dst;
    while (n--) *p++ = (unsigned char)c;
    return dst;
}
static inline void *alva_memcpy(void *dst, const void *src, unsigned long n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--) *d++ = *s++;
    return dst;
}
#define memset alva_memset
#define memcpy alva_memcpy
#endif
#else
static inline void *alva_memcpy(void *dst, const void *src, unsigned long n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--) *d++ = *s++;
    return dst;
}
#define memcpy alva_memcpy
static inline void *alva_memset(void *dst, int c, unsigned long n) {
    unsigned char *p = (unsigned char *)dst;
    while (n--) *p++ = (unsigned char)c;
    return dst;
}
#define memset alva_memset
#endif

#define SR 44100.0f
#define INV_SR (1.0f / SR)
#define TWO_PI 6.28318530718f

volatile dr_ctl_t dr_ctl;
volatile uint8_t dr_meter[DR_LAYERS + 1];
volatile int8_t dr_scope[64];
volatile uint32_t dr_events = 0;
volatile int8_t dr_grn_wave[240];
volatile uint8_t dr_grn_grains[12];
volatile int8_t dr_grn_gy[12];
volatile uint8_t dr_grn_cursor[3];
volatile uint8_t dr_euc_step = 0;
volatile uint16_t dr_euc_mask[4] = {0x0101u, 0x5555u, 0x0842u, 0x0410u};

const uint8_t DR_PK_DEF[PU_N][4] = {
    {90, 40, 20, 10}, {100, 80, 60, 20}, {110, 90, 70, 15}, {60, 80, 50, 20},
    {127, 100, 40, 30}, {90, 110, 80, 25}, {80, 90, 60, 15}, {70, 70, 50, 10},
    {100, 50, 80, 10}, {64, 64, 64, 5}, {110, 90, 70, 15}, {80, 80, 60, 20}
};

#define MIDI_Q_SIZE 128u
#define MIDI_Q_MASK (MIDI_Q_SIZE - 1u)
static volatile uint32_t midi_q[MIDI_Q_SIZE];
static volatile uint32_t midi_q_head = 0, midi_q_tail = 0;

static inline void midi_push_raw(uint8_t cin, uint8_t st, uint8_t d1, uint8_t d2) {
    uint32_t h = midi_q_head, nx = (h + 1u) & MIDI_Q_MASK;
    if (nx == midi_q_tail) return;
    midi_q[h] = (uint32_t)cin | ((uint32_t)st << 8) | ((uint32_t)(d1 & 0x7Fu) << 16) | ((uint32_t)(d2 & 0x7Fu) << 24);
    midi_q_head = nx;
}
int dr_midi_pop(uint32_t *pkt) {
    uint32_t t = midi_q_tail;
    if (t == midi_q_head) return 0;
    *pkt = midi_q[t]; midi_q_tail = (t + 1u) & MIDI_Q_MASK; return 1;
}
static inline void midi_send_note_on(uint8_t ch, uint8_t n, uint8_t v) { midi_push_raw(9u, (uint8_t)(0x90u | (ch & 15u)), n, v); }
static inline void midi_send_note_off(uint8_t ch, uint8_t n) { midi_push_raw(8u, (uint8_t)(0x80u | (ch & 15u)), n, 0u); }
static inline void midi_send_cc(uint8_t ch, uint8_t cc, uint8_t v) { midi_push_raw(11u, (uint8_t)(0xB0u | (ch & 15u)), cc, v); }
static inline void midi_send_pb(uint8_t ch, int32_t pb) {
    if (pb < 0) pb = 0; if (pb > 16383) pb = 16383;
    midi_push_raw(14u, (uint8_t)(0xE0u | (ch & 15u)), (uint8_t)(pb & 127), (uint8_t)((pb >> 7) & 127));
}

#define MPE_VOICES 6
static uint8_t mpe_ch_note[MPE_VOICES], mpe_rr = 0;
static uint8_t last_note_ch1 = 0, last_note_ch2 = 0, last_note_ch3 = 0, last_drum_mask = 0;
static uint8_t prev_cc_sub = 255, prev_cc_clk = 255, prev_cc_grn = 255;

static void send_mpe_freq(float hz, uint8_t vel) {
    if (hz < 20.0f) hz = 20.0f; if (hz > 12000.0f) hz = 12000.0f;
    float mf = 69.0f + 12.0f * log2f(hz * (1.0f / 440.0f));
    int32_t bn = (int32_t)floorf(mf + 0.5f);
    if (bn < 0) bn = 0; if (bn > 127) bn = 127;
    int32_t pb = 8192 + (int32_t)((mf - (float)bn) * (8192.0f / 48.0f));
    uint8_t v = mpe_rr; mpe_rr = (uint8_t)((mpe_rr + 1u) % MPE_VOICES);
    uint8_t ch = (uint8_t)(3u + v);
    if (mpe_ch_note[v] > 0) midi_send_note_off(ch, mpe_ch_note[v]);
    midi_send_pb(ch, pb);
    midi_send_note_on(ch, (uint8_t)bn, vel);
    mpe_ch_note[v] = (uint8_t)bn;
}

#define NUM_SCALES 16
static const char *SCALE_NAMES[NUM_SCALES] = {
    "CHROM", "MINPEN", "SAKAMO", "HIRAJO",
    "IN-SEN", "NATMIN", "DORIAN", "PHRYG",
    "MIXOLY", "LYDDOM", "BHAIRA", "TODI",
    "WHLTON", "JUST-I", "BOHLEN", "SLENDR"
};
static const uint8_t SCALE_SEMI[NUM_SCALES][12] = {
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11},
    {0, 0, 3, 3, 5, 5, 7, 7, 10, 10, 12, 12},
    {0, 2, 2, 5, 5, 7, 7, 10, 10, 12, 14, 14},
    {0, 2, 2, 3, 3, 7, 7, 8, 8, 12, 12, 14},
    {0, 1, 1, 5, 5, 7, 7, 10, 10, 12, 13, 13},
    {0, 2, 2, 3, 5, 5, 7, 8, 8, 10, 10, 12},
    {0, 2, 2, 3, 5, 5, 7, 9, 9, 10, 10, 12},
    {0, 1, 1, 3, 5, 5, 7, 8, 8, 10, 10, 12},
    {0, 2, 2, 4, 5, 5, 7, 9, 9, 10, 10, 12},
    {0, 2, 2, 4, 6, 6, 7, 9, 9, 10, 10, 12},
    {0, 1, 1, 4, 5, 5, 7, 8, 8, 11, 11, 12},
    {0, 1, 1, 3, 6, 6, 7, 8, 8, 11, 11, 12},
    {0, 2, 2, 4, 4, 6, 6, 8, 8, 10, 10, 12},
    {0, 2, 2, 4, 5, 5, 7, 9, 9, 11, 11, 12},
    {0, 1, 3, 4, 6, 7, 9, 10, 12, 13, 15, 16},
    {0, 2, 2, 5, 5, 7, 7, 10, 10, 12, 14, 14}
};
static const float SCALE_RATIOS[NUM_SCALES][8] = {
    {1.0f, 1.059463f, 1.122462f, 1.189207f, 1.259921f, 1.334840f, 1.414214f, 1.498307f},
    {1.0f, 1.189207f, 1.334840f, 1.498307f, 1.781797f, 2.0f, 2.378414f, 2.669680f},
    {1.0f, 1.0666667f, 1.3333333f, 1.5f, 1.8f, 2.0f, 2.6666667f, 3.0f},
    {1.0f, 1.122462f, 1.189207f, 1.498307f, 1.587401f, 2.0f, 2.244924f, 2.378414f},
    {1.0f, 1.059463f, 1.334840f, 1.498307f, 1.781797f, 2.0f, 2.118926f, 2.669680f},
    {1.0f, 1.122462f, 1.189207f, 1.334840f, 1.498307f, 1.587401f, 1.781797f, 2.0f},
    {1.0f, 1.122462f, 1.189207f, 1.334840f, 1.498307f, 1.681793f, 1.781797f, 2.0f},
    {1.0f, 1.059463f, 1.189207f, 1.334840f, 1.498307f, 1.587401f, 1.781797f, 2.0f},
    {1.0f, 1.122462f, 1.259921f, 1.334840f, 1.498307f, 1.681793f, 1.781797f, 2.0f},
    {1.0f, 1.122462f, 1.259921f, 1.414214f, 1.498307f, 1.681793f, 1.781797f, 2.0f},
    {1.0f, 1.066667f, 1.25f, 1.333333f, 1.5f, 1.6f, 1.875f, 2.0f},
    {1.0f, 1.066667f, 1.185185f, 1.40625f, 1.5f, 1.6f, 1.875f, 2.0f},
    {1.0f, 1.122462f, 1.259921f, 1.414214f, 1.587401f, 1.781797f, 2.0f, 2.244924f},
    {1.0f, 1.125f, 1.25f, 1.3333333f, 1.5f, 1.6666667f, 1.875f, 2.0f},
    {1.0f, 1.08f, 1.1904762f, 1.2857143f, 1.4f, 1.5306122f, 1.6666667f, 1.8f},
    {1.0f, 1.148698f, 1.319508f, 1.515717f, 1.741101f, 2.0f, 2.297397f, 2.639016f}
};
uint8_t dr_get_scale(void) {
    uint8_t idx = (uint8_t)((dr_ctl.glob[GL_DETUNE] * NUM_SCALES) >> 7);
    return idx >= NUM_SCALES ? NUM_SCALES - 1 : idx;
}
const char *dr_scale_name(uint8_t idx) { return SCALE_NAMES[idx >= NUM_SCALES ? 0 : idx]; }
uint8_t dr_quantize_note(uint8_t raw_note) {
    uint8_t sc = dr_get_scale();
    if (sc == 0u) return raw_note;
    int32_t base = (int32_t)(raw_note / 12u) * 12;
    uint8_t step = (uint8_t)(raw_note % 12u);
    int32_t q = base + (int32_t)SCALE_SEMI[sc][step];
    if (q > 127) q = 127;
    return (uint8_t)q;
}
static uint32_t q_lfsr = 0xA17A2026u;
static uint32_t q_pool = 0x55AA33CCu;
static uint8_t q_bit_buf = 0;
static uint8_t q_bit_cnt = 0;
static uint8_t markov_state = 0, saka_deg = 0, saka_oct = 2;

static inline void quantum_harvest(float audio_noise, uint32_t jitter_seed) {
    union { float f; uint32_t u; } conv;
    conv.f = audio_noise;
    uint32_t raw = (conv.u ^ jitter_seed ^ (q_lfsr >> 7)) & 3u;
    if (raw == 1u || raw == 2u) {
        q_bit_buf = (uint8_t)((q_bit_buf << 1) | (raw & 1u));
        q_bit_cnt++;
        if (q_bit_cnt >= 8u) {
            q_pool = (q_pool << 8) ^ q_bit_buf ^ (q_pool >> 13);
            q_bit_cnt = 0;
        }
    }
    q_lfsr ^= q_lfsr << 13;
    q_lfsr ^= q_lfsr >> 17;
    q_lfsr ^= q_lfsr << 5;
}

static inline float quantum_randf(void) {
    q_lfsr ^= q_lfsr << 13;
    q_lfsr ^= q_lfsr >> 17;
    q_lfsr ^= q_lfsr << 5;
    uint32_t r = (q_lfsr ^ q_pool) & 0xFFFFu;
    return (float)r * (1.0f / 65536.0f);
}

static inline uint8_t euclid_hit(uint8_t step, uint8_t steps, uint8_t hits, uint8_t rot) {
    if (hits == 0 || steps == 0) return 0;
    if (hits >= steps) return 1;
    uint8_t s = (uint8_t)((step + rot) % steps);
    return (((uint32_t)s * (uint32_t)hits) % (uint32_t)steps) < (uint32_t)hits ? 1u : 0u;
}

#define GRN_SLOTS 8
#if defined(__EMSCRIPTEN__) || defined(__APPLE__) || defined(__linux__)
#define GRN_LEN 2048
#else
#define GRN_LEN 1024
#endif
#define MAX_GRAINS 12
static int16_t grn_bank[GRN_SLOTS][GRN_LEN];
static uint32_t cap_write_pos = 0;
static uint8_t cap_active_slot = 4;

typedef struct {
    float pos;
    float inc;
    float phase;
    float phase_inc;
    float pan;
    uint8_t active;
} grain_t;
static grain_t grains[MAX_GRAINS];
static float grn_spawn_timer = 0.0f, grn_scan_ph = 0.0f, live_grn_pit = 1.0f, live_grn_hold = 0.0f, clk_live_hz = 1200.0f, clk_live_ph = 0.0f;

#if defined(__EMSCRIPTEN__) || defined(__APPLE__) || defined(__linux__)
#define DLY_MAX 44100
#define DLY_BBD_DIV 1
#else
#define DLY_MAX 6144
#define DLY_BBD_DIV 2
static uint8_t dly_bbd_tog = 0;
static float dly_aa_l = 0.0f, dly_aa_r = 0.0f;
#endif
static int16_t dly_buf_l[DLY_MAX];
static int16_t dly_buf_r[DLY_MAX];
static uint32_t dly_idx = 0;
static float dly_lp_l = 0.0f, dly_lp_r = 0.0f;
static float tape_wow_ph = 0.0f;

#define FDN_LINES 8
#define FDN_MAX 1152
static const uint16_t FDN_LEN[FDN_LINES] = {557, 617, 677, 739, 809, 877, 947, 1019};
#if defined(__EMSCRIPTEN__) || defined(__APPLE__) || defined(__linux__)
static float fdn_buf[FDN_LINES][FDN_MAX];
#define FDN_READ(l, i) (fdn_buf[l][i])
#define FDN_WRITE(l, i, v) (fdn_buf[l][i] = (v))
#else
static int16_t fdn_buf[FDN_LINES][FDN_MAX];
#define FDN_READ(l, i) ((float)fdn_buf[l][i] * (1.0f / 32768.0f))
#define FDN_WRITE(l, i, v) do { float _x = (v); if (_x > 0.999f) _x = 0.999f; if (_x < -0.999f) _x = -0.999f; fdn_buf[l][i] = (int16_t)(_x * 32767.0f); } while (0)
#endif
static uint16_t fdn_pos[FDN_LINES];
static float fdn_lp[FDN_LINES];
static float bh_mod_ph = 0.0f;

static float sub_ph = 0.0f, sub_env = 0.0f, sub_atk = 0.0f, sub_punch_env = 0.0f;
static float clk_env = 0.0f, clk_hp = 0.0f, clk_prev = 0.0f;
static float crush_hold = 0.0f;
static uint32_t crush_cnt = 0;
static float sin_ph_l = 0.0f, sin_ph_r = 0.0f, sin_ph_2 = 0.0f, sin_env = 0.0f, sin_cur_hz = 110.0f;

static float ms_timer = 0.0f;
static uint8_t seq_step = 0;
static uint8_t frozen_pattern[4][16];
static uint8_t scope_idx = 0;
static uint32_t scope_decim = 0;

static float bass_mono_lp = 0.0f;
static float hpf_l_x1 = 0.0f, hpf_l_y1 = 0.0f;
static float hpf_r_x1 = 0.0f, hpf_r_y1 = 0.0f;
static float lim_env = 1.0f;


static uint8_t sx_state = 0, sx_slot = 0, sx_hi = 0;
static uint32_t sx_pos = 0;
int dr_sysex_byte(uint8_t b) {
    if (b == 0xF0u) { sx_state = 1u; return 0; }
    if (b == 0xF7u) { int done = (sx_state == 6u && sx_pos > 0u) ? (int)(sx_slot + 1u) : 0; sx_state = 0u; return done; }
    if (b & 0x80u) { sx_state = 0u; return 0; }
    if (sx_state == 1u) { sx_state = (b == 0x7Du) ? 2u : 0u; }
    else if (sx_state == 2u) { sx_state = (b == 0x41u) ? 3u : 0u; }
    else if (sx_state == 3u) { sx_state = (b == 0x4Cu) ? 4u : 0u; }
    else if (sx_state == 4u) { if (b < 4u) { sx_slot = b; sx_pos = 0u; sx_state = 5u; } else sx_state = 0u; }
    else if (sx_state == 5u) { sx_hi = b; sx_state = 6u; }
    else if (sx_state == 6u) {
        if (sx_pos < GRN_LEN) {
            uint16_t u14 = ((uint16_t)(sx_hi & 0x7Fu) << 7) | (uint16_t)(b & 0x7Fu);
            grn_bank[4u + sx_slot][sx_pos++] = (int16_t)(((int32_t)u14 - 8192) * 4);
        }
        sx_state = 5u;
    }
    return 0;
}
void dr_layer_note(uint8_t layer, uint8_t note, uint8_t vel) {
    if (vel == 0) return;
    note = dr_quantize_note(note);
    uint8_t sc = dr_get_scale();
    float root = 24.0f + (dr_ctl.L[0].p[0] * (1.0f / 127.0f)) * 44.0f;
    int32_t oct = ((int32_t)note / 12) - 3; if (oct < 0) oct = 0; if (oct > 4) oct = 4;
    float hz = (sc == 0) ? (440.0f * powf(2.0f, ((float)note - 69.0f) * (1.0f / 12.0f))) : (root * SCALE_RATIOS[sc][note & 7u] * (float)(1u << oct));
    if (hz > 4000.0f) hz *= 0.5f;
    float vnorm = 0.45f + (float)vel * (0.55f / 127.0f);
    if (layer == 0u) {
        sub_env = vnorm; sub_atk = 0.0f; sub_punch_env = 1.0f;
    } else if (layer == 1u) {
        clk_live_hz = hz * 2.0f; clk_env = vnorm; dr_events++;
    } else if (layer == 2u) {
        live_grn_pit = powf(2.0f, ((float)note - 60.0f) * (1.0f / 12.0f));
        live_grn_hold = 0.85f;
        grn_spawn_timer = 0.0f;
        for (uint32_t b = 0; b < 3u; b++) {
            for (uint32_t g = 0; g < MAX_GRAINS; g++) {
                if (!grains[g].active) {
                    grains[g].pos = (float)((note * 137u + b * 311u) % (GRN_LEN - 64u));
                    grains[g].inc = 0.5f + (float)((note - 36) & 31) * 0.035f;
                    grains[g].phase = 0.0f;
                    grains[g].phase_inc = 1.0f / (0.14f * SR);
                    grains[g].pan = 0.2f + 0.3f * (float)b;
                    grains[g].active = 1;
                    break;
                }
            }
        }
    } else {
        sin_cur_hz = hz; sin_env = vnorm;
        send_mpe_freq(hz, vel);
    }
}
void dr_ext_note(uint8_t note, uint8_t vel) {
    dr_layer_note(3u, note, vel);
}
float dr_punch_fade(uint8_t b) {
    float x = (float)b * (1.0f / 127.0f);
    return 10.0f * x * x;
}

static void init_granular_banks(void) {
    for (uint32_t i = 0; i < GRN_LEN; i++) {
        float t = (float)i / (float)GRN_LEN;
        float env0 = sinf(t * 3.14159265f) * (0.55f + 0.45f * sinf(TWO_PI * 3.0f * t));
        grn_bank[0][i] = (int16_t)(sinf(TWO_PI * 7.0f * t) * env0 * 31000.0f);
        float burst = (t < 0.18f) ? expf(-14.0f * t) : ((t > 0.35f && t < 0.58f) ? expf(-12.0f * (t - 0.35f)) : ((t > 0.70f) ? expf(-10.0f * (t - 0.70f)) : 0.05f));
        float s1 = sinf(TWO_PI * 11.0f * t + 1.4f * sinf(TWO_PI * 33.0f * t)) * burst;
        grn_bank[1][i] = (int16_t)(s1 * 31500.0f);
        uint32_t h = (i * 2654435761u) ^ (i >> 4);
        float gate = ((i / 96u) % 3u == 0u) ? 1.0f : 0.12f;
        float s2 = (((h & 0xFFu) < 42u) ? (((h >> 8) & 1u) ? 1.0f : -1.0f) : (0.25f * sinf(TWO_PI * 19.0f * t))) * gate;
        grn_bank[2][i] = (int16_t)(s2 * 31000.0f);
        float s3 = (sinf(TWO_PI * 5.0f * t) * 0.65f + sinf(TWO_PI * 14.0f * t) * 0.35f) * expf(-2.6f * t);
        grn_bank[3][i] = (int16_t)(s3 * 31500.0f);
    }
    for (uint32_t s = 4; s < GRN_SLOTS; s++) {
        memcpy(grn_bank[s], grn_bank[s - 4], sizeof(grn_bank[0]));
    }
}

void dr_defaults(dr_ctl_t *c) {
    memset(c, 0, sizeof(*c));
    c->L[0].on = 1; c->L[0].p[0] = 35; c->L[0].p[1] = 65; c->L[0].p[2] = 40; c->L[0].p[3] = 108; c->L[0].dly_s = 0; c->L[0].verb_s = 12;
    c->L[1].on = 1; c->L[1].p[0] = 95; c->L[1].p[1] = 25; c->L[1].p[2] = 45; c->L[1].p[3] = 100; c->L[1].dly_s = 75; c->L[1].verb_s = 45;
    c->L[2].on = 1; c->L[2].p[0] = 0; c->L[2].p[1] = 60; c->L[2].p[2] = 72; c->L[2].p[3] = 114; c->L[2].tune = 8; c->L[2].glide = 118; c->L[2].pan = 64; c->L[2].push = 55; c->L[2].swell = 48; c->L[2].drift = 32; c->L[2].dly_s = 68; c->L[2].verb_s = 115;
    c->L[3].on = 1; c->L[3].p[0] = 64; c->L[3].p[1] = 55; c->L[3].p[2] = 70; c->L[3].p[3] = 88; c->L[3].dly_s = 55; c->L[3].verb_s = 95; c->L[3].tune = 32; c->glob[GL_DETUNE] = 20;
    c->fx[FX_TONE] = 35;
    c->fx[FX_TIME] = 48;
    c->fx[FX_FDBK] = 62;
    c->fx[FX_ECHO] = 55;
    c->fx[FX_SIZE] = 114;
    c->fx[FX_DAMP] = 68;
    c->fx[FX_MOD]  = 50;
    c->fx[FX_VERB] = 88;
    c->glob[GL_SUB]    = 64;
    c->glob[GL_UNREST] = 58;
    c->macro[MC_UNREST]= 58;
    c->mod[MOD_SPEED]  = 40;
    memcpy(c->pk, DR_PK_DEF, sizeof(DR_PK_DEF));
}

void dr_panic(void) {
    sub_env = 0.0f; clk_env = 0.0f; sin_env = 0.0f; live_grn_hold = 0.0f;
    memset(grains, 0, sizeof(grains)); for(uint8_t ch=0;ch<16;ch++) midi_send_cc(ch,123u,0u); memset(mpe_ch_note,0,sizeof(mpe_ch_note)); last_note_ch1=last_note_ch2=last_note_ch3=last_drum_mask=0;
}

void dr_init(void) {
    init_granular_banks();
    dr_panic();
    if (dr_ctl.L[0].p[3] == 0 && dr_ctl.L[1].p[3] == 0) {
        dr_defaults((dr_ctl_t *)&dr_ctl);
    }
    for (uint8_t s = 0; s < 16; s++) {
        frozen_pattern[0][s] = euclid_hit(s, 16, 4, 0);
        frozen_pattern[1][s] = euclid_hit(s, 16, 7, 2);
        frozen_pattern[2][s] = euclid_hit(s, 16, 3, 1);
        frozen_pattern[3][s] = euclid_hit(s, 16, 2, 4);
    }
}

static inline float fast_tanh(float x) {
    if (x > 3.0f) return 1.0f;
    if (x < -3.0f) return -1.0f;
    float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

void dr_render(float *lr, uint32_t n) {
    uint8_t on0 = dr_ctl.L[0].on, on1 = dr_ctl.L[1].on, on2 = dr_ctl.L[2].on, on3 = dr_ctl.L[3].on;
    float p0_0 = dr_ctl.L[0].p[0] * (1.0f / 127.0f);
    float p0_1 = dr_ctl.L[0].p[1] * (1.0f / 127.0f);
    float p0_2 = dr_ctl.L[0].p[2] * (1.0f / 127.0f);
    float lvl0 = (on0 || sub_env > 0.002f) ? (dr_ctl.L[0].p[3] * (1.0f / 127.0f)) : 0.0f;
    float p1_0 = dr_ctl.L[1].p[0] * (1.0f / 127.0f);
    float p1_1 = dr_ctl.L[1].p[1] * (1.0f / 127.0f);
    float p1_2 = dr_ctl.L[1].p[2] * (1.0f / 127.0f);
    float lvl1 = (on1 || clk_env > 0.002f) ? (dr_ctl.L[1].p[3] * (1.0f / 127.0f)) : 0.0f;
    uint8_t grn_slot = (uint8_t)((dr_ctl.L[2].p[0] * GRN_SLOTS) >> 7);
    if (grn_slot >= GRN_SLOTS) grn_slot = GRN_SLOTS - 1;
    float grn_size_ms = 20.0f + (dr_ctl.L[2].p[1] * (1.0f / 127.0f)) * 430.0f; float grn_dens_norm = dr_ctl.L[2].p[2] * (1.0f / 127.0f); float grn_tex_norm = dr_ctl.L[2].pan * (1.0f / 127.0f); float grn_scat_norm = dr_ctl.L[2].push * (1.0f / 127.0f); float grn_drift_norm = dr_ctl.L[2].swell * (1.0f / 127.0f); float grn_evol_norm = dr_ctl.L[2].drift * (1.0f / 127.0f);
    float grn_start_norm = (dr_ctl.L[2].tune * (1.0f / 127.0f)) * 0.90f;
    float grn_end_norm   = 0.08f + (dr_ctl.L[2].glide * (1.0f / 127.0f)) * 0.92f;
    if (grn_end_norm <= grn_start_norm + 0.06f) grn_end_norm = grn_start_norm + 0.06f;
    float lvl2 = (on2 || grains[0].active || grains[1].active || grains[2].active) ? (dr_ctl.L[2].p[3] * (1.0f / 127.0f)) : 0.0f;
    uint8_t scale_idx = dr_get_scale();
    uint8_t harm_idx = (uint8_t)((dr_ctl.L[3].p[0] * 8) >> 7);
    if (harm_idx > 7) harm_idx = 7;
    float phase_offset_ms = (dr_ctl.L[3].p[1] * (1.0f / 127.0f)) * 14.0f;
    float lvl3 = (on3 || sin_env > 0.002f) ? (dr_ctl.L[3].p[3] * (1.0f / 127.0f)) : 0.0f;
    float tension = (dr_ctl.glob[GL_UNREST] > dr_ctl.macro[MC_UNREST] ? dr_ctl.glob[GL_UNREST] : dr_ctl.macro[MC_UNREST]) * (1.0f / 127.0f);
    uint8_t freeze = dr_ctl.freeze;
    uint8_t capture = dr_ctl.capture;
    float root_hz = 22.0f + p0_0 * 30.0f;
    float sub_decay = 0.9985f + powf(p0_1, 0.45f) * 0.001485f;
    if (dr_ctl.L[0].p[2] != prev_cc_sub) { prev_cc_sub = dr_ctl.L[0].p[2]; midi_send_cc(0u, 1u, prev_cc_sub); }
    if (dr_ctl.L[1].p[2] != prev_cc_clk) { prev_cc_clk = dr_ctl.L[1].p[2]; midi_send_cc(1u, 12u, prev_cc_clk); }
    if (dr_ctl.L[2].p[1] != prev_cc_grn) { prev_cc_grn = dr_ctl.L[2].p[1]; midi_send_cc(2u, 14u, prev_cc_grn); }
    float bpm = 30.0f + (dr_ctl.mod[MOD_SPEED] * (1.0f / 127.0f)) * 150.0f; float step_ms = 15000.0f / bpm;
    float samples_per_step = step_ms * 0.001f * SR;
    uint8_t dly_mode = (uint8_t)(dr_ctl.fx[FX_TONE] >> 5);
    float dly_norm = dr_ctl.fx[FX_TIME] * (1.0f / 127.0f);
    uint32_t dly_samples = (uint32_t)(882.0f + dly_norm * (float)(DLY_MAX - 1024));
    float dly_fdbk = (dly_mode == 2) ? (0.85f + (dr_ctl.fx[FX_FDBK] * (1.0f / 127.0f)) * 0.148f)
                                     : ((dr_ctl.fx[FX_FDBK] * (1.0f / 127.0f)) * 0.88f);
    float dly_send = dr_ctl.fx[FX_ECHO] * (1.0f / 127.0f);
    float bh_grav = dr_ctl.fx[FX_SIZE] * (1.0f / 127.0f);
    float bh_room = dr_ctl.fx[FX_DAMP] * (1.0f / 127.0f);
    float bh_mod  = dr_ctl.fx[FX_MOD]  * (1.0f / 127.0f);
    float bh_size = 0.76f + bh_grav * 0.238f;
    if (freeze) bh_size = 0.9995f;
    float bh_mix = dr_ctl.fx[FX_VERB] * (1.0f / 127.0f);
    uint32_t crush_step = 1u + (uint32_t)(p1_2 * 28.0f);
    float crush_bits = 16.0f - p1_2 * 11.0f;
    float crush_scale = powf(2.0f, crush_bits);
    float pk0 = 0.0f, pk1 = 0.0f, pk2 = 0.0f, pk3 = 0.0f, pk_tot = 0.0f;

    for (uint32_t i = 0; i < n; i++) {
        ms_timer += 1.0f;
        if (ms_timer >= samples_per_step) {
            ms_timer -= samples_per_step;
            seq_step = (uint8_t)((seq_step + 1u) & 15u);
            uint8_t t0 = 0, t1 = 0, t2 = 0, t3 = 0;
            if (freeze) {
                t0 = frozen_pattern[0][seq_step];
                t1 = frozen_pattern[1][seq_step];
                t2 = frozen_pattern[2][seq_step];
                t3 = frozen_pattern[3][seq_step];
            } else {
                float r = quantum_randf();
                if (r < (0.45f - tension * 0.25f)) markov_state = 0;
                else if (r < 0.65f) markov_state = 1;
                else if (r < (0.85f + tension * 0.12f)) markov_state = 2;
                else markov_state = 3;
                uint8_t hits_clk = (uint8_t)(2 + tension * 10.0f);
                uint8_t sub_hits = 2u + (uint8_t)((dr_ctl.L[0].tune * 6u) >> 7); uint8_t sub_div = (dr_ctl.L[0].glide < 24) ? 2u : 1u; float sub_prob = 0.55f + (dr_ctl.L[0].drift * (0.45f / 127.0f)); t0 = ((seq_step % sub_div) == 0u) && euclid_hit(seq_step / sub_div, 16, sub_hits, (uint8_t)(markov_state * 3u)) && (quantum_randf() < sub_prob);
                t1 = euclid_hit(seq_step, 16, hits_clk, 1) && (markov_state == 2 || quantum_randf() < tension);
                t2 = euclid_hit(seq_step, 12, 3, 2) && (markov_state == 3 || quantum_randf() < 0.35f);
                t3 = (scale_idx == 0) ? (seq_step == 0 || (seq_step == 8 && tension > 0.5f)) : (euclid_hit(seq_step, 16, (uint8_t)(2 + tension * 6.0f), 3) && (quantum_randf() < (0.45f + tension * 0.5f)));
                frozen_pattern[0][seq_step] = t0;
                frozen_pattern[1][seq_step] = t1;
                frozen_pattern[2][seq_step] = t2;
frozen_pattern[3][seq_step] = t3;
}
if (last_drum_mask & 1u) midi_send_note_off(9u, 36u);
if (last_drum_mask & 2u) midi_send_note_off(9u, 38u);
if (last_drum_mask & 4u) midi_send_note_off(9u, 42u);
if (last_drum_mask & 8u) midi_send_note_off(9u, 39u);
last_drum_mask = 0;
if (t0 && on0 && lvl0 > 0.01f) { sub_env = 1.0f; sub_atk = 0.0f; sub_punch_env = 1.0f; if (last_note_ch1) midi_send_note_off(0u, last_note_ch1); int32_t n1 = (int32_t)floorf(69.0f + 12.0f * log2f(root_hz / 440.0f) + 0.5f); if (n1 < 24) n1 = 24; if (n1 > 60) n1 = 60; last_note_ch1 = (uint8_t)n1; midi_send_note_on(0u, last_note_ch1, (uint8_t)(lvl0 * 127.0f)); midi_send_note_on(9u, 36u, (uint8_t)(lvl0 * 120.0f)); last_drum_mask |= 1u; }
if (t1 && on1 && lvl1 > 0.01f) { clk_env = 1.0f; clk_live_hz = 180.0f + p1_0 * p1_0 * 5000.0f; dr_events++; if (last_note_ch2) midi_send_note_off(1u, last_note_ch2); last_note_ch2 = (uint8_t)(60u + (seq_step & 7u)); midi_send_note_on(1u, last_note_ch2, (uint8_t)(lvl1 * 127.0f)); uint8_t dn = (seq_step & 3u) == 2u ? 38u : 42u; midi_send_note_on(9u, dn, (uint8_t)(lvl1 * 115.0f)); last_drum_mask |= (dn == 38u) ? 2u : 4u; }
if (t2 && lvl2 > 0.01f) { grn_spawn_timer = 0.0f; if (last_note_ch3) midi_send_note_off(2u, last_note_ch3); last_note_ch3 = (uint8_t)(48u + grn_slot * 3u + (seq_step & 3u)); midi_send_note_on(2u, last_note_ch3, (uint8_t)(lvl2 * 120.0f)); midi_send_note_on(9u, 39u, (uint8_t)(lvl2 * 105.0f)); last_drum_mask |= 8u; }
if (t3 && on3 && lvl3 > 0.01f) { sin_env = 1.0f; if (scale_idx == 0) { saka_deg = harm_idx; saka_oct = 2u; } else { float mr = quantum_randf(); if (mr < 0.35f) saka_deg = (uint8_t)((saka_deg + 1u) & 7u); else if (mr < 0.65f) saka_deg = (uint8_t)((saka_deg + 7u) & 7u); else if (mr < 0.85f) saka_deg = (uint8_t)((saka_deg + 2u) & 7u); else saka_deg = harm_idx; saka_oct = (quantum_randf() < (0.25f + tension * 0.35f)) ? (uint8_t)(2u + ((uint8_t)(quantum_randf() * 3.0f))) : 2u; } float om = (scale_idx == 14) ? powf(3.0f, (float)(saka_oct - 1)) : (float)(1u << saka_oct); sin_cur_hz = root_hz * SCALE_RATIOS[scale_idx][saka_deg] * om; if (sin_cur_hz > 3500.0f) sin_cur_hz *= 0.5f; send_mpe_freq(sin_cur_hz, (uint8_t)(lvl3 * 122.0f)); }
}
float punch_amt = 0.5f + (dr_ctl.L[0].swell * (2.8f / 127.0f));
        float inst_sub_hz = root_hz * (1.0f + punch_amt * sub_punch_env * sub_punch_env);
        sub_ph += inst_sub_hz * INV_SR; if (sub_ph >= 1.0f) sub_ph -= 1.0f;
        sub_punch_env *= 0.9985f;
        if (sub_atk < 1.0f) sub_atk += (1.0f / (0.0015f * SR));
        if (sub_atk > 1.0f) sub_atk = 1.0f;
        float sub_boost = 0.35f + (dr_ctl.glob[GL_SUB] * (0.65f / 127.0f));
        float raw_sub = sinf(TWO_PI * sub_ph) * 1.15f + sinf(TWO_PI * sub_ph * 0.5f) * sub_boost + 0.18f * sinf(TWO_PI * sub_ph * 2.0f) * sub_punch_env;
        float s_sub = fast_tanh(raw_sub * sub_env * sub_atk * (2.1f + p0_2 * 3.6f)) * lvl0 * 1.85f;
        sub_env *= sub_decay;
float noise_raw = (quantum_randf() * 2.0f - 1.0f);
float hp = noise_raw - clk_prev + 0.88f * clk_hp;
clk_prev = noise_raw;
clk_hp = hp;
float cur_clk_hz = 180.0f + p1_0 * p1_0 * 5000.0f;
clk_live_ph += cur_clk_hz * INV_SR; if (clk_live_ph >= 1.0f) clk_live_ph -= 1.0f;
float s_clk = (hp * 0.65f + sinf(TWO_PI * clk_live_ph) * 0.55f) * clk_env;
float clk_decay = 0.985f + p1_1 * 0.013f;
clk_env *= clk_decay;
if (p1_2 > 0.03f) {
if (++crush_cnt >= crush_step) {
crush_cnt = 0;
crush_hold = floorf(s_clk * crush_scale) / crush_scale;
}
s_clk = crush_hold;
}
s_clk = fast_tanh(s_clk * 2.8f) * lvl1 * 1.45f;
float scan_hz = 0.05f + grn_drift_norm * 1.15f;
        grn_scan_ph += scan_hz * INV_SR;
        if (grn_scan_ph >= 2.0f) grn_scan_ph -= 2.0f;
        float tri_pos = grn_scan_ph <= 1.0f ? grn_scan_ph : (2.0f - grn_scan_ph);
        float span = grn_end_norm - grn_start_norm;
        float head_norm = grn_start_norm + tri_pos * span;
        uint32_t max_act = 1u + (uint32_t)(grn_dens_norm * 11.0f);
        float grain_rate = 0.35f + grn_dens_norm * 11.5f;
        grn_spawn_timer -= grain_rate * INV_SR;
        if (!on2) { for (uint32_t g = 0; g < MAX_GRAINS; g++) grains[g].active = 0; lvl2 *= 0.990f; }
        if (grn_spawn_timer <= 0.0f && on2 && lvl2 > 0.01f) {
            grn_spawn_timer += 1.0f;
            uint32_t act = 0;
            for (uint32_t g = 0; g < MAX_GRAINS; g++) if (grains[g].active) act++;
            if (act < max_act) {
                for (uint32_t g = 0; g < MAX_GRAINS; g++) {
                    if (!grains[g].active) {
                        float g_samps = grn_size_ms * 0.001f * SR; if (g_samps < 2646.0f) g_samps = 2646.0f;
                        float jitter = (quantum_randf() - 0.5f) * grn_scat_norm * span;
                        float pos_n = head_norm + jitter;
                        if (pos_n < grn_start_norm) pos_n = grn_start_norm;
                        if (pos_n > grn_end_norm) pos_n = grn_end_norm;
                        float pit = 1.0f + (quantum_randf() - 0.5f) * grn_evol_norm * 0.85f;
                        if (grn_evol_norm > 0.65f && quantum_randf() < 0.25f) pit *= 0.5f;
                        grains[g].pos = pos_n * (float)(GRN_LEN - 16);
                        grains[g].inc = pit * (0.5f + grn_tex_norm * 1.0f);
                        grains[g].phase = 0.0f;
                        grains[g].phase_inc = 1.0f / g_samps;
                        grains[g].pan = 0.5f + (quantum_randf() - 0.5f) * (0.3f + grn_scat_norm * 0.7f);
                        grains[g].active = 1;
                        break;
                    }
                }
            }
        }
float s_grn_l = 0.0f, s_grn_r = 0.0f;
float win_lo = grn_start_norm * (float)(GRN_LEN - 2);
        float win_hi = grn_end_norm * (float)(GRN_LEN - 2);
        if (win_hi <= win_lo + 8.0f) win_hi = win_lo + 8.0f;
        for (uint32_t g = 0; g < MAX_GRAINS; g++) {
            if (grains[g].active) {
                if (grains[g].pos < win_lo) grains[g].pos = win_lo;
                if (grains[g].pos >= win_hi) grains[g].pos = win_lo + (grains[g].pos - win_hi);
                uint32_t idx = (uint32_t)grains[g].pos;
                if (idx >= GRN_LEN) idx = GRN_LEN - 1u;
                float win = 0.5f * (1.0f - cosf(TWO_PI * grains[g].phase));
                float smp = (float)grn_bank[grn_slot][idx] * (1.0f / 32768.0f) * win;
                s_grn_l += smp * (1.0f - grains[g].pan);
                s_grn_r += smp * grains[g].pan;
                grains[g].pos += grains[g].inc;
                grains[g].phase += grains[g].phase_inc;
                if (grains[g].phase >= 1.0f) grains[g].active = 0;
            }
        }
s_grn_l = fast_tanh(s_grn_l * 2.2f) * lvl2 * 1.45f;
        s_grn_r = fast_tanh(s_grn_r * 2.2f) * lvl2 * 1.45f;
sin_ph_l += sin_cur_hz * INV_SR; if (sin_ph_l >= 1.0f) sin_ph_l -= 1.0f;
sin_ph_2 += (sin_cur_hz * 2.0f) * INV_SR; if (sin_ph_2 >= 1.0f) sin_ph_2 -= 1.0f;
float phase_shift = (phase_offset_ms * 0.001f) * sin_cur_hz;
float ph_r = sin_ph_l + phase_shift; ph_r -= floorf(ph_r);
float bell_wave = (scale_idx > 0) ? (sinf(TWO_PI * sin_ph_2) * 0.28f * sin_env * sin_env) : 0.0f;
float s_sin_l = (sinf(TWO_PI * sin_ph_l) + bell_wave) * sin_env * lvl3 * 0.45f;
float s_sin_r = (sinf(TWO_PI * ph_r) + bell_wave) * sin_env * lvl3 * 0.45f;
sin_env *= (scale_idx > 0) ? 0.99991f : 0.99985f;
float ds0 = dr_ctl.L[0].dly_s * (1.0f / 127.0f), ds1 = dr_ctl.L[1].dly_s * (1.0f / 127.0f), ds2 = dr_ctl.L[2].dly_s * (1.0f / 127.0f), ds3 = dr_ctl.L[3].dly_s * (1.0f / 127.0f);
        float vs0 = dr_ctl.L[0].verb_s * (1.0f / 127.0f), vs1 = dr_ctl.L[1].verb_s * (1.0f / 127.0f), vs2 = dr_ctl.L[2].verb_s * (1.0f / 127.0f), vs3 = dr_ctl.L[3].verb_s * (1.0f / 127.0f);
        float wet_in_l = s_sub * ds0 + s_clk * ds1 + s_grn_l * ds2 + s_sin_l * ds3;
        float wet_in_r = s_sub * ds0 + s_clk * ds1 + s_grn_r * ds2 + s_sin_r * ds3;
tape_wow_ph += 0.35f * INV_SR;
if (tape_wow_ph >= 1.0f) tape_wow_ph -= 1.0f;
int32_t mod_offset = (dly_mode == 1) ? (int32_t)(sinf(TWO_PI * tape_wow_ph) * 28.0f) : 0;
uint32_t read_idx = (dly_idx + DLY_MAX - dly_samples + (uint32_t)mod_offset) % DLY_MAX;
float dl = (float)dly_buf_l[read_idx] * (1.0f / 32768.0f);
float dr = (float)dly_buf_r[read_idx] * (1.0f / 32768.0f);
float fb_l = dl, fb_r = dr;
if (dly_mode == 0) {
float tmp = fb_l; fb_l = fb_r; fb_r = tmp;
} else if (dly_mode == 1) {
dly_lp_l += 0.22f * (fb_l - dly_lp_l);
dly_lp_r += 0.22f * (fb_r - dly_lp_r);
fb_l = fast_tanh(dly_lp_l * 1.25f);
fb_r = fast_tanh(dly_lp_r * 1.25f);
} else if (dly_mode == 3) {
fb_l = floorf(fb_l * 16.0f) * 0.0625f;
fb_r = floorf(fb_r * 16.0f) * 0.0625f;
}
float write_l = fast_tanh(wet_in_l * dly_send + fb_l * dly_fdbk);
float write_r = fast_tanh(wet_in_r * dly_send + fb_r * dly_fdbk);
#if DLY_BBD_DIV == 2
dly_aa_l += 0.45f * (write_l - dly_aa_l);
dly_aa_r += 0.45f * (write_r - dly_aa_r);
if ((dly_bbd_tog ^= 1u) == 0u) {
    dly_buf_l[dly_idx] = (int16_t)(dly_aa_l * 32000.0f);
    dly_buf_r[dly_idx] = (int16_t)(dly_aa_r * 32000.0f);
    dly_idx = (dly_idx + 1u) % DLY_MAX;
}
#else
dly_buf_l[dly_idx] = (int16_t)(write_l * 32000.0f);
dly_buf_r[dly_idx] = (int16_t)(write_r * 32000.0f);
dly_idx = (dly_idx + 1u) % DLY_MAX;
#endif
float rev_in = (s_sub * vs0 + s_clk * vs1 + (s_grn_l + s_grn_r) * 0.5f * vs2 + (s_sin_l + s_sin_r) * 0.5f * vs3 + (dl + dr) * 0.95f) * 0.32f;
float fdn_sum_l = 0.0f, fdn_sum_r = 0.0f;
float fdn_avg = 0.0f;
for (uint32_t k = 0; k < FDN_LINES; k++) {
float v = FDN_READ(k, fdn_pos[k]);
fdn_lp[k] += 0.35f * (v - fdn_lp[k]);
fdn_avg += fdn_lp[k];
if (k & 1u) fdn_sum_r += fdn_lp[k]; else fdn_sum_l += fdn_lp[k];
}
fdn_avg *= (2.0f / (float)FDN_LINES);
bh_mod_ph += (0.28f + bh_mod * 1.45f) * INV_SR;
        if (bh_mod_ph >= 1.0f) bh_mod_ph -= 1.0f;
        float mod_s = sinf(TWO_PI * bh_mod_ph) * (bh_mod * 14.0f);
        for (uint32_t k = 0; k < FDN_LINES; k++) {
            uint32_t len_k = (uint32_t)((float)FDN_LEN[k] * (0.55f + bh_room * 0.45f));
            if (len_k < 120u) len_k = 120u; if (len_k >= FDN_MAX) len_k = FDN_MAX - 1u;
            int32_t m_off = (k & 1u) ? (int32_t)mod_s : -(int32_t)mod_s;
            uint32_t r_pos = (fdn_pos[k] + len_k + (uint32_t)m_off) % len_k;
            float v_mod = fdn_buf[k][r_pos];
            float fb = (fdn_avg - (fdn_lp[k] * 0.5f + v_mod * 0.5f)) * bh_size + rev_in;
            FDN_WRITE(k, fdn_pos[k], fast_tanh(fb));
            fdn_pos[k]++;
            if (fdn_pos[k] >= len_k) fdn_pos[k] = 0;
        }
float out_l = s_sub + wet_in_l + dl * 0.65f + fdn_sum_l * bh_mix * 0.45f;
float out_r = s_sub + wet_in_r + dr * 0.65f + fdn_sum_r * bh_mix * 0.45f;
if (capture) {
float cap_s = fast_tanh((out_l + out_r) * 0.5f);
grn_bank[cap_active_slot][cap_write_pos] = (int16_t)(cap_s * 30000.0f);
cap_write_pos = (cap_write_pos + 1u) % GRN_LEN;
}
float mid = 0.5f * (out_l + out_r);
float side = 0.5f * (out_l - out_r);
bass_mono_lp += 0.0155f * (mid - bass_mono_lp);
float mid_hi = mid - bass_mono_lp;
out_l = bass_mono_lp + mid_hi + side;
out_r = bass_mono_lp + mid_hi - side;
float y_l = 0.9986f * (hpf_l_y1 + out_l - hpf_l_x1);
hpf_l_x1 = out_l; hpf_l_y1 = y_l;
float y_r = 0.9986f * (hpf_r_y1 + out_r - hpf_r_x1);
hpf_r_x1 = out_r; hpf_r_y1 = y_r;
y_l = fast_tanh(y_l * 1.12f);
y_r = fast_tanh(y_r * 1.12f);
float abs_pk = fabsf(y_l) > fabsf(y_r) ? fabsf(y_l) : fabsf(y_r);
float target_g = (abs_pk > 0.891f) ? (0.891f / abs_pk) : 1.0f;
if (target_g < lim_env) lim_env = target_g;
else lim_env += 0.0012f * (1.0f - lim_env);
y_l *= lim_env;
y_r *= lim_env;
lr[2u * i]     = y_l;
lr[2u * i + 1] = y_r;
quantum_harvest(y_l - y_r, i ^ seq_step);
if (fabsf(s_sub) > pk0) pk0 = fabsf(s_sub);
if (fabsf(s_clk) > pk1) pk1 = fabsf(s_clk);
if (fabsf(s_grn_l) > pk2) pk2 = fabsf(s_grn_l);
if (fabsf(s_sin_l) > pk3) pk3 = fabsf(s_sin_l);
if (abs_pk > pk_tot) pk_tot = abs_pk;
if (++scope_decim >= 16u) {
scope_decim = 0;
int32_t sv = (int32_t)(y_l * 120.0f);
if (sv > 127) sv = 127; else if (sv < -127) sv = -127;
dr_scope[scope_idx] = (int8_t)sv;
scope_idx = (uint8_t)((scope_idx + 1u) & 63u);
}
}
dr_meter[0] = (uint8_t)(pk0 * 255.0f);
dr_meter[1] = (uint8_t)(pk1 * 255.0f);
dr_meter[2] = (uint8_t)(pk2 * 255.0f);
dr_meter[3] = (uint8_t)(pk3 * 255.0f);
dr_meter[4] = (uint8_t)(pk_tot * 255.0f);
    dr_euc_step = seq_step & 15u;
    uint8_t sh0 = 2u + (uint8_t)((dr_ctl.L[0].tune * 6u) >> 7);
    uint8_t sh1 = 3u + (uint8_t)((dr_ctl.L[1].p[1] * 11u) >> 7);
    uint8_t sh2 = 2u + (uint8_t)((dr_ctl.L[2].p[2] * 9u) >> 7);
    uint8_t sh3 = 2u + (uint8_t)((dr_ctl.L[3].p[2] * 10u) >> 7);
    uint16_t m0 = 0, m1 = 0, m2 = 0, m3 = 0;
    for (uint8_t st = 0; st < 16u; st++) {
        if (euclid_hit(st, 16u, sh0, (uint8_t)(markov_state * 3u))) m0 |= (uint16_t)(1u << st);
        if (euclid_hit(st, 16u, sh1, 2u)) m1 |= (uint16_t)(1u << st);
        if (euclid_hit(st, 16u, sh2, 1u)) m2 |= (uint16_t)(1u << st);
        if (euclid_hit(st, 16u, sh3, 4u)) m3 |= (uint16_t)(1u << st);
    }
    dr_euc_mask[0] = m0; dr_euc_mask[1] = m1; dr_euc_mask[2] = m2; dr_euc_mask[3] = m3;
    for (uint32_t w = 0; w < 240u; w++) {
        uint32_t s0 = (w * GRN_LEN) / 240u;
        uint32_t s1 = ((w + 1u) * GRN_LEN) / 240u;
        int32_t pk = 0;
        for (uint32_t si = s0; si < s1; si++) {
            int32_t av = grn_bank[grn_slot][si] < 0 ? -grn_bank[grn_slot][si] : grn_bank[grn_slot][si];
            if (av > pk) pk = av;
        }
        int32_t v = pk >> 8; if (v > 127) v = 127;
        dr_grn_wave[w] = (int8_t)v;
    }
    dr_grn_cursor[0] = (uint8_t)(grn_start_norm * 239.0f);
    dr_grn_cursor[1] = (uint8_t)(grn_end_norm * 239.0f);
    float tri_v = grn_scan_ph <= 1.0f ? grn_scan_ph : (2.0f - grn_scan_ph); float hp = grn_start_norm + tri_v * (grn_end_norm - grn_start_norm);
    if (hp < 0.0f) hp = 0.0f; if (hp > 1.0f) hp = 1.0f;
    dr_grn_cursor[2] = (uint8_t)(hp * 239.0f);
    for (uint32_t g = 0; g < 12u; g++) {
        if (grains[g].active) {
            float gp = grains[g].pos * (1.0f / (float)GRN_LEN);
            if (gp < 0.0f) gp = 0.0f; if (gp > 1.0f) gp = 1.0f;
            dr_grn_grains[g] = (uint8_t)(1u + gp * 238.0f); float env_y = sinf(grains[g].phase * 3.14159265f); dr_grn_gy[g] = (int8_t)((grains[g].pan - 0.5f) * 2.0f * env_y * 120.0f); } else { dr_grn_grains[g] = 0u; dr_grn_gy[g] = 0; }
    }
}
