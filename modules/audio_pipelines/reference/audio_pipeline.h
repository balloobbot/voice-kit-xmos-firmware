// Copyright 2022-2023 XMOS LIMITED.
// This Software is subject to the terms of the XMOS Public Licence: Version 1.

#ifndef AUDIO_PIPELINE_H_
#define AUDIO_PIPELINE_H_

#include <stdint.h>
#include "app_conf.h"

#define AUDIO_PIPELINE_DONT_FREE_FRAME 0
#define AUDIO_PIPELINE_FREE_FRAME      1

void audio_pipeline_init(
        void *input_app_data,
        void *output_app_data);

void audio_pipeline_input(
        void *input_app_data,
        int32_t **input_audio_frames,
        size_t ch_count,
        size_t frame_count);

int audio_pipeline_output(
        void *output_app_data,
        int32_t **output_audio_frames,
        size_t ch_count,
        size_t frame_count);

/**
 * Sets the gain between the AEC reference and what the speaker plays, such as the
 * DAC's digital volume, which is applied after the reference is tapped. The AEC
 * reference is scaled by it (with saturation, like the DAC's own clipping), so the
 * echo canceller doesn't have to re-converge when the volume changes. 0 while the
 * DAC is muted; 1 (the default) leaves the reference as received.
 *
 * Call it on the device control tile; it takes effect on the AEC's tile.
 */
void audio_pipeline_set_aec_ref_gain(float gain);

/**
 * Sets the number of AEC reference channels. 2 (the default) gives the AEC the left
 * and the right channel, for an output that plays them apart. 1 gives it one channel
 * with the mean of both, for a speaker that plays the sum: the AEC then has one echo
 * path to find and not two that it cannot tell apart. The mean is taken after the
 * reference gain. A change starts the AEC filters again.
 *
 * Call it on the device control tile; it takes effect on the AEC's tile.
 */
void audio_pipeline_set_aec_ref_channels(uint8_t channels);

/**
 * AGC mode. 1 (the default) holds the AGC while the speaker plays and on loud
 * frames that aren't voice, with a limiter on those frames, so neither can leave
 * the AGC channel turned down. 0 is lib_agc's ASR profile as it is.
 *
 * Call it on tile 0, where the AGC runs (as is the device control tile).
 */
void audio_pipeline_set_agc_mode(uint8_t mode);

/**
 * Puts the AGC back as at boot (lib_agc's ASR profile: gain 500), from its next
 * frame. For tests, so each run starts from the same AGC state. The loss control
 * setting, the gain floor and the adapt setting stay.
 */
void audio_pipeline_agc_reset(void);

/**
 * AGC loss control, the residual echo suppressor of lib_voice's AGC. With 1, the
 * AGC scales its output down while the speaker plays and nobody speaks (-40 dB),
 * during speech with playback (-12 dB) and in silence (-26 dB), and it raises its
 * gain only on near-end speech without playback. It can cut the start of speech
 * during playback, and the wake word model was not trained on its output: turn it
 * on for a session only. 0 (the default) is off.
 *
 * Call it on tile 0, where the AGC runs (as is the device control tile).
 */
void audio_pipeline_set_agc_loss_control(uint8_t enabled);

/**
 * AGC gain floor, linear. The AGC's gain doesn't go below it, also while the AGC
 * doesn't adapt. 0 (the default) is lib_agc's ASR profile as it is: after loud
 * speech near the device the gain can stay far down. The hold limiter (see
 * audio_pipeline_set_agc_mode()) still cuts a loud frame below the floor.
 *
 * Call it on tile 0, where the AGC runs (as is the device control tile).
 */
void audio_pipeline_set_agc_min_gain(float gain);

/**
 * AGC adapt. 1 (the default) lets the AGC adapt its gain. 0 keeps the gain as it
 * is, for example for a session, so other speech in the room can't raise it. The
 * AGC still applies the gain.
 *
 * Call it on tile 0, where the AGC runs (as is the device control tile).
 */
void audio_pipeline_set_agc_adapt(uint8_t adapt);

/**
 * Sets the AGC's gain, linear, from its next frame. The AGC adapts from there,
 * unless adapt is off (see audio_pipeline_set_agc_adapt()).
 *
 * Call it on tile 0, where the AGC runs (as is the device control tile).
 */
void audio_pipeline_set_agc_gain(float gain);

/**
 * AGC status, 16 bytes:
 *   [0] mode (see audio_pipeline_set_agc_mode())
 *   [4..7] the AGC's gain, float32 little-endian, linear
 *   [8..11] the hold limiter's gain, float32 little-endian, linear (1 = not limiting)
 *   [12..15] frames held since boot, uint32 little-endian
 */
void audio_pipeline_agc_status(uint8_t status[16]);

/**
 * Test setting: the fast ratio threshold of the interference canceller. The IC clears
 * its filter in a frame where the ratio of its output energy to its input energy is
 * above it. The default is the value of lib_voice, 1.5.
 */
void audio_pipeline_set_ic_fast_ratio(float threshold);

/** Frames since boot in which the interference canceller cleared its filter. */
uint32_t audio_pipeline_ic_resets(void);

/**
 * Test setting: the thresholds of the AGC's gain adaption, as a peak of the output
 * relative to full scale. The AGC lowers its gain above upper and raises it below
 * lower. The defaults are the values of lib_agc's ASR profile, 0.9999 and 0.7. The
 * soft clipping of the AGC starts at 0.5.
 */
void audio_pipeline_set_agc_thresholds(float upper, float lower);

/**
 * Test setting: the two microphone canceller (mic_cleaner.h). It runs after the AEC,
 * and its output replaces the output of the interference canceller.
 */
#define AUDIO_PIPELINE_MIC_CLEANER_ENABLE   (0) /* 0 off (default), other values on */
#define AUDIO_PIPELINE_MIC_CLEANER_MEMORY   (1) /* memory of its statistics in seconds, default 0.5 */
#define AUDIO_PIPELINE_MIC_CLEANER_FLOOR    (2) /* floor in dB relative to full scale, default -90 */
#define AUDIO_PIPELINE_MIC_CLEANER_HOLD     (3) /* 0 release, other values hold (see mic_cleaner_hold()) */
void audio_pipeline_set_mic_cleaner(uint32_t id, float value);

/**
 * 1 when the two microphone canceller was in a hold at the last audio frame. A hold ends by
 * itself after MIC_CLEANER_HOLD_STEPS.
 */
uint8_t audio_pipeline_mic_cleaner_held(void);

/**
 * Longest run time of the two microphone canceller for a frame since the last call, in
 * timer ticks of 10 ns. 0 when it did not run.
 */
uint32_t audio_pipeline_mic_cleaner_ticks(void);

#endif /* AUDIO_PIPELINE_H_ */
