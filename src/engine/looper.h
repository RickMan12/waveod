/*
 * The looper, after the original's (state 0x20242D20, block processing FUN_0002B2A4 with the state machine
 * FUN_0002B98C, record FUN_0002C13C, play FUN_0002C014, overdub FUN_0002C2EC, level trigger FUN_0002B318):
 *
 *   - 16-bit samples in a 0x78A000-sample SDRAM buffer: 179 s mono / 89 s stereo, half of it with undo (the
 *     other half holds the last overdub, so it can be taken back and put back); the original's is 0x792000,
 *     64 KB more, which the screens' code in the SDRAM took;
 *   - PRE: the guitar before the chain, mono, played back into the chain's input; POST: the stereo output after
 *     the chain and the preset level, played back before the global EQ;
 *   - record gain = record level x 32768 / 300, playback gain = play level / (32768 x 100 / 300): 100 / 100
 *     plays back what went in;
 *   - auto record: armed, recording starts when the input's envelope (attack 0.995, release 0.999 per sample)
 *     passes 0.008.
 * Commands come from the main loop and are taken at the start of the next block. The position (PRE / POST)
 * and undo settings take effect while the looper is empty, as in the original.
 *
 * waveod's (the original's engine has a sync flag, half speed and reverse its screen never switches on; its sync
 * restarts the loop every so many beats, a block at a time, and its half speed repeats samples):
 *   - sync: a loop closes on the nearest whole number of beats, to the sample (recording goes on up to the beat,
 *     or what was recorded past it is the next pass). The beat is the drums' while they play, else the effects'
 *     tempo. With the drums playing, recording from empty and playing from stopped start on their next beat; a
 *     start up to a quarter beat (150 ms at most) after a beat counts from it, the frames since taken from a
 *     pre-roll kept while empty. A synced loop is a fraction of a frame longer than its beats: a pass a frame
 *     shorter now and then pays it back, so it does not drift from the drums;
 *   - half speed: the loop plays an octave down (linear interpolation between frames); an overdub writes the mean
 *     of the two inputs heard on a frame;
 *   - reverse: the loop plays backwards from where it is; overdubs follow it.
 *   Half speed and reverse switch at once, or on the loop's next beat when it is synced (so it stays on the beat).
 *
 * Differences: overdubs saturate instead of wrapping around at 16 bits.
 */
#pragma once

#include <stdint.h>

#define LOOPER_SAMPLES 0x200000u   /* RFX boot: encolhido p/ liberar SDRAM pras imagens do boot (v0.5.0 usava 0x78A000) */

enum looper_state { LOOP_EMPTY, LOOP_STOPPED, LOOP_PLAY = 3, LOOP_REC, LOOP_DUB };
enum looper_place { LOOP_PRE, LOOP_POST };
enum looper_cmd { LOOP_CMD_CLEAR = 1, LOOP_CMD_STOP = 2, LOOP_CMD_PLAY = 8, LOOP_CMD_REC = 0x10, LOOP_CMD_DUB = 0x20 };

struct looper_status {
    uint8_t state;                  /* enum looper_state */
    uint8_t place;                  /* enum looper_place in effect */
    uint8_t armed;                  /* auto record waiting for the input */
    uint8_t layer;                  /* an overdub can be undone (1) or redone (2), 0 = none */
    uint32_t pos, len, max;         /* frames */
    uint8_t wait;                   /* a start waits for the drums' next beat */
    uint8_t rev, half, sync;        /* reverse, half speed (as asked: a synced loop takes them on its beat), sync */
    uint16_t beats;                 /* the loop's length in beats when it closed synced, else 0 */
    uint16_t cycle;                 /* moves when the loop starts a pass */
};

void looper_init(void);

/* Settings: levels at once, place and undo when the looper is empty. */
void looper_set(int rec_level, int play_level, int post, int undo);

/* Tempo sync on / off; the effects' tempo (40..300), the beat while the drums do not play. */
void looper_set_sync(int on);
void looper_set_tempo(int bpm);

/* Reverse / half speed on or off (both off again when the loop is erased). */
void looper_reverse(int on);
void looper_half(int on);

/* LOOP_CMD_x, taken at the next block. */
void looper_command(int cmd);

/* Arm / disarm: recording starts when the input passes the threshold. */
void looper_arm(int on);

/* The auto record setting (off at every start): recording from empty arms instead of starting at once. */
void looper_set_auto(int on);
int looper_auto(void);

/* Take the last overdub back, or put it back. */
void looper_undo(void);

void looper_status(struct looper_status *out);

/* The loop's waveform for the screen: out[x] = the peak (0..255) of column x of `columns` spread over the first
   `span` frames; what is not recorded yet is 0. The overdub shows while it is not taken back. */
void looper_wave(uint8_t *out, int columns, uint32_t span);

/* --- audio interrupt --- */

/* Start of a block: commands and the state machine; `in` (interleaved stereo, pre-chain guitar) feeds the
   auto record trigger. */
void looper_block(const float *in, int frames);

/* Run at `place`: `io` is recorded from and the loop added to it. Nothing happens at the other place. */
void looper_process(float *io, int frames, int place);
