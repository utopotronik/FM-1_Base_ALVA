/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Michael (ALVA) / ALVA */
#pragma once
#include <stdint.h>

#define DR_LAYERS 4
#define DR_VOICES 4
enum { DR_HIVE, DR_SWARM, DR_ROT, DR_WIND, DR_HOWL, DR_GEIGER, DR_SMEAR, DR_HUM, DR_SCRAPE, DR_CHOIR, DR_STATIC,
       DR_CHAOS, DR_ENGINES };
enum { PU_BURN, PU_VOID, PU_SHATTER, PU_WARBLE, PU_INFINITE, PU_SHIMMER, PU_THROW, PU_RING, PU_DECIMATE, PU_GATE,
       PU_SCREAM, PU_ROTATE, PU_N };
enum { DR_PUNCH_BURN = 1, DR_PUNCH_VOID = 2, DR_PUNCH_SHATTER = 4 };
enum { FX_DRIVE, FX_CRUSH, FX_RATE, FX_DIRT, FX_CUT, FX_RESO, FX_MODE, FX_SWEEP,
       FX_TIME, FX_FDBK, FX_TONE, FX_ECHO, FX_SIZE, FX_DAMP, FX_MOD, FX_VERB, FX_N };
enum { MOD_SPEED, MOD_TONE, MOD_FILTER, MOD_SPACE, MOD_N };
enum { GL_DETUNE, GL_SUB, GL_HISS, GL_UNREST, GL_N };
enum { MC_ROT, MC_SPACE, MC_UNREST, MC_STARVE,
       MC_TANGLE, MC_RUNAWAY, MC_RUNOFF, MC_DELUGE, MC_N };

typedef struct {
    uint8_t on;
    uint8_t engine;
    uint8_t note[DR_VOICES];
    uint8_t nv;
    uint8_t p[4];
    uint8_t tune;
    uint8_t glide;
    uint8_t swell;
    uint8_t drift;
    uint8_t pan;
    uint8_t push;
    uint8_t dly_s;
    uint8_t verb_s;
} dr_layer_t;

typedef struct {
    dr_layer_t L[DR_LAYERS];
    uint8_t fx[FX_N];
    uint8_t mod[MOD_N];
    uint8_t glob[GL_N];
    uint8_t macro[MC_N];
    uint8_t pk[PU_N][4];
    uint16_t punch;
    uint8_t freeze;
    uint8_t capture;
    uint8_t morph;
} dr_ctl_t;

extern volatile dr_ctl_t dr_ctl;
extern const uint8_t DR_PK_DEF[PU_N][4];
float dr_punch_fade(uint8_t b);
extern volatile uint8_t dr_meter[DR_LAYERS + 1];
extern volatile int8_t dr_scope[64];
extern volatile uint32_t dr_events;
extern volatile int8_t dr_grn_wave[240];
extern volatile uint8_t dr_grn_grains[12];
extern volatile int8_t dr_grn_gy[12];
extern volatile uint8_t dr_grn_cursor[3];
extern volatile uint8_t dr_euc_step;
extern volatile uint16_t dr_euc_mask[4];

void dr_defaults(dr_ctl_t *c);
void dr_init(void);
void dr_panic(void);
void dr_render(float *lr, uint32_t n);
int dr_midi_pop(uint32_t *pkt);
void dr_ext_note(uint8_t note, uint8_t vel);
void dr_layer_note(uint8_t layer, uint8_t note, uint8_t vel);
int dr_sysex_byte(uint8_t b);
uint8_t dr_get_scale(void);
const char *dr_scale_name(uint8_t idx);
uint8_t dr_quantize_note(uint8_t raw_note);
