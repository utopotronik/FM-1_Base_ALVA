/* SPDX-License-Identifier: MPL-2.0
 * ALVA DSP Engine - Utopotronik Industrial Audio Systems
 * 4-Band Frequency Architecture (SUB, CLK, GRN, SIN) + Euclidean & Quantum Entropy (Von Neumann + Markov)
 * + 8-Slot Granular (Bank A Factory / Bank B User) + 4-Mode Delay (Ping, Eno Tape, Fripp Loop, Crush)
 * + VOID Blackhole Reverb + 4-Stage Live PA Master Chain.
 * Strictly 32-bit float (AC79 FPU compliant). */

#include "drone_dsp.h"
#include <math.h>
#include <string.h>

#define SR 44100.0f
#define INV_SR (1.0f / SR)
#define TWO_PI 6.28318530718f

/* --- Exported State for UI & Hardware --- */
volatile dr_ctl_t dr_ctl;
volatile uint8_t dr_meter[DR_LAYERS + 1];
volatile int8_t dr_scope[64];
volatile uint32_t dr_events = 0;

const uint8_t DR_PK_DEF[PU_N][4] = {
    {90, 40, 20, 10}, {100, 80, 60, 20}, {110, 90, 70, 15}, {60, 80, 50, 20},
    {127, 100, 40, 30}, {90, 110, 80, 25}, {80, 90, 60, 15}, {70, 70, 50, 10},
    {100, 50, 80, 10}, {64, 64, 64, 5}, {110, 90, 70, 15}, {80, 80, 60, 20}
};

/* --- Hardware Quantum Entropy Engine (Von Neumann + Markov) --- */
static uint32_t q_lfsr = 0xA17A2026u;
static uint32_t q_pool = 0x55AA33CCu;
static uint8_t q_bit_buf = 0;
static uint8_t q_bit_cnt = 0;
static uint8_t markov_state = 0; /* 0: Silence, 1: Sub Pulse, 2: Click Cluster, 3: Granular Swell */

static inline void quantum_harvest(float audio_noise, uint32_t jitter_seed) {
    /* Extract LSB thermal/circuit noise from audio path and timing jitter */
    union { float f; uint32_t u; } conv;
    conv.f = audio_noise;
    uint32_t raw = (conv.u ^ jitter_seed ^ (q_lfsr >> 7)) & 3u;
    /* Von Neumann debiasing extractor: 01 -> 0, 10 -> 1, 00/11 -> discard */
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
    uint32_t r = q_pool ^ q_lfsr;
    q_lfsr = q_lfsr * 1664525u + 1013904223u;
    return (float)(r & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

/* --- Euclidean Rhythm Generator (Bjorklund approximation) --- */
static inline uint8_t euclid_hit(uint8_t step, uint8_t steps, uint8_t hits, uint8_t rot) {
    if (hits == 0 || steps == 0) return 0;
    if (hits >= steps) return 1;
    uint8_t s = (uint8_t)((step + rot) % steps);
    return (((uint32_t)s * (uint32_t)hits) % (uint32_t)steps) < (uint32_t)hits ? 1u : 0u;
}

/* --- Granular Memory: 4 Bank A (Factory) + 4 Bank B (User Slots) --- */
#define GRN_SLOTS 8
#define GRN_LEN 2048
#define MAX_GRAINS 6
static int16_t grn_bank[GRN_SLOTS][GRN_LEN];
static uint32_t cap_write_pos = 0;
static uint8_t cap_active_slot = 4; /* Bank B Slot 1 (index 4) */

typedef struct {
    float pos;
    float inc;
    float phase;
    float phase_inc;
    float pan;
    uint8_t active;
} grain_t;
static grain_t grains[MAX_GRAINS];
static float grn_spawn_timer = 0.0f;

/* --- 4-Mode Delay Buffer (Max ~1.0s mono 16-bit to preserve AC79 SRAM) --- */
#define DLY_MAX 44100
static int16_t dly_buf_l[DLY_MAX];
static int16_t dly_buf_r[DLY_MAX];
static uint32_t dly_idx = 0;
static float dly_lp_l = 0.0f, dly_lp_r = 0.0f;
static float tape_wow_ph = 0.0f;

/* --- VOID Reverb (8-Line Modulated FDN inspired by Eventide Blackhole) --- */
#define FDN_LINES 8
#define FDN_MAX 1152
static const uint16_t FDN_LEN[FDN_LINES] = {557, 617, 677, 739, 809, 877, 947, 1019};
static float fdn_buf[FDN_LINES][FDN_MAX];
static uint16_t fdn_pos[FDN_LINES];
static float fdn_lp[FDN_LINES];
static float fdn_mod_ph = 0.0f;

/* --- Synthesis & Sequencer State --- */
static float sub_ph = 0.0f, sub_env = 0.0f, sub_atk = 0.0f;
static float clk_env = 0.0f, clk_hp = 0.0f, clk_prev = 0.0f;
static float crush_hold = 0.0f;
static uint32_t crush_cnt = 0;
static float sin_ph_l = 0.0f, sin_ph_r = 0.0f, sin_env = 0.0f;

static float ms_timer = 0.0f;
static uint8_t seq_step = 0;
static uint8_t frozen_pattern[4][16];
static uint8_t was_frozen = 0;
static uint8_t scope_idx = 0;
static uint32_t scope_decim = 0;

/* --- Live Master Chain State --- */
static float bass_mono_lp = 0.0f;
static float hpf_l_x1 = 0.0f, hpf_l_y1 = 0.0f;
static float hpf_r_x1 = 0.0f, hpf_r_y1 = 0.0f;
static float lim_env = 1.0f;

/* Harmonic Ratios for Musical Cohesion without Melody */
static const float HARM_RATIOS[8] = {1.0f, 1.5f, 2.0f, 2.5f, 3.0f, 4.0f, 5.0f, 7.0f};

float dr_punch_fade(uint8_t b) {
    float x = (float)b * (1.0f / 127.0f);
    return 10.0f * x * x;
}

static void init_granular_banks(void) {
    for (uint32_t i = 0; i < GRN_LEN; i++) {
        float t = (float)i / (float)GRN_LEN;
        float env = sinf(t * 3.14159265f);
        /* A1: Lab Pure Harmonic Sine Burst */
        float s0 = sinf(TWO_PI * 16.0f * t) * 0.7f + sinf(TWO_PI * 48.0f * t) * 0.3f;
        grn_bank[0][i] = (int16_t)(s0 * env * 28000.0f);
        /* A2: Electromagnetic Transformer Hum */
        float s1 = tanhf(2.5f * sinf(TWO_PI * 9.0f * t + 0.5f * sinf(TWO_PI * 27.0f * t)));
        grn_bank[1][i] = (int16_t)(s1 * env * 26000.0f);
        /* A3: Electrostatic Clicks & Micro-Glitch */
        uint32_t h = (i * 2654435761u) ^ (i >> 3);
        float s2 = ((h & 0xFFu) < 28u) ? (((h >> 8) & 1u) ? 0.95f : -0.95f) : 0.0f;
        grn_bank[2][i] = (int16_t)(s2 * 30000.0f);
        /* A4: Crystalline Bell / Glass Resonance */
        float s3 = sinf(TWO_PI * 31.0f * t) * expf(-3.0f * t) + sinf(TWO_PI * 73.0f * t) * expf(-5.0f * t);
        grn_bank[3][i] = (int16_t)(s3 * 24000.0f);
    }
    /* Initialize Bank B User Slots (4..7) with subtle harmonic textures until captured/loaded */
    for (uint32_t s = 4; s < GRN_SLOTS; s++) {
        memcpy(grn_bank[s], grn_bank[s - 4], sizeof(grn_bank[0]));
    }
}

void dr_defaults(dr_ctl_t *c) {
    memset(c, 0, sizeof(*c));
    /* Layer 0: SUB-BASS (Root 45Hz, Decay, Drive, Level) */
    c->L[0].on = 1; c->L[0].p[0] = 35; c->L[0].p[1] = 65; c->L[0].p[2] = 40; c->L[0].p[3] = 108;
    /* Layer 1: CLICK / RHYTHM (Tone, Pulse Width, Biscuit Crush, Level) */
    c->L[1].on = 1; c->L[1].p[0] = 95; c->L[1].p[1] = 25; c->L[1].p[2] = 45; c->L[1].p[3] = 100;
    /* Layer 2: GRANULAR (Slot 0..7, Position, Size/Density, Level) */
    c->L[2].on = 1; c->L[2].p[0] = 0;  c->L[2].p[1] = 50; c->L[2].p[2] = 75; c->L[2].p[3] = 92;
    /* Layer 3: SINE PHASE (Harmonic Ratio, Stereo Phase L/R ms, Swell, Level) */
    c->L[3].on = 1; c->L[3].p[0] = 64; c->L[3].p[1] = 55; c->L[3].p[2] = 70; c->L[3].p[3] = 88;

    /* FX Defaults: Eno Tape / Ping-Pong + Blackhole Reverb */
    c->fx[FX_TONE] = 35;  /* Delay Mode: 0..31 Ping, 32..63 Eno Tape, 64..95 Fripp Loop, 96..127 Crush */
    c->fx[FX_TIME] = 48;  /* ~250ms */
    c->fx[FX_FDBK] = 62;  /* Lush repeats */
    c->fx[FX_ECHO] = 55;  /* Delay Send */
    c->fx[FX_SIZE] = 95;  /* Large Blackhole space */
    c->fx[FX_DAMP] = 45;
    c->fx[FX_MOD]  = 50;
    c->fx[FX_VERB] = 65;  /* Blackhole Mix */

    /* Global & Quantum Entropy Defaults */
    c->glob[GL_SUB]    = 64;  /* Bass Mono 110Hz */
    c->glob[GL_UNREST] = 58;  /* Quantum Tension active immediately */
    c->macro[MC_UNREST]= 58;
    c->mod[MOD_SPEED]  = 40;  /* Step Grid = 100ms (150 BPM equivalent) */
    memcpy(c->pk, DR_PK_DEF, sizeof(DR_PK_DEF));
}

void dr_panic(void) {
    sub_env = 0.0f; clk_env = 0.0f; sin_env = 0.0f;
    memset(grains, 0, sizeof(grains));
    memset(dly_buf_l, 0, sizeof(dly_buf_l));
    memset(dly_buf_r, 0, sizeof(dly_buf_r));
    memset(fdn_buf, 0, sizeof(fdn_buf));
}

void dr_init(void) {
    init_granular_banks();
    dr_panic();
    if (dr_ctl.L[0].p[3] == 0 && dr_ctl.L[1].p[3] == 0) {
        dr_defaults((dr_ctl_t *)&dr_ctl);
    }
    /* Seed initial coherent Alva Noto Euclidean pattern */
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
    /* Snapshot volatile parameters once per audio block (click-free) */
    uint8_t on0 = dr_ctl.L[0].on, on1 = dr_ctl.L[1].on, on2 = dr_ctl.L[2].on, on3 = dr_ctl.L[3].on;
    float p0_0 = dr_ctl.L[0].p[0] * (1.0f / 127.0f);
    float p0_1 = dr_ctl.L[0].p[1] * (1.0f / 127.0f);
    float p0_2 = dr_ctl.L[0].p[2] * (1.0f / 127.0f);
    float lvl0 = on0 ? (dr_ctl.L[0].p[3] * (1.0f / 127.0f)) : 0.0f;

    float p1_0 = dr_ctl.L[1].p[0] * (1.0f / 127.0f);
    float p1_1 = dr_ctl.L[1].p[1] * (1.0f / 127.0f);
    float p1_2 = dr_ctl.L[1].p[2] * (1.0f / 127.0f);
    float lvl1 = on1 ? (dr_ctl.L[1].p[3] * (1.0f / 127.0f)) : 0.0f;

    uint8_t grn_slot = (uint8_t)((dr_ctl.L[2].p[0] * GRN_SLOTS) >> 7);
    if (grn_slot >= GRN_SLOTS) grn_slot = GRN_SLOTS - 1;
    float grn_pos_norm = dr_ctl.L[2].p[1] * (1.0f / 127.0f);
    float grn_dens_norm = dr_ctl.L[2].p[2] * (1.0f / 127.0f);
    float lvl2 = on2 ? (dr_ctl.L[2].p[3] * (1.0f / 127.0f)) : 0.0f;

    uint8_t harm_idx = (uint8_t)((dr_ctl.L[3].p[0] * 8) >> 7);
    if (harm_idx > 7) harm_idx = 7;
    float phase_offset_ms = (dr_ctl.L[3].p[1] * (1.0f / 127.0f)) * 14.0f;
    float lvl3 = on3 ? (dr_ctl.L[3].p[3] * (1.0f / 127.0f)) : 0.0f;

    /* Quantum Tension & Freeze */
    float tension = (dr_ctl.glob[GL_UNREST] > dr_ctl.macro[MC_UNREST] ? dr_ctl.glob[GL_UNREST] : dr_ctl.macro[MC_UNREST]) * (1.0f / 127.0f);
    uint8_t freeze = dr_ctl.freeze;
    uint8_t capture = dr_ctl.capture;

    /* Root Frequency (28 Hz .. 85 Hz) shared across SUB and Harmonic SIN */
    float root_hz = 28.0f + p0_0 * 57.0f;
    float sub_decay = 0.9992f + p0_1 * 0.00072f;
float sin_hz = root_hz * HARM_RATIOS[harm_idx];
/* Millisecond Step Grid (50 ms .. 250 ms) */
float step_ms = 50.0f + (dr_ctl.mod[MOD_SPEED] * (1.0f / 127.0f)) * 200.0f;
float samples_per_step = step_ms * 0.001f * SR;
/* Delay Parameters (4 Modes) /
uint8_t dly_mode = (uint8_t)(dr_ctl.fx[FX_TONE] >> 5); / 0: Ping, 1: Eno Tape, 2: Fripp Loop, 3: Crush */
float dly_norm = dr_ctl.fx[FX_TIME] * (1.0f / 127.0f);
uint32_t dly_samples = (uint32_t)(882.0f + dly_norm * (float)(DLY_MAX - 1024));
float dly_fdbk = (dly_mode == 2) ? (0.85f + (dr_ctl.fx[FX_FDBK] * (1.0f / 127.0f)) * 0.148f)
: ((dr_ctl.fx[FX_FDBK] * (1.0f / 127.0f)) * 0.88f);
float dly_send = dr_ctl.fx[FX_ECHO] * (1.0f / 127.0f);
/* Blackhole Reverb Parameters */
float bh_size = 0.72f + (dr_ctl.fx[FX_SIZE] * (1.0f / 127.0f)) * 0.275f;
if (freeze) bh_size = 0.9992f;
float bh_mix = dr_ctl.fx[FX_VERB] * (1.0f / 127.0f);
/* Biscuit Bit-Crusher */
uint32_t crush_step = 1u + (uint32_t)(p1_2 * 28.0f);
float crush_bits = 16.0f - p1_2 * 11.0f;
float crush_scale = powf(2.0f, crush_bits);
float pk0 = 0.0f, pk1 = 0.0f, pk2 = 0.0f, pk3 = 0.0f, pk_tot = 0.0f;
for (uint32_t i = 0; i < n; i++) {
/* 1. Millisecond Clock & Quantum Entropy Step Trigger */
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
/* Markov State Transition weighted by Tension /
float r = quantum_randf();
if (r < (0.45f - tension * 0.25f)) markov_state = 0;      / Active Silence /
else if (r < 0.65f) markov_state = 1;                     / Sub Pulse /
else if (r < (0.85f + tension * 0.12f)) markov_state = 2; / Click Cluster /
else markov_state = 3;                                    / Granular / Sine */
uint8_t hits_clk = (uint8_t)(2 + tension * 10.0f);
t0 = euclid_hit(seq_step, 16, 4, 0) && (markov_state != 0 || quantum_randf() < 0.4f);
t1 = euclid_hit(seq_step, 16, hits_clk, 1) && (markov_state == 2 || quantum_randf() < tension);
t2 = euclid_hit(seq_step, 12, 3, 2) && (markov_state == 3 || quantum_randf() < 0.35f);
t3 = (seq_step == 0 || (seq_step == 8 && tension > 0.5f));
frozen_pattern[0][seq_step] = t0;
frozen_pattern[1][seq_step] = t1;
frozen_pattern[2][seq_step] = t2;
frozen_pattern[3][seq_step] = t3;
}
was_frozen = freeze;
if (t0 && lvl0 > 0.01f) { sub_env = 1.0f; sub_atk = 0.0f; }
if (t1 && lvl1 > 0.01f) { clk_env = 1.0f; dr_events++; }
if (t2 && lvl2 > 0.01f) { grn_spawn_timer = 0.0f; }
if (t3 && lvl3 > 0.01f) { sin_env = 1.0f; }
}
/* 2. Track 1: SUB-BASS (Pure Sine + Anti-click 2ms attack + Harmonic Drive) /
sub_ph += root_hz * INV_SR;
if (sub_ph >= 1.0f) sub_ph -= 1.0f;
if (sub_atk < 1.0f) sub_atk += (1.0f / (0.0025f * SR)); / 2.5ms anti-click */
if (sub_atk > 1.0f) sub_atk = 1.0f;
float s_sub = sinf(TWO_PI * sub_ph) * sub_env * sub_atk;
s_sub = fast_tanh(s_sub * (1.0f + p0_2 * 1.6f)) * lvl0 * 0.85f;
sub_env *= sub_decay;
/* 3. Track 2: MICRO-CLICK + OTO Biscuit Bit-Crusher /
float noise_raw = (quantum_randf() * 2.0f - 1.0f);
/ High-pass filter for surgical click /
float hp = noise_raw - clk_prev + 0.88f * clk_hp;
clk_prev = noise_raw;
clk_hp = hp;
float s_clk = hp * clk_env;
float clk_decay = 0.965f + p1_1 * 0.032f; / 0.5ms .. 15ms */
clk_env *= clk_decay;
if (p1_2 > 0.03f) {
if (++crush_cnt >= crush_step) {
crush_cnt = 0;
crush_hold = floorf(s_clk * crush_scale) / crush_scale;
}
s_clk = crush_hold;
}
s_clk *= lvl1 * 0.75f;
/* 4. Track 3: GRANULAR ENGINE (Bank A Factory + Bank B User + Hann Window) /
float grain_rate = 4.0f + grn_dens_norm * 45.0f; / grains per second /
grn_spawn_timer -= grain_rate * INV_SR;
if (grn_spawn_timer <= 0.0f && lvl2 > 0.01f) {
grn_spawn_timer += 1.0f;
for (uint32_t g = 0; g < MAX_GRAINS; g++) {
if (!grains[g].active) {
float g_ms = 12.0f + (1.0f - grn_dens_norm * 0.5f) * 85.0f;
float g_samps = g_ms * 0.001f * SR;
float jitter = (quantum_randf() - 0.5f) * 0.18f * (float)GRN_LEN;
float start = grn_pos_norm * (float)(GRN_LEN - 256) + jitter;
if (start < 0.0f) start = 0.0f;
if (start > (float)(GRN_LEN - 128)) start = (float)(GRN_LEN - 128);
grains[g].pos = start;
grains[g].inc = 1.0f;
grains[g].phase = 0.0f;
grains[g].phase_inc = 1.0f / g_samps;
grains[g].pan = quantum_randf();
grains[g].active = 1;
break;
}
}
}
float s_grn_l = 0.0f, s_grn_r = 0.0f;
for (uint32_t g = 0; g < MAX_GRAINS; g++) {
if (grains[g].active) {
uint32_t idx = (uint32_t)grains[g].pos;
if (idx >= GRN_LEN) idx %= GRN_LEN;
/ Hann window: 0.5 * (1 - cos(2piphase)) */
float win = 0.5f * (1.0f - cosf(TWO_PI * grains[g].phase));
float smp = (float)grn_bank[grn_slot][idx] * (1.0f / 32768.0f) * win;
s_grn_l += smp * (1.0f - grains[g].pan);
s_grn_r += smp * grains[g].pan;
grains[g].pos += grains[g].inc;
grains[g].phase += grains[g].phase_inc;
if (grains[g].phase >= 1.0f) grains[g].active = 0;
}
}
s_grn_l *= lvl2 * 0.9f;
s_grn_r *= lvl2 * 0.9f;
/* 5. Track 4: SINE PHASE STEREO (Lissajous Field) */
sin_ph_l += sin_hz * INV_SR;
if (sin_ph_l >= 1.0f) sin_ph_l -= 1.0f;
float phase_shift = (phase_offset_ms * 0.001f) * sin_hz;
float ph_r = sin_ph_l + phase_shift;
ph_r -= floorf(ph_r);
float s_sin_l = sinf(TWO_PI * sin_ph_l) * sin_env * lvl3 * 0.45f;
float s_sin_r = sinf(TWO_PI * ph_r)     * sin_env * lvl3 * 0.45f;
sin_env *= 0.99985f;
/* 6. Spatial FX Bus (Sub-bass stays dry & tight; Clicks/Grains/Sine go to Delay & Blackhole) */
float wet_in_l = s_clk + s_grn_l + s_sin_l;
float wet_in_r = s_clk + s_grn_r + s_sin_r;
/* 4-Mode Delay (0: Ping-Pong, 1: Eno Tape, 2: Fripp Loop Station, 3: Crush Echo) */
tape_wow_ph += 0.35f * INV_SR;
if (tape_wow_ph >= 1.0f) tape_wow_ph -= 1.0f;
int32_t mod_offset = (dly_mode == 1) ? (int32_t)(sinf(TWO_PI * tape_wow_ph) * 28.0f) : 0;
uint32_t read_idx = (dly_idx + DLY_MAX - dly_samples + (uint32_t)mod_offset) % DLY_MAX;
float dl = (float)dly_buf_l[read_idx] * (1.0f / 32768.0f);
float dr = (float)dly_buf_r[read_idx] * (1.0f / 32768.0f);
float fb_l = dl, fb_r = dr;
if (dly_mode == 0) { /* Ping-Pong /
float tmp = fb_l; fb_l = fb_r; fb_r = tmp;
} else if (dly_mode == 1) { / Brian Eno Warm Tape Low-Pass + Saturation /
dly_lp_l += 0.22f * (fb_l - dly_lp_l);
dly_lp_r += 0.22f * (fb_r - dly_lp_r);
fb_l = fast_tanh(dly_lp_l * 1.25f);
fb_r = fast_tanh(dly_lp_r * 1.25f);
} else if (dly_mode == 3) { / Crush Echo */
fb_l = floorf(fb_l * 16.0f) * 0.0625f;
fb_r = floorf(fb_r * 16.0f) * 0.0625f;
}
float write_l = fast_tanh(wet_in_l * dly_send + fb_l * dly_fdbk);
float write_r = fast_tanh(wet_in_r * dly_send + fb_r * dly_fdbk);
dly_buf_l[dly_idx] = (int16_t)(write_l * 32000.0f);
dly_buf_r[dly_idx] = (int16_t)(write_r * 32000.0f);
dly_idx = (dly_idx + 1u) % DLY_MAX;
/* VOID Blackhole Reverb (8-Line FDN) */
float rev_in = (wet_in_l + wet_in_r + dl + dr) * 0.25f;
float fdn_sum_l = 0.0f, fdn_sum_r = 0.0f;
float fdn_avg = 0.0f;
for (uint32_t k = 0; k < FDN_LINES; k++) {
float v = fdn_buf[k][fdn_pos[k]];
fdn_lp[k] += 0.35f * (v - fdn_lp[k]);
fdn_avg += fdn_lp[k];
if (k & 1u) fdn_sum_r += fdn_lp[k]; else fdn_sum_l += fdn_lp[k];
}
fdn_avg *= (2.0f / (float)FDN_LINES);
for (uint32_t k = 0; k < FDN_LINES; k++) {
float fb = (fdn_avg - fdn_lp[k]) * bh_size + rev_in;
fdn_buf[k][fdn_pos[k]] = fast_tanh(fb);
fdn_pos[k]++;
if (fdn_pos[k] >= FDN_LEN[k]) fdn_pos[k] = 0;
}
/* Sum Mix before Master Chain */
float out_l = s_sub + wet_in_l + dl * 0.65f + fdn_sum_l * bh_mix * 0.45f;
float out_r = s_sub + wet_in_r + dr * 0.65f + fdn_sum_r * bh_mix * 0.45f;
/* Capture into User Granular Bank B Slot 1 when REC/CAPTURE is active */
if (capture) {
float cap_s = fast_tanh((out_l + out_r) * 0.5f);
grn_bank[cap_active_slot][cap_write_pos] = (int16_t)(cap_s * 30000.0f);
cap_write_pos = (cap_write_pos + 1u) % GRN_LEN;
}
/* 7. LIVE PA MASTER CHAIN (4 Stages) /
/ Stage 1: Utility Bass Mono (< 110 Hz centered) /
float mid = 0.5f * (out_l + out_r);
float side = 0.5f * (out_l - out_r);
bass_mono_lp += 0.0155f * (mid - bass_mono_lp); / ~110Hz */
float mid_hi = mid - bass_mono_lp;
out_l = bass_mono_lp + mid_hi + side;
out_r = bass_mono_lp + mid_hi - side;
/* Stage 2: Subsonic High-Pass Filter (~28 Hz safety cut) */
float y_l = 0.996f * (hpf_l_y1 + out_l - hpf_l_x1);
hpf_l_x1 = out_l; hpf_l_y1 = y_l;
float y_r = 0.996f * (hpf_r_y1 + out_r - hpf_r_x1);
hpf_r_x1 = out_r; hpf_r_y1 = y_r;
/* Stage 3: Soft-Clip Saturator (Zero-latency peak taming) */
y_l = fast_tanh(y_l * 1.12f);
y_r = fast_tanh(y_r * 1.12f);
/* Stage 4: Zero-Latency Brickwall Limiter (-1.0 dB = 0.891f) /
float abs_pk = fabsf(y_l) > fabsf(y_r) ? fabsf(y_l) : fabsf(y_r);
float target_g = (abs_pk > 0.891f) ? (0.891f / abs_pk) : 1.0f;
if (target_g < lim_env) lim_env = target_g;
else lim_env += 0.0012f * (1.0f - lim_env); / ~20ms release */
y_l *= lim_env;
y_r *= lim_env;
lr[2u * i]     = y_l;
lr[2u * i + 1] = y_r;
/* Harvest circuit entropy continuously */
quantum_harvest(y_l - y_r, i ^ seq_step);
/* Update UI Meters & Oscilloscope */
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
}