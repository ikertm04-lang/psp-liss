#ifndef AUDIO_H
#define AUDIO_H

#include <pspkernel.h>
#include <pspaudio.h>
#include <math.h>

typedef enum {
  MUSIC_NIGHT = 0,
  MUSIC_FAIR  = 1,
  MUSIC_RACE  = 2,
  MUSIC_BAND  = 3,
  MUSIC_CHILL = 4
} MusicMode;

static volatile int g_audio_running = 1;
static volatile int g_audio_mode = MUSIC_NIGHT;
static volatile int g_audio_muted = 0;
static volatile float g_race_rpm = 0.0f;
static volatile float g_race_turbo = 0.0f;
static volatile float g_sfx_freq = 0.0f;
static volatile float g_sfx_timer = 0.0f;
static volatile int   g_sfx_type = 0;

static SceUID g_audio_thid = -1;

static void audio_play_sfx(float freq, float dur, int type) {
  g_sfx_freq = freq;
  g_sfx_timer = dur;
  g_sfx_type = type;
}

static int audio_thread(SceSize args, void *argp) {
  (void)args; (void)argp;
  int ch = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, 512, PSP_AUDIO_FORMAT_STEREO);
  if (ch < 0) return 0;

  static short buf[512 * 2];
  float p1 = 0.0f, p2 = 0.0f, p3 = 0.0f, p_sfx = 0.0f, p_eng = 0.0f;
  float step_t = 0.0f;
  int beat = 0;

  const float chords[4][3] = {
    {261.63f, 329.63f, 392.00f},
    {196.00f, 246.94f, 392.00f},
    {220.00f, 261.63f, 329.63f},
    {174.61f, 220.00f, 349.23f}
  };
  const float bass_rb[8] = {110.0f, 110.0f, 130.81f, 130.81f, 98.00f, 98.00f, 146.83f, 130.81f};
  const float lead_rb[8] = {440.0f, 523.25f, 587.33f, 659.25f, 523.25f, 440.0f, 392.0f, 523.25f};

  while (g_audio_running) {
    int mode = g_audio_mode;
    for (int i = 0; i < 512; i++) {
      float dt = 1.0f / 44100.0f;
      step_t += dt;
      if (step_t >= 0.42f) {
        step_t -= 0.42f;
        beat = (beat + 1) & 15;
      }

      float sample = 0.0f;
      if (!g_audio_muted) {
        if (mode == MUSIC_NIGHT || mode == MUSIC_CHILL) {
          int c = (beat >> 2) & 3;
          float env = expf(-step_t * 3.8f);
          p1 += 6.28318f * chords[c][0] * dt;
          p2 += 6.28318f * chords[c][1] * dt;
          p3 += 6.28318f * chords[c][2] * dt;
          sample += (sinf(p1) * 0.4f + sinf(p2) * 0.3f + sinf(p3) * 0.3f) * env * 0.16f;
        } else if (mode == MUSIC_FAIR) {
          int b = beat & 7;
          float env = expf(-step_t * 5.0f);
          p1 += 6.28318f * lead_rb[b] * dt;
          p2 += 6.28318f * (chords[b & 3][0] * 0.5f) * dt;
          sample += (sinf(p1) * 0.5f + sinf(p2) * 0.5f) * env * 0.14f;
        } else if (mode == MUSIC_RACE) {
          float eng_f = 95.0f + g_race_rpm * 180.0f + (g_race_turbo > 0 ? 110.0f : 0.0f);
          p_eng += 6.28318f * eng_f * dt;
          float saw = fmodf(p_eng / 6.28318f, 1.0f) * 2.0f - 1.0f;
          sample += (sinf(p_eng * 2.0f) * 0.5f + saw * 0.3f) * 0.09f;
        } else if (mode == MUSIC_BAND) {
          int b = beat & 7;
          float env = expf(-step_t * 4.5f);
          p1 += 6.28318f * bass_rb[b] * dt;
          p2 += 6.28318f * lead_rb[(beat + 2) & 7] * dt;
          float sq = (sinf(p1) > 0.0f) ? 0.4f : -0.4f;
          sample += (sq + sinf(p2) * 0.6f) * env * 0.14f;
        }

        if (g_sfx_timer > 0.0f) {
          g_sfx_timer -= dt;
          float sf = g_sfx_freq;
          if (g_sfx_type == 1) sf += (0.12f - g_sfx_timer) * 1800.0f;
          p_sfx += 6.28318f * sf * dt;
          sample += sinf(p_sfx) * 0.24f;
        }
      }

      if (p1 > 6.28318f) p1 -= 6.28318f;
      if (p2 > 6.28318f) p2 -= 6.28318f;
      if (p3 > 6.28318f) p3 -= 6.28318f;
      if (p_sfx > 6.28318f) p_sfx -= 6.28318f;
      if (p_eng > 6.28318f) p_eng -= 6.28318f;

      if (sample > 0.9f) sample = 0.9f;
      if (sample < -0.9f) sample = -0.9f;
      short s = (short)(sample * 30000.0f);
      buf[i * 2] = s;
      buf[i * 2 + 1] = s;
    }
    sceAudioOutputBlocking(ch, PSP_AUDIO_VOLUME_MAX, buf);
  }

  sceAudioChRelease(ch);
  return 0;
}

static void audio_init(void) {
  g_audio_thid = sceKernelCreateThread("audio_thread", audio_thread, 0x12, 0x10000, 0, NULL);
  if (g_audio_thid >= 0) sceKernelStartThread(g_audio_thid, 0, NULL);
}

static void audio_shutdown(void) {
  g_audio_running = 0;
  if (g_audio_thid >= 0) sceKernelWaitThreadEnd(g_audio_thid, NULL);
}

#endif
