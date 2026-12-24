#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspctrl.h>
#include <pspgu.h>
#include <pspgum.h>
#include <psputils.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "font.h"
#include "audio.h"

PSP_MODULE_INFO("PrimerAno", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);

#define BUF_WIDTH  512
#define SCR_WIDTH  480
#define SCR_HEIGHT 272
#define RGBA(r,g,b,a) (((unsigned int)(a)<<24)|((unsigned int)(b)<<16)|((unsigned int)(g)<<8)|(unsigned int)(r))

static unsigned int __attribute__((aligned(16))) gu_list[262144];
static unsigned int __attribute__((aligned(16))) font_tex[128 * 128];
static unsigned int __attribute__((aligned(16))) coat_tex[128 * 128];
static volatile int g_running = 1;

typedef struct { unsigned int color; float x, y, z; } V2DC;
typedef struct { float u, v; unsigned int color; float x, y, z; } V2DTC;
typedef struct { unsigned int color; float x, y, z; } V3DC;

static int exit_callback(int arg1, int arg2, void *common) {
  (void)arg1; (void)arg2; (void)common;
  g_running = 0;
  return 0;
}
static int callback_thread(SceSize args, void *argp) {
  (void)args; (void)argp;
  int cbid = sceKernelCreateCallback("Exit Callback", exit_callback, NULL);
  sceKernelRegisterExitCallback(cbid);
  sceKernelSleepThreadCB();
  return 0;
}
static void setup_callbacks(void) {
  int thid = sceKernelCreateThread("update_thread", callback_thread, 0x11, 0xFA0, 0, 0);
  if (thid >= 0) sceKernelStartThread(thid, 0, 0);
}

static void build_textures(void) {
  memset(font_tex, 0, sizeof(font_tex));
  for (int g = 0; g < 119; g++) {
    int gx = (g % 16) * 8;
    int gy = (g / 16) * 8;
    for (int row = 0; row < 8; row++) {
      uint8_t bits = FONT_8X8[g][row];
      for (int col = 0; col < 8; col++) {
        if (bits & (0x80 >> col)) {
          font_tex[(gy + row) * 128 + (gx + col)] = 0xFFFFFFFF;
        }
      }
    }
  }

  for (int y = 0; y < 128; y++) {
    for (int x = 0; x < 128; x++) {
      unsigned int c = RGBA(12, 24, 62, 255);
      if (y > 96) c = RGBA(18, 22, 42, 255);
      if (x >= 18 && x <= 21 && y >= 28 && y <= 98) c = RGBA(55, 65, 95, 255);
      int dl = (x - 20) * (x - 20) + (y - 24) * (y - 24);
      if (dl < 36) c = RGBA(255, 215, 110, 255);
      else if (dl < 160) c = RGBA(52, 58, 86, 255);
      if (x >= 42 && x <= 86 && y >= 56 && y <= 104) c = RGBA(224, 78, 122, 255);
      if (x >= 46 && x <= 82 && y >= 52 && y <= 60) c = RGBA(255, 211, 105, 255);
      int d1 = (x - 56) * (x - 56) + (y - 42) * (y - 42);
      int d2 = (x - 73) * (x - 73) + (y - 45) * (y - 45);
      if (d1 < 81 || d2 < 72) c = RGBA(246, 205, 174, 255);
      if ((d1 < 88 && y < 40) || (d2 < 80 && y < 43)) c = RGBA(24, 20, 38, 255);
      if (((x * 37 + y * 13) % 211) == 0 && y < 50) c = RGBA(255, 232, 160, 255);
      coat_tex[y * 128 + x] = c;
    }
  }
  sceKernelDcacheWritebackInvalidateAll();
}

static void draw_rect(float x, float y, float w, float h, unsigned int col) {
  V2DC *v = (V2DC *)sceGuGetMemory(2 * sizeof(V2DC));
  v[0].color = col; v[0].x = x;     v[0].y = y;     v[0].z = 0;
  v[1].color = col; v[1].x = x + w; v[1].y = y + h; v[1].z = 0;
  sceGuDrawArray(GU_SPRITES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D, 2, 0, v);
}

static void draw_grad_v(float x, float y, float w, float h, unsigned int topc, unsigned int botc) {
  V2DC *v = (V2DC *)sceGuGetMemory(6 * sizeof(V2DC));
  v[0] = (V2DC){topc, x, y, 0};     v[1] = (V2DC){topc, x + w, y, 0};     v[2] = (V2DC){botc, x, y + h, 0};
  v[3] = (V2DC){topc, x + w, y, 0}; v[4] = (V2DC){botc, x + w, y + h, 0}; v[5] = (V2DC){botc, x, y + h, 0};
  sceGuDrawArray(GU_TRIANGLES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D, 6, 0, v);
}

static void draw_circle(float cx, float cy, float r, unsigned int col, int segs) {
  V2DC *v = (V2DC *)sceGuGetMemory(segs * 3 * sizeof(V2DC));
  for (int i = 0; i < segs; i++) {
    float a0 = (i * 6.28318f) / segs;
    float a1 = ((i + 1) * 6.28318f) / segs;
    v[i * 3 + 0] = (V2DC){col, cx, cy, 0};
    v[i * 3 + 1] = (V2DC){col, cx + cosf(a0) * r, cy + sinf(a0) * r, 0};
    v[i * 3 + 2] = (V2DC){col, cx + cosf(a1) * r, cy + sinf(a1) * r, 0};
  }
  sceGuDrawArray(GU_TRIANGLES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D, segs * 3, 0, v);
}

static void draw_tri2d(float x1, float y1, float x2, float y2, float x3, float y3, unsigned int col) {
  V2DC *v = (V2DC *)sceGuGetMemory(3 * sizeof(V2DC));
  v[0] = (V2DC){col, x1, y1, 0};
  v[1] = (V2DC){col, x2, y2, 0};
  v[2] = (V2DC){col, x3, y3, 0};
  sceGuDrawArray(GU_TRIANGLES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D, 3, 0, v);
}

static void draw_text(float x, float y, float scale, unsigned int col, const char *str) {
  int len = (int)strlen(str);
  if (len == 0) return;
  sceGuEnable(GU_TEXTURE_2D);
  sceGuTexMode(GU_PSM_8888, 0, 0, 0);
  sceGuTexImage(0, 128, 128, 128, font_tex);
  sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
  sceGuTexFilter(GU_NEAREST, GU_NEAREST);

  V2DTC *v = (V2DTC *)sceGuGetMemory(len * 2 * sizeof(V2DTC));
  int count = 0;
  float cx = x, cy = y;
  const char *p = str;
  while (*p) {
    int g = utf8_next_glyph(&p);
    if (g < 0) break;
    float u = (float)((g % 16) * 8);
    float tv = (float)((g / 16) * 8);
    v[count++] = (V2DTC){u, tv, col, cx, cy, 0};
    v[count++] = (V2DTC){u + 8.0f, tv + 8.0f, col, cx + 8.0f * scale, cy + 8.0f * scale, 0};
    cx += 8.0f * scale;
  }
  if (count > 0) {
    sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D, count, 0, v);
  }
  sceGuDisable(GU_TEXTURE_2D);
}

static void draw_text_wrapped(float x, float y, float max_w, float scale, unsigned int col, const char *text) {
  char line[96];
  int li = 0;
  float cy = y;
  const char *p = text;
  int max_chars = (int)(max_w / (8.0f * scale));
  if (max_chars > 90) max_chars = 90;

  while (*p) {
    while (*p == ' ') p++;
    if (!*p) break;
    const char *w_start = p;
    int w_chars = 0;
    while (*p && *p != ' ' && *p != '\n') {
      const char *tmp = p;
      utf8_next_glyph(&tmp);
      p = tmp;
      w_chars++;
    }
    int w_bytes = (int)(p - w_start);
    if (li > 0 && li + 1 + w_chars > max_chars) {
      line[li] = '\0';
      draw_text(x, cy, scale, col, line);
      cy += 12.0f * scale;
      li = 0;
    }
    if (li > 0) line[li++] = ' ';
    if (li + w_bytes < 95) {
      memcpy(line + li, w_start, w_bytes);
      li += w_bytes;
    }
    if (*p == '\n') {
      p++;
      line[li] = '\0';
      draw_text(x, cy, scale, col, line);
      cy += 12.0f * scale;
      li = 0;
    }
  }
  if (li > 0) {
    line[li] = '\0';
    draw_text(x, cy, scale, col, line);
  }
}

static void draw_vn_box(const char *speaker, const char *text, const char *hint) {
  draw_rect(14, 184, 452, 78, RGBA(6, 11, 28, 225));
  draw_rect(14, 184, 452, 2, RGBA(255, 211, 105, 220));
  draw_rect(14, 260, 452, 2, RGBA(255, 211, 105, 160));
  draw_rect(22, 174, 180, 16, RGBA(255, 211, 105, 255));
  draw_text(28, 178, 1.0f, RGBA(20, 12, 0, 255), speaker);
  draw_text_wrapped(24, 198, 430, 1.0f, RGBA(242, 246, 255, 255), text);
  draw_text(310, 248, 1.0f, RGBA(92, 225, 230, 255), hint);
}

typedef enum {
  ST_TITLE = 0,
  ST_HUB,
  ST_STORY,
  ST_CAP1,
  ST_CAP2,
  ST_CAP3,
  ST_CAP4,
  ST_CAP5,
  ST_LETTER,
  ST_ALBUM
} GameState;

static const char *CAP_TITLES[6] = {
  "1. El ruido de enero (Feria)",
  "2. A toda velocidad (Formula E)",
  "3. La banda sonora (The Weeknd)",
  "4. Asfalto y sala (Hail Mary)",
  "5. El borde del 2027 (Abrigo)",
  "FINAL: Encender y Tu Carta"
};

static const unsigned int ORB_COLS[5] = {
  RGBA(255, 77, 109, 255),
  RGBA(56, 189, 248, 255),
  RGBA(255, 211, 105, 255),
  RGBA(74, 222, 128, 255),
  RGBA(192, 132, 252, 255)
};

static const char *STORY_SPEAKER[5][2] = {
  {"Narrador", "6 de enero"},
  {"10 de enero · CDMX", "17 de enero"},
  {"Abril · Concierto", "La banda sonora"},
  {"Tardes tranquilas", "Piso parejo"},
  {"Ocho, nueve meses...", "El borde del 2027"}
};

static const char *STORY_LINES[5][2] = {
  {
    "Hay historias que empiezan con una promesa grande y otras con luces de feria. La nuestra quiso tener ambas.",
    "El 6 de enero nos encontramos entre juegos, colores, nervio y curiosidad, sin saber cuánto iba a cambiar el año."
  },
  {
    "La Fórmula E en el Autódromo Hermanos Rodríguez: motores zumbando y algo más grande que un simple sábado.",
    "Estilo Cars PSP: usa Stick/Cruceta, [X] Acelerar, [□] Derrapar y [R] Modo Ataque. En la meta te espera el 17 de enero."
  },
  {
    "El año empezó a medirse por canciones. En abril, The Weeknd, luces en la retina y cantar sin pensar en quién mira.",
    "Estilo Rock Band Unplugged: toca [◀ ▲ △ ○], cambia pistas con [L]/[R] y enciende el estadio con [X] Overdrive."
  },
  {
    "De eventos llenos de movimiento a Cinépolis, museos, tardes tranquilas y referencias a Proyecto Hail Mary.",
    "Entendí que el cariño real no es el pico más alto, sino el piso parejo. Salta nubes grises y microbios espaciales."
  },
  {
    "La foto mal encuadrada, el abrigo prestado, la mirada antes del chiste, São Paulo en julio y una Navidad distinta.",
    "Recorre el camino nocturno hasta el árbol y arma la foto del abrigo prestado."
  }
};

static GameState g_state = ST_TITLE;
static int g_cleared[5] = {0, 0, 0, 0, 0};
static int g_demo_unlock = 0;
static int g_hub_sel = 0;
static int g_cur_cap = 0;
static int g_story_step = 0;
static float g_time = 0.0f;
static float g_letter_scroll = 0.0f;
static int g_album_idx = 0;

typedef struct { float x, y, r, sp, a; int cyan; } Bokeh;
static Bokeh g_bokeh[24];

static void init_bokeh(void) {
  for (int i = 0; i < 24; i++) {
    g_bokeh[i].x = (float)((i * 73) % 480);
    g_bokeh[i].y = (float)((i * 41) % 272);
    g_bokeh[i].r = 4.0f + (i % 5) * 3.0f;
    g_bokeh[i].sp = 8.0f + (i % 4) * 5.0f;
    g_bokeh[i].a = 24.0f + (i % 4) * 14.0f;
    g_bokeh[i].cyan = (i % 3 == 0);
  }
}

static void draw_night_bg(int bright) {
  draw_grad_v(0, 0, 480, 272, RGBA(4, 8, 26, 255), RGBA(15, 31, 74, 255));
  for (int i = 0; i < 36; i++) {
    float sx = (float)((i * 53 + 17) % 476);
    float sy = (float)((i * 29 + 11) % 165);
    int al = (int)(110 + 110 * sinf(g_time * 3.0f + i));
    draw_rect(sx, sy, 2, 2, RGBA(255, 255, 255, al));
  }
  for (int i = 0; i < 24; i++) {
    int al = (int)(g_bokeh[i].a * (bright ? 1.7f : 1.0f));
    if (al > 140) al = 140;
    unsigned int c = g_bokeh[i].cyan ? RGBA(92, 225, 230, al) : RGBA(255, 211, 105, al);
    draw_circle(g_bokeh[i].x, g_bokeh[i].y, g_bokeh[i].r, c, 12);
  }
  for (int i = 1; i < 19; i++) {
    float lx = i * 25.0f;
    float ly = 10.0f + sinf(i * 0.6f) * 6.0f;
    int gl = (int)(140 + 110 * sinf(g_time * 4.0f + i));
    unsigned int lc = (i % 3 == 0) ? RGBA(92, 225, 230, gl) : RGBA(255, 211, 105, gl);
    draw_circle(lx, ly, 3.0f, lc, 8);
  }
}

static void complete_chapter(int cap) {
  g_cleared[cap] = 1;
  audio_play_sfx(880.0f, 0.25f, 2);
  int all = 1;
  for (int i = 0; i < 5; i++) if (!g_cleared[i]) all = 0;
  if (all) {
    g_state = ST_LETTER;
    g_letter_scroll = 0.0f;
    g_audio_mode = MUSIC_NIGHT;
  } else {
    g_state = ST_HUB;
    g_audio_mode = MUSIC_NIGHT;
  }
}

// =========================================================
// CAPÍTULO 1: FERIA MEXICANA
// =========================================================
typedef struct {
  int phase;
  float aim_x, aim_y;
  float bx[8], by[8], bsp[8];
  int balive[8], popped;
  float meter, mdir;
  int marbles;
  int lot_step, cur_x, cur_y;
} Cap1Data;
static Cap1Data c1;

static void init_cap1(void) {
  g_state = ST_CAP1;
  g_audio_mode = MUSIC_FAIR;
  c1.phase = 0;
  c1.aim_x = 240; c1.aim_y = 120;
  c1.popped = 0;
  for (int i = 0; i < 8; i++) {
    c1.bx[i] = 60.0f + i * 50.0f;
    c1.by[i] = 120.0f + (i % 3) * 28.0f;
    c1.bsp[i] = 1.6f + (i % 3) * 0.6f;
    c1.balive[i] = 1;
  }
  c1.meter = 0.5f; c1.mdir = 1.0f; c1.marbles = 0;
  c1.lot_step = 0; c1.cur_x = 0; c1.cur_y = 0;
}

static void update_draw_cap1(float dt, float ax, float ay, unsigned int held, unsigned int pressed) {
  (void)held;
  draw_night_bg(0);
  unsigned int flags[4] = {RGBA(255,77,109,255), RGBA(255,211,105,255), RGBA(74,222,128,255), RGBA(56,189,248,255)};
  for (int i = 0; i < 16; i++) {
    draw_tri2d(i * 30.0f, 20, i * 30.0f + 28, 20, i * 30.0f + 14, 38, flags[i & 3]);
  }

  if (c1.phase == 0) {
    c1.aim_x += ax * 230.0f * dt;
    c1.aim_y += ay * 200.0f * dt;
    if (c1.aim_x < 24) c1.aim_x = 24;
    if (c1.aim_x > 456) c1.aim_x = 456;
    if (c1.aim_y < 48) c1.aim_y = 48;
    if (c1.aim_y > 225) c1.aim_y = 225;

    for (int i = 0; i < 8; i++) {
      if (!c1.balive[i]) continue;
      float fy = c1.by[i] + sinf(g_time * c1.bsp[i] + i) * 18.0f;
      draw_circle(c1.bx[i], fy, 15, flags[i & 3], 14);
      draw_circle(c1.bx[i] - 4, fy - 5, 4, RGBA(255, 255, 255, 140), 8);
      if ((pressed & PSP_CTRL_CROSS) && fabsf(c1.aim_x - c1.bx[i]) < 22 && fabsf(c1.aim_y - fy) < 22) {
        c1.balive[i] = 0;
        c1.popped++;
        audio_play_sfx(420.0f, 0.11f, 1);
      }
    }
    draw_rect(c1.aim_x - 10, c1.aim_y - 1, 20, 2, RGBA(255, 255, 255, 240));
    draw_rect(c1.aim_x - 1, c1.aim_y - 10, 2, 20, RGBA(255, 255, 255, 240));
    draw_circle(c1.aim_x, c1.aim_y, 12, RGBA(255, 211, 105, 80), 12);

    char hud[48];
    snprintf(hud, sizeof(hud), "Puesto de Globos: %d / 8  ([Stick] + [X])", c1.popped);
    draw_text(20, 248, 1.0f, RGBA(255, 232, 163, 255), hud);
    if (c1.popped >= 8) c1.phase = 1;
  } else if (c1.phase == 1) {
    c1.meter += c1.mdir * 1.25f * dt;
    if (c1.meter > 1.0f) { c1.meter = 1.0f; c1.mdir = -1.0f; }
    if (c1.meter < 0.0f) { c1.meter = 0.0f; c1.mdir = 1.0f; }

    draw_tri2d(150, 72, 330, 72, 410, 205, RGBA(95, 58, 28, 255));
    draw_tri2d(150, 72, 410, 205, 70, 205, RGBA(75, 45, 20, 255));
    draw_circle(240, 108, 18, RGBA(255, 211, 105, 220), 14);
    draw_circle(195, 134, 14, RGBA(20, 14, 8, 220), 12);
    draw_circle(285, 134, 14, RGBA(20, 14, 8, 220), 12);

    draw_rect(90, 216, 300, 16, RGBA(18, 28, 60, 255));
    draw_rect(195, 216, 90, 16, RGBA(255, 211, 105, 180));
    draw_circle(90 + c1.meter * 300, 224, 9, RGBA(92, 225, 230, 255), 10);

    if (pressed & PSP_CTRL_CROSS) {
      if (fabsf(c1.meter - 0.5f) < 0.20f) {
        c1.marbles++;
        audio_play_sfx(740.0f, 0.14f, 0);
      } else {
        audio_play_sfx(180.0f, 0.12f, 0);
      }
    }
    char hud[48];
    snprintf(hud, sizeof(hud), "Canicas en meta: %d / 3  ([X] en zona dorada)", c1.marbles);
    draw_text(20, 248, 1.0f, RGBA(255, 232, 163, 255), hud);
    if (c1.marbles >= 3) c1.phase = 2;
  } else {
    const char *cards[16] = {
      "Sol", "Luna", "Estrella", "Feria",
      "Rosa", "Corona", "Corazón", "Noche",
      "Música", "Viaje", "Árbol", "Cine",
      "Abrigo", "Café", "Luz", "IKER ♥"
    };
    const int targets[3] = {2, 6, 15};
    const char *calls[3] = {"¡La Estrella!", "¡El Corazón!", "¡La última carta... IKER ♥!"};

    if (pressed & PSP_CTRL_LEFT)  c1.cur_x = (c1.cur_x + 3) % 4;
    if (pressed & PSP_CTRL_RIGHT) c1.cur_x = (c1.cur_x + 1) % 4;
    if (pressed & PSP_CTRL_UP)    c1.cur_y = (c1.cur_y + 3) % 4;
    if (pressed & PSP_CTRL_DOWN)  c1.cur_y = (c1.cur_y + 1) % 4;

    draw_text(24, 48, 1.2f, RGBA(255, 211, 105, 255), calls[c1.lot_step]);
    for (int r = 0; r < 4; r++) {
      for (int col = 0; col < 4; col++) {
        int id = r * 4 + col;
        float bx = 30.0f + col * 106.0f;
        float by = 72.0f + r * 44.0f;
        int is_sel = (col == c1.cur_x && r == c1.cur_y);
        unsigned int bg = (id == 15 && c1.lot_step == 2) ? RGBA(255, 211, 105, 255) : RGBA(246, 232, 200, 255);
        draw_rect(bx, by, 98, 38, bg);
        if (is_sel) {
          draw_rect(bx - 2, by - 2, 102, 2, RGBA(92, 225, 230, 255));
          draw_rect(bx - 2, by + 38, 102, 2, RGBA(92, 225, 230, 255));
        }
        draw_text(bx + 8, by + 15, 1.0f, RGBA(45, 22, 10, 255), cards[id]);
      }
    }
    if (pressed & PSP_CTRL_CROSS) {
      int chosen = c1.cur_y * 4 + c1.cur_x;
      if (chosen == targets[c1.lot_step]) {
        c1.lot_step++;
        audio_play_sfx(780.0f, 0.14f, 0);
        if (c1.lot_step >= 3) complete_chapter(0);
      } else {
        audio_play_sfx(200.0f, 0.1f, 0);
      }
    }
    draw_text(20, 252, 1.0f, RGBA(92, 225, 230, 255), "Cruceta + [X] para poner el frijolito");
  }
}

// =========================================================
// CAPÍTULO 2: FÓRMULA E ESTILO CARS PSP (3D REAL)
// =========================================================
typedef struct {
  float x, speed, dist, turbo, charge, hit_t, curve;
  float rx[4], rz[4];
  float pad_x, pad_z;
  int finish_prompt;
} Cap2Data;
static Cap2Data c2;

static void init_cap2(void) {
  g_state = ST_CAP2;
  g_audio_mode = MUSIC_RACE;
  c2.x = 0.0f; c2.speed = 18.0f; c2.dist = 0.0f;
  c2.turbo = 0.0f; c2.charge = 1.0f; c2.hit_t = 0.0f; c2.curve = 0.0f;
  for (int i = 0; i < 4; i++) {
    c2.rx[i] = ((i % 2) ? 1.4f : -1.4f);
    c2.rz[i] = -25.0f - i * 32.0f;
  }
  c2.pad_x = 2.6f; c2.pad_z = -55.0f;
  c2.finish_prompt = 0;
}

static void draw_3d_box(float cx, float cy, float cz, float w, float h, float d, unsigned int topc, unsigned int sidec) {
  sceGumMatrixMode(GU_MODEL);
  sceGumLoadIdentity();
  ScePspFVector3 pos = {cx, cy, cz};
  sceGumTranslate(&pos);
  float hw = w * 0.5f, hh = h * 0.5f, hd = d * 0.5f;
  V3DC *v = (V3DC *)sceGuGetMemory(18 * sizeof(V3DC));
  v[0]=(V3DC){sidec,-hw,-hh, hd}; v[1]=(V3DC){sidec, hw,-hh, hd}; v[2]=(V3DC){topc, hw, hh, hd};
  v[3]=(V3DC){sidec,-hw,-hh, hd}; v[4]=(V3DC){topc, hw, hh, hd}; v[5]=(V3DC){topc,-hw, hh, hd};
  v[6]=(V3DC){topc,-hw, hh, hd}; v[7]=(V3DC){topc, hw, hh, hd}; v[8]=(V3DC){topc, hw, hh,-hd};
  v[9]=(V3DC){topc,-hw, hh, hd}; v[10]=(V3DC){topc, hw, hh,-hd}; v[11]=(V3DC){topc,-hw, hh,-hd};
  v[12]=(V3DC){sidec, hw,-hh, hd}; v[13]=(V3DC){sidec, hw,-hh,-hd}; v[14]=(V3DC){topc, hw, hh,-hd};
  v[15]=(V3DC){sidec,-hw,-hh, hd}; v[16]=(V3DC){sidec,-hw,-hh,-hd}; v[17]=(V3DC){topc,-hw, hh,-hd};
  sceGumDrawArray(GU_TRIANGLES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D, 18, 0, v);
}

static void update_draw_cap2(float dt, float ax, unsigned int held, unsigned int pressed) {
  if (c2.finish_prompt) {
    draw_night_bg(1);
    draw_vn_box("Meta · 17 de enero", "¿Hacemos oficial esta historia juntos, Liss?", "[X] Sí, mil veces sí ♥");
    if (pressed & (PSP_CTRL_CROSS | PSP_CTRL_CIRCLE)) complete_chapter(1);
    return;
  }

  float gas = (held & PSP_CTRL_CROSS) ? 1.0f : 0.45f;
  float drift = (held & PSP_CTRL_SQUARE) ? 1.0f : 0.0f;
  c2.curve = sinf(c2.dist * 0.14f) * 1.3f;

  int drafting = 0;
  for (int i = 0; i < 4; i++) {
    if (c2.rz[i] < -6.0f && c2.rz[i] > -24.0f && fabsf(c2.rx[i] - c2.x) < 1.1f) drafting = 1;
  }

  float max_spd = 42.0f + (c2.turbo > 0 ? 22.0f : 0.0f) + (drafting ? 8.0f : 0.0f);
  c2.speed += (max_spd * gas - c2.speed) * dt * 2.5f;
  if (c2.hit_t > 0.0f) { c2.hit_t -= dt; c2.speed *= 0.94f; }

  float steer_spd = drift ? 6.4f : 4.5f;
  c2.x += ax * steer_spd * dt;
  if (c2.x < -3.4f) c2.x = -3.4f;
  if (c2.x > 3.4f) c2.x = 3.4f;

  if (drift && fabsf(ax) > 0.25f) c2.charge = fminf(1.0f, c2.charge + dt * 0.35f);
  if ((pressed & PSP_CTRL_RTRIGGER) && c2.charge >= 0.99f) {
    c2.turbo = 2.6f; c2.charge = 0.0f;
    audio_play_sfx(660.0f, 0.2f, 1);
  }
  if (c2.turbo > 0.0f) c2.turbo -= dt;

  c2.dist += c2.speed * dt * 0.042f;
  g_race_rpm = (c2.speed / 64.0f);
  g_race_turbo = c2.turbo;

  draw_night_bg(c2.turbo > 0);

  sceGuEnable(GU_DEPTH_TEST);
  sceGumMatrixMode(GU_PROJECTION);
  sceGumLoadIdentity();
  sceGumPerspective(65.0f, 16.0f / 9.0f, 0.5f, 220.0f);
  sceGumMatrixMode(GU_VIEW);
  sceGumLoadIdentity();
  ScePspFVector3 eye = {c2.x * 0.65f, 2.2f, 5.0f};
  ScePspFVector3 center = {c2.x * 0.4f + c2.curve * 4.0f, 0.9f, -26.0f};
  ScePspFVector3 up = {0.0f, 1.0f, 0.0f};
  sceGumLookAt(&eye, &center, &up);

  sceGumMatrixMode(GU_MODEL);
  sceGumLoadIdentity();

  int segs = 28;
  float scroll = fmodf(c2.dist * 14.0f, 4.0f);
  V3DC *rv = (V3DC *)sceGuGetMemory(segs * 18 * sizeof(V3DC));
  int vi = 0;
  for (int i = 0; i < segs; i++) {
    float z0 = 0.0f - i * 4.0f + scroll;
    float z1 = z0 - 4.0f;
    float x0 = c2.curve * (i * i) * 0.028f;
    float x1 = c2.curve * ((i + 1) * (i + 1)) * 0.028f;
    int stripe = (((int)(c2.dist * 3.5f) + i) & 1);
    unsigned int road_c = stripe ? RGBA(24, 30, 52, 255) : RGBA(18, 22, 40, 255);
    unsigned int curb_c = stripe ? RGBA(92, 225, 230, 255) : RGBA(255, 107, 157, 255);

    rv[vi++]=(V3DC){road_c, x0-4.2f, 0, z0}; rv[vi++]=(V3DC){road_c, x0+4.2f, 0, z0}; rv[vi++]=(V3DC){road_c, x1+4.2f, 0, z1};
    rv[vi++]=(V3DC){road_c, x0-4.2f, 0, z0}; rv[vi++]=(V3DC){road_c, x1+4.2f, 0, z1}; rv[vi++]=(V3DC){road_c, x1-4.2f, 0, z1};
    rv[vi++]=(V3DC){curb_c, x0-4.8f, 0.02f, z0}; rv[vi++]=(V3DC){curb_c, x0-4.2f, 0.02f, z0}; rv[vi++]=(V3DC){curb_c, x1-4.2f, 0.02f, z1};
    rv[vi++]=(V3DC){curb_c, x0-4.8f, 0.02f, z0}; rv[vi++]=(V3DC){curb_c, x1-4.2f, 0.02f, z1}; rv[vi++]=(V3DC){curb_c, x1-4.8f, 0.02f, z1};
    rv[vi++]=(V3DC){curb_c, x0+4.2f, 0.02f, z0}; rv[vi++]=(V3DC){curb_c, x0+4.8f, 0.02f, z0}; rv[vi++]=(V3DC){curb_c, x1+4.8f, 0.02f, z1};
    rv[vi++]=(V3DC){curb_c, x0+4.2f, 0.02f, z0}; rv[vi++]=(V3DC){curb_c, x1+4.8f, 0.02f, z1}; rv[vi++]=(V3DC){curb_c, x1+4.2f, 0.02f, z1};
  }
  sceGumDrawArray(GU_TRIANGLES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D, vi, 0, rv);

  c2.pad_z += c2.speed * dt * 0.75f;
  if (c2.pad_z > 3.0f) { c2.pad_z = -95.0f; c2.pad_x = (c2.pad_x > 0) ? -2.7f : 2.7f; }
  float pad_off = c2.curve * (fabsf(c2.pad_z) * 0.25f) * (fabsf(c2.pad_z) * 0.25f) * 0.028f;
  draw_3d_box(c2.pad_x + pad_off, 0.08f, c2.pad_z, 1.8f, 0.08f, 4.0f, RGBA(255, 80, 175, 255), RGBA(92, 225, 230, 255));
  if (fabsf(c2.pad_z - (-2.0f)) < 2.2f && fabsf(c2.pad_x - c2.x) < 1.3f) {
    c2.charge = 1.0f;
    c2.turbo = 1.8f;
    audio_play_sfx(780.0f, 0.14f, 1);
  }

  for (int i = 0; i < 4; i++) {
    c2.rz[i] += (c2.speed - 24.0f) * dt * 0.65f;
    if (c2.rz[i] > 3.0f) { c2.rz[i] = -105.0f; c2.rx[i] = -2.4f + (i * 1.6f); }
    if (c2.rz[i] < -110.0f) c2.rz[i] = -105.0f;
    float roff = c2.curve * (fabsf(c2.rz[i]) * 0.25f) * (fabsf(c2.rz[i]) * 0.25f) * 0.028f;
    draw_3d_box(c2.rx[i] + roff, 0.35f, c2.rz[i], 1.2f, 0.55f, 2.6f, RGBA(255, 77, 109, 255), RGBA(150, 24, 58, 255));
    if (fabsf(c2.rz[i] - (-2.0f)) < 1.7f && fabsf(c2.rx[i] - c2.x) < 1.15f && c2.hit_t <= 0.0f) {
      c2.hit_t = 0.7f;
      audio_play_sfx(140.0f, 0.14f, 0);
    }
  }

  unsigned int body = (c2.turbo > 0) ? RGBA(255, 211, 105, 255) : RGBA(56, 189, 248, 255);
  unsigned int trim = RGBA(18, 65, 130, 255);
  draw_3d_box(c2.x, 0.32f, -2.0f, 1.25f, 0.45f, 2.8f, body, trim);
  draw_3d_box(c2.x, 0.58f, -1.0f, 1.4f, 0.14f, 0.4f, RGBA(255, 77, 109, 255), trim);

  sceGuDisable(GU_DEPTH_TEST);

  draw_rect(14, 14, 210, 12, RGBA(8, 14, 34, 210));
  draw_rect(16, 16, (c2.dist / 100.0f) * 206.0f, 8, RGBA(255, 211, 105, 255));
  char hud[64];
  snprintf(hud, sizeof(hud), "META: %d%%  |  %d km/h %s", (int)c2.dist, (int)(c2.speed * 4.2f), drafting ? "REBUFO!" : "");
  draw_text(16, 30, 1.0f, RGBA(255, 255, 255, 255), hud);
  draw_text(270, 16, 1.0f, c2.charge >= 0.99f ? RGBA(92,225,230,255) : RGBA(170,180,210,255),
            c2.charge >= 0.99f ? "[R] MODO ATAQUE LISTO!" : "Derrapa [□] para cargar");

  if (c2.dist >= 100.0f) {
    c2.finish_prompt = 1;
    audio_play_sfx(880.0f, 0.2f, 2);
  }
}

// =========================================================
// CAPÍTULO 3: ROCK BAND UNPLUGGED PSP
// =========================================================
typedef struct {
  int track;
  int locked[3];
  int streak[3];
  float stadium_light;
  float overdrive;
  int od_active;
  float od_timer;
  float spawn_t;
  int beat_i;
  float flash[4];
  struct { int lane, track, active; float z; } notes[32];
} Cap3Data;
static Cap3Data c3;

static void init_cap3(void) {
  g_state = ST_CAP3;
  g_audio_mode = MUSIC_BAND;
  c3.track = 0;
  c3.locked[0] = c3.locked[1] = c3.locked[2] = 0;
  c3.streak[0] = c3.streak[1] = c3.streak[2] = 0;
  c3.stadium_light = 0.0f;
  c3.overdrive = 35.0f;
  c3.od_active = 0; c3.od_timer = 0.0f;
  c3.spawn_t = 0.0f; c3.beat_i = 0;
  memset(c3.notes, 0, sizeof(c3.notes));
  for (int i = 0; i < 4; i++) c3.flash[i] = 0.0f;
}

static void update_draw_cap3(float dt, unsigned int pressed) {
  if (pressed & PSP_CTRL_LTRIGGER) { c3.track = (c3.track + 2) % 3; audio_play_sfx(520.0f, 0.06f, 0); }
  if (pressed & PSP_CTRL_RTRIGGER) { c3.track = (c3.track + 1) % 3; audio_play_sfx(520.0f, 0.06f, 0); }

  if ((pressed & PSP_CTRL_CROSS) && c3.overdrive >= 50.0f && !c3.od_active) {
    c3.od_active = 1; c3.od_timer = 5.0f; c3.overdrive = 0.0f;
    audio_play_sfx(880.0f, 0.22f, 1);
  }
  if (c3.od_active) {
    c3.od_timer -= dt;
    if (c3.od_timer <= 0.0f) c3.od_active = 0;
  }

  c3.spawn_t += dt;
  if (c3.spawn_t > 0.42f) {
    c3.spawn_t = 0.0f;
    c3.beat_i++;
    for (int i = 0; i < 32; i++) {
      if (!c3.notes[i].active) {
        c3.notes[i].active = 1;
        c3.notes[i].track = c3.track;
        c3.notes[i].lane = (c3.beat_i * 3 + c3.track) % 4;
        c3.notes[i].z = -24.0f;
        break;
      }
    }
  }

  const unsigned int btn_mask[4] = {PSP_CTRL_LEFT, PSP_CTRL_UP, PSP_CTRL_TRIANGLE, PSP_CTRL_CIRCLE};
  const float lead[4] = {440.0f, 523.25f, 587.33f, 659.25f};
  for (int l = 0; l < 4; l++) {
    if (c3.flash[l] > 0.0f) c3.flash[l] -= dt;
    if (pressed & btn_mask[l]) {
      c3.flash[l] = 0.18f;
      int hit = 0;
      for (int i = 0; i < 32; i++) {
        if (c3.notes[i].active && c3.notes[i].track == c3.track && c3.notes[i].lane == l && fabsf(c3.notes[i].z - (-2.5f)) < 2.3f) {
          c3.notes[i].active = 0;
          hit = 1;
          c3.streak[c3.track]++;
          c3.stadium_light = fminf(100.0f, c3.stadium_light + (c3.od_active ? 9.0f : 4.5f));
          c3.overdrive = fminf(100.0f, c3.overdrive + 10.0f);
          audio_play_sfx(lead[l], 0.11f, 0);
          if (c3.streak[c3.track] >= 5 && !c3.locked[c3.track]) {
            c3.locked[c3.track] = 1;
            c3.track = (c3.track + 1) % 3;
          }
          break;
        }
      }
      if (!hit) audio_play_sfx(190.0f, 0.05f, 0);
    }
  }

  for (int i = 0; i < 32; i++) {
    if (!c3.notes[i].active) continue;
    c3.notes[i].z += 12.5f * dt;
    if (c3.notes[i].z > 2.0f) c3.notes[i].active = 0;
  }

  draw_night_bg(c3.stadium_light > 50 || c3.od_active);
  int beams = 2 + (int)(c3.stadium_light / 16.0f);
  for (int i = 0; i < beams; i++) {
    float bx = 40.0f + i * 70.0f + sinf(g_time * 2.4f + i) * 30.0f;
    unsigned int bc = (i & 1) ? RGBA(255, 107, 157, 55) : RGBA(92, 225, 230, 55);
    draw_tri2d(240, 220, bx - 22, 0, bx + 22, 0, bc);
  }

  sceGuEnable(GU_DEPTH_TEST);
  sceGumMatrixMode(GU_PROJECTION);
  sceGumLoadIdentity();
  sceGumPerspective(55.0f, 16.0f / 9.0f, 0.5f, 100.0f);
  sceGumMatrixMode(GU_VIEW);
  sceGumLoadIdentity();
  ScePspFVector3 eye = {0.0f, 5.2f, 4.2f};
  ScePspFVector3 ctr = {0.0f, 0.0f, -12.0f};
  ScePspFVector3 up  = {0.0f, 1.0f, 0.0f};
  sceGumLookAt(&eye, &ctr, &up);
  sceGumMatrixMode(GU_MODEL);
  sceGumLoadIdentity();

  unsigned int hw_col = c3.od_active ? RGBA(55, 42, 12, 235) : RGBA(16, 18, 42, 235);
  V3DC *hw = (V3DC *)sceGuGetMemory(6 * sizeof(V3DC));
  hw[0]=(V3DC){hw_col,-4.2f,0, 1.0f}; hw[1]=(V3DC){hw_col, 4.2f,0, 1.0f}; hw[2]=(V3DC){hw_col, 4.2f,0,-26.0f};
  hw[3]=(V3DC){hw_col,-4.2f,0, 1.0f}; hw[4]=(V3DC){hw_col, 4.2f,0,-26.0f}; hw[5]=(V3DC){hw_col,-4.2f,0,-26.0f};
  sceGumDrawArray(GU_TRIANGLES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D, 6, 0, hw);

  const unsigned int lcols[4] = {
    RGBA(255, 77, 109, 255),
    RGBA(255, 211, 105, 255),
    RGBA(74, 222, 128, 255),
    RGBA(56, 189, 248, 255)
  };
  for (int l = 0; l < 4; l++) {
    float lx = -3.0f + l * 2.0f;
    unsigned int rc = (c3.flash[l] > 0) ? RGBA(255, 255, 255, 255) : lcols[l];
    draw_3d_box(lx, 0.08f, -2.5f, 1.4f, 0.12f, 0.7f, rc, rc);
  }
  for (int i = 0; i < 32; i++) {
    if (!c3.notes[i].active || c3.notes[i].track != c3.track) continue;
    float lx = -3.0f + c3.notes[i].lane * 2.0f;
    draw_3d_box(lx, 0.25f, c3.notes[i].z, 1.25f, 0.32f, 0.75f, lcols[c3.notes[i].lane], RGBA(255,255,255,200));
  }
  sceGuDisable(GU_DEPTH_TEST);

  const char *tnames[3] = {"BAJO", "SINTE", "VOZ"};
  for (int t = 0; t < 3; t++) {
    float tx = 148.0f + t * 64.0f;
    unsigned int tc = (t == c3.track) ? RGBA(92,225,230,255) : (c3.locked[t] ? RGBA(255,211,105,255) : RGBA(40,52,92,220));
    draw_rect(tx, 14, 58, 18, tc);
    draw_text(tx + 8, 19, 1.0f, RGBA(10, 12, 24, 255), tnames[t]);
  }

  char hud[64];
  snprintf(hud, sizeof(hud), "Estadio: %d%%  |  [L/R] Pista", (int)c3.stadium_light);
  draw_text(14, 38, 1.0f, RGBA(255, 255, 255, 255), hud);
  if (c3.overdrive >= 50.0f && !c3.od_active) {
    draw_text(270, 38, 1.0f, RGBA(255, 211, 105, 255), "[X] OVERDRIVE LISTO!");
  }
  draw_text(76, 252, 1.0f, RGBA(255, 255, 255, 255), "[◀] Rojo   [▲] Oro   [△] Verde   [○] Azul");

  if (c3.stadium_light >= 100.0f) complete_chapter(2);
}

// =========================================================
// CAPÍTULO 4: MUSEO -> CINÉPOLIS -> PROYECTO HAIL MARY
// =========================================================
typedef struct {
  float dist, y, vy, invuln;
  int jumps;
  struct { float x; int kind; } obs[3];
} Cap4Data;
static Cap4Data c4;

static void init_cap4(void) {
  g_state = ST_CAP4;
  g_audio_mode = MUSIC_CHILL;
  c4.dist = 0; c4.y = 0; c4.vy = 0; c4.invuln = 0; c4.jumps = 0;
  c4.obs[0].x = 360; c4.obs[0].kind = 0;
  c4.obs[1].x = 540; c4.obs[1].kind = 1;
  c4.obs[2].x = 710; c4.obs[2].kind = 0;
}

static void update_draw_cap4(float dt, unsigned int held, unsigned int pressed) {
  int space = (c4.dist > 60.0f);
  c4.dist += dt * 5.0f;
  if (c4.invuln > 0) c4.invuln -= dt;

  if ((pressed & PSP_CTRL_CROSS) && c4.jumps < 2) {
    c4.vy = space ? 305.0f : 285.0f;
    c4.jumps++;
    audio_play_sfx(480.0f, 0.09f, 0);
  }
  float grav = space ? 540.0f : 760.0f;
  c4.y += c4.vy * dt;
  c4.vy -= grav * dt;
  if (c4.y <= 0.0f) { c4.y = 0.0f; c4.vy = 0.0f; c4.jumps = 0; }

  draw_night_bg(space);
  unsigned int floor_c = space ? RGBA(26, 22, 68, 255) : (c4.dist > 30 ? RGBA(86, 18, 42, 255) : RGBA(42, 48, 76, 255));
  draw_rect(0, 214, 480, 58, floor_c);
  draw_rect(0, 214, 480, 2, RGBA(255, 211, 105, 220));

  if (!space) {
    draw_rect(175, 78, 130, 74, RGBA(20, 26, 48, 200));
    draw_rect(175, 78, 130, 2, RGBA(255, 211, 105, 180));
    draw_text(186, 110, 1.0f, RGBA(255, 232, 163, 255), c4.dist > 30 ? "CINEPOLIS: HAIL MARY" : "  MUSEO DE TARDE");
  }

  int crouch = (held & PSP_CTRL_DOWN) && c4.y < 2.0f;
  for (int i = 0; i < 3; i++) {
    c4.obs[i].x -= 165.0f * dt;
    if (c4.obs[i].x < -30) {
      c4.obs[i].x = 500.0f + (i * 75);
      c4.obs[i].kind = space ? 1 : 0;
    }
    if (c4.obs[i].kind == 0) {
      draw_circle(c4.obs[i].x, 202, 14, RGBA(120, 132, 162, 255), 12);
      draw_circle(c4.obs[i].x + 14, 205, 10, RGBA(140, 152, 180, 255), 10);
    } else {
      draw_circle(c4.obs[i].x, 200, 12, RGBA(74, 222, 128, 255), 12);
      draw_rect(c4.obs[i].x - 4, 196, 3, 3, RGBA(5, 35, 15, 255));
      draw_rect(c4.obs[i].x + 2, 196, 3, 3, RGBA(5, 35, 15, 255));
    }
    if (fabsf(c4.obs[i].x - 84.0f) < 18.0f && c4.y < 24.0f && c4.invuln <= 0.0f) {
      c4.invuln = 1.0f;
      audio_play_sfx(190.0f, 0.12f, 0);
    }
  }

  if (c4.dist > 82.0f) {
    float fx = 480.0f - ((c4.dist - 82.0f) / 18.0f) * 240.0f;
    draw_rect(fx, 134, 54, 68, RGBA(255, 211, 105, 255));
    draw_rect(fx + 5, 139, 44, 58, RGBA(18, 28, 60, 255));
    draw_text(fx + 8, 160, 1.0f, RGBA(255, 107, 157, 255), "FOTO ♥");
  }

  if (c4.invuln <= 0.0f || ((int)(g_time * 16) & 1)) {
    float h = crouch ? 14.0f : 26.0f;
    float py = 214.0f - c4.y - h;
    draw_rect(74, py, 20, h, RGBA(255, 107, 157, 255));
    draw_circle(84, py - 7, 8, RGBA(255, 224, 189, 255), 10);
  }

  char hud[64];
  snprintf(hud, sizeof(hud), "Recorrido: %d%%  |  [X] Doble Salto   [▼] Agacharse", (int)c4.dist);
  draw_text(18, 246, 1.0f, RGBA(255, 255, 255, 255), hud);
  if (c4.dist >= 100.0f) complete_chapter(3);
}

// =========================================================
// CAPÍTULO 5: CAMINO NOCTURNO + PUZZLE DEL ABRIGO PRESTADO
// =========================================================
typedef struct {
  int phase;
  float px, py;
  int visited[4];
  char toast[64];
  int order[9], rot[9];
  int cx, cy, sel;
} Cap5Data;
static Cap5Data c5;

static void init_cap5(void) {
  g_state = ST_CAP5;
  g_audio_mode = MUSIC_NIGHT;
  c5.phase = 0; c5.px = 240; c5.py = 232;
  for (int i = 0; i < 4; i++) c5.visited[i] = 0;
  snprintf(c5.toast, sizeof(c5.toast), "Camina por los recuerdos hasta el árbol ▲");
  int init_ord[9] = {4, 0, 2, 1, 7, 5, 3, 6, 8};
  int init_rot[9] = {0, 1, 0, 0, 0, 3, 0, 0, 0};
  for (int i = 0; i < 9; i++) { c5.order[i] = init_ord[i]; c5.rot[i] = init_rot[i]; }
  c5.cx = 0; c5.cy = 0; c5.sel = -1;
}

static void update_draw_cap5(float dt, float ax, float ay, unsigned int pressed) {
  draw_night_bg(c5.phase == 1);

  if (c5.phase == 0) {
    const float mx[4] = {120, 340, 150, 330};
    const float my[4] = {196, 160, 114, 86};
    const char *ml[4] = {
      "La foto mal encuadrada",
      "La mirada antes del chiste",
      "Plan: São Paulo en julio",
      "Una Navidad distinta"
    };

    c5.px += ax * 120.0f * dt;
    c5.py += ay * 110.0f * dt;
    if (c5.px < 24) c5.px = 24;
    if (c5.px > 456) c5.px = 456;
    if (c5.py < 28) c5.py = 28;
    if (c5.py > 246) c5.py = 246;

    draw_rect(220, 34, 40, 210, RGBA(255, 211, 105, 35));
    draw_tri2d(240, 18, 214, 58, 266, 58, RGBA(25, 105, 76, 255));
    draw_circle(240, 18, 5, RGBA(255, 211, 105, 255), 8);

    for (int i = 0; i < 4; i++) {
      unsigned int mc = c5.visited[i] ? RGBA(255, 211, 105, 255) : RGBA(92, 225, 230, 255);
      draw_circle(mx[i], my[i], 9, mc, 12);
      if (!c5.visited[i] && hypotf(c5.px - mx[i], c5.py - my[i]) < 22.0f) {
        c5.visited[i] = 1;
        snprintf(c5.toast, sizeof(c5.toast), "♥ %s", ml[i]);
        audio_play_sfx(740.0f, 0.14f, 0);
      }
    }

    draw_circle(c5.px, c5.py, 9, RGBA(255, 107, 157, 255), 12);
    draw_text(20, 250, 1.0f, RGBA(255, 232, 163, 255), c5.toast);

    if (hypotf(c5.px - 240.0f, c5.py - 46.0f) < 26.0f) {
      c5.phase = 1;
      audio_play_sfx(880.0f, 0.18f, 2);
    }
  } else {
    if (pressed & PSP_CTRL_LEFT)  c5.cx = (c5.cx + 2) % 3;
    if (pressed & PSP_CTRL_RIGHT) c5.cx = (c5.cx + 1) % 3;
    if (pressed & PSP_CTRL_UP)    c5.cy = (c5.cy + 2) % 3;
    if (pressed & PSP_CTRL_DOWN)  c5.cy = (c5.cy + 1) % 3;

    int cur = c5.cy * 3 + c5.cx;
    if (pressed & PSP_CTRL_LTRIGGER) { c5.rot[cur] = (c5.rot[cur] + 3) & 3; audio_play_sfx(520, 0.06f, 0); }
    if (pressed & PSP_CTRL_RTRIGGER) { c5.rot[cur] = (c5.rot[cur] + 1) & 3; audio_play_sfx(520, 0.06f, 0); }

    if (pressed & PSP_CTRL_CROSS) {
      audio_play_sfx(660, 0.07f, 0);
      if (c5.sel < 0) c5.sel = cur;
      else {
        int t = c5.order[c5.sel]; c5.order[c5.sel] = c5.order[cur]; c5.order[cur] = t;
        int tr = c5.rot[c5.sel];  c5.rot[c5.sel] = c5.rot[cur];     c5.rot[cur] = tr;
        c5.sel = -1;
      }
    }

    draw_text(22, 34, 1.1f, RGBA(255, 211, 105, 255), "El abrigo prestado");
    draw_text(22, 54, 1.0f, RGBA(220, 230, 255, 255), "[◀▶▲▼] Mover");
    draw_text(22, 70, 1.0f, RGBA(220, 230, 255, 255), "[X] Cambiar pieza");
    draw_text(22, 86, 1.0f, RGBA(220, 230, 255, 255), "[L]/[R] Rotar pieza");

    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexMode(GU_PSM_8888, 0, 0, 0);
    sceGuTexImage(0, 128, 128, 128, coat_tex);
    sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);

    float gx = 205.0f, gy = 40.0f, ts = 62.0f;
    for (int i = 0; i < 9; i++) {
      int pc = c5.order[i];
      int sc = pc % 3, sr = pc / 3;
      float u0 = sc * (128.0f / 3.0f), v0 = sr * (128.0f / 3.0f);
      float u1 = (sc + 1) * (128.0f / 3.0f), v1 = (sr + 1) * (128.0f / 3.0f);
      float dx = gx + (i % 3) * (ts + 3.0f);
      float dy = gy + (i / 3) * (ts + 3.0f);

      float uvx[4] = {u0, u1, u1, u0};
      float uvy[4] = {v0, v0, v1, v1};
      int r = c5.rot[i];
      V2DTC *v = (V2DTC *)sceGuGetMemory(6 * sizeof(V2DTC));
      v[0] = (V2DTC){uvx[(0+r)&3], uvy[(0+r)&3], 0xFFFFFFFF, dx, dy, 0};
      v[1] = (V2DTC){uvx[(1+r)&3], uvy[(1+r)&3], 0xFFFFFFFF, dx+ts, dy, 0};
      v[2] = (V2DTC){uvx[(2+r)&3], uvy[(2+r)&3], 0xFFFFFFFF, dx+ts, dy+ts, 0};
      v[3] = (V2DTC){uvx[(0+r)&3], uvy[(0+r)&3], 0xFFFFFFFF, dx, dy, 0};
      v[4] = (V2DTC){uvx[(2+r)&3], uvy[(2+r)&3], 0xFFFFFFFF, dx+ts, dy+ts, 0};
      v[5] = (V2DTC){uvx[(3+r)&3], uvy[(3+r)&3], 0xFFFFFFFF, dx, dy+ts, 0};
      sceGuDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D, 6, 0, v);
    }
    sceGuDisable(GU_TEXTURE_2D);

    float sx = gx + c5.cx * (ts + 3.0f), sy = gy + c5.cy * (ts + 3.0f);
    draw_rect(sx, sy, ts, 3, RGBA(92, 225, 230, 255));
    draw_rect(sx, sy + ts - 3, ts, 3, RGBA(92, 225, 230, 255));
    if (c5.sel >= 0) {
      float fx = gx + (c5.sel % 3) * (ts + 3.0f), fy = gy + (c5.sel / 3) * (ts + 3.0f);
      draw_rect(fx, fy, ts, 3, RGBA(255, 211, 105, 255));
    }

    int solved = 1;
    for (int i = 0; i < 9; i++) if (c5.order[i] != i || c5.rot[i] != 0) solved = 0;
    if (solved) complete_chapter(4);
  }
}

// =========================================================
// HUB DEL ÁRBOL, ÁLBUM Y CARTA FINAL
// =========================================================
static void draw_hub(unsigned int pressed) {
  int all = 1, count = 0;
  for (int i = 0; i < 5; i++) { if (g_cleared[i]) count++; else all = 0; }
  draw_night_bg(all);

  draw_rect(230, 174, 20, 26, RGBA(82, 48, 22, 255));
  draw_tri2d(240, 34, 195, 86, 285, 86, RGBA(18, 86, 62, 255));
  draw_tri2d(240, 68, 175, 130, 305, 130, RGBA(18, 86, 62, 255));
  draw_tri2d(240, 104, 154, 178, 326, 178, RGBA(18, 86, 62, 255));
  draw_circle(240, 32, all ? 9 : 6, all ? RGBA(255,211,105,255) : RGBA(255,211,105,110), 10);

  const float ox[5] = {222, 260, 204, 244, 280};
  const float oy[5] = {80, 96, 138, 146, 162};
  for (int i = 0; i < 5; i++) {
    if (g_cleared[i]) draw_circle(ox[i], oy[i], 7, ORB_COLS[i], 12);
    else draw_circle(ox[i], oy[i], 6, RGBA(255,255,255,45), 10);
  }

  if (pressed & (PSP_CTRL_LEFT | PSP_CTRL_UP))    g_hub_sel = (g_hub_sel + 5) % 6;
  if (pressed & (PSP_CTRL_RIGHT | PSP_CTRL_DOWN)) g_hub_sel = (g_hub_sel + 1) % 6;
  if (pressed & PSP_CTRL_SELECT) { g_demo_unlock = !g_demo_unlock; audio_play_sfx(660, 0.08f, 0); }
  if (pressed & PSP_CTRL_TRIANGLE) { g_state = ST_ALBUM; audio_play_sfx(660, 0.08f, 0); }

  int can_play = 0;
  if (g_hub_sel < 5) {
    can_play = g_demo_unlock || g_hub_sel == 0 || g_cleared[g_hub_sel - 1] || g_cleared[g_hub_sel];
  } else {
    can_play = all || g_demo_unlock;
  }

  draw_rect(18, 198, 444, 64, RGBA(8, 14, 34, 225));
  draw_rect(18, 198, 444, 2, RGBA(255, 211, 105, 220));
  draw_text(28, 206, 1.1f, can_play ? RGBA(255, 211, 105, 255) : RGBA(140, 150, 175, 255), CAP_TITLES[g_hub_sel]);
  char sub[96];
  snprintf(sub, sizeof(sub), "Esf:%d/5 | [◀▶] [X]Ir [△]Album [SELECT]%s",
           count, g_demo_unlock ? "DemoON" : "Demo");
  draw_text(28, 232, 1.0f, RGBA(210, 225, 255, 255), sub);

  if ((pressed & PSP_CTRL_CROSS) && can_play) {
    audio_play_sfx(740, 0.12f, 0);
    if (g_hub_sel == 5) {
      g_state = ST_LETTER; g_letter_scroll = 0;
    } else {
      g_cur_cap = g_hub_sel;
      g_story_step = 0;
      g_state = ST_STORY;
    }
  }
}

static void draw_letter(float dt, float ay, unsigned int pressed) {
  draw_night_bg(1);
  g_letter_scroll += ay * 60.0f * dt;
  if (g_letter_scroll < 0) g_letter_scroll = 0;
  if (g_letter_scroll > 80) g_letter_scroll = 80;

  draw_rect(26, 22, 428, 228, RGBA(252, 244, 224, 245));
  draw_rect(26, 22, 428, 3, RGBA(255, 211, 105, 255));
  draw_text(42, 36 - g_letter_scroll, 1.2f, RGBA(140, 75, 8, 255), "Para Liss · Nuestro 2026 ♥");
  draw_text_wrapped(42, 64 - g_letter_scroll, 396, 1.0f, RGBA(38, 24, 12, 255),
    "Llegar al cierre del primer año no es poner un punto final, sino doblar una esquina con mapa en mano. "
    "El mejor archivo no está en la nube, sino en la forma en que nos seguimos eligiendo cuando se apagan las cámaras.\n\n"
    "Gracias por este 2026, Liss. Por ser el inicio, el refugio y el próximo viaje.");
  draw_text(42, 226, 1.0f, RGBA(130, 70, 10, 255), "[○] Volver al Árbol Encendido   [▲/▼] Leer");
  if (pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_CROSS)) { g_state = ST_HUB; audio_play_sfx(660, 0.08f, 0); }
}

static void draw_album(unsigned int pressed) {
  draw_night_bg(0);
  if (pressed & PSP_CTRL_LEFT)  g_album_idx = (g_album_idx + 4) % 5;
  if (pressed & PSP_CTRL_RIGHT) g_album_idx = (g_album_idx + 1) % 5;
  draw_rect(36, 36, 408, 196, RGBA(10, 18, 44, 235));
  draw_rect(36, 36, 408, 2, ORB_COLS[g_album_idx]);
  draw_text(52, 52, 1.2f, RGBA(255, 211, 105, 255), CAP_TITLES[g_album_idx]);
  if (g_cleared[g_album_idx] || g_demo_unlock) {
    draw_text_wrapped(52, 86, 376, 1.0f, RGBA(240, 245, 255, 255), STORY_LINES[g_album_idx][0]);
    draw_text_wrapped(52, 146, 376, 1.0f, RGBA(185, 215, 255, 255), STORY_LINES[g_album_idx][1]);
  } else {
    draw_text(52, 118, 1.1f, RGBA(140, 150, 180, 255), "Recuerdo aún por desbloquear...");
  }
  draw_text(52, 206, 1.0f, RGBA(92, 225, 230, 255), "[◀/▶] Cambiar recuerdo   [○] Volver");
  if (pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_TRIANGLE)) g_state = ST_HUB;
}

int main(void) {
  setup_callbacks();
  init_bokeh();
  build_textures();
  audio_init();

  void *fbp0 = guGetStaticVramBuffer(BUF_WIDTH, SCR_HEIGHT, GU_PSM_8888);
  void *fbp1 = guGetStaticVramBuffer(BUF_WIDTH, SCR_HEIGHT, GU_PSM_8888);
  void *zbp  = guGetStaticVramBuffer(BUF_WIDTH, SCR_HEIGHT, GU_PSM_4444);

  sceGuInit();
  sceGuStart(GU_DIRECT, gu_list);
  sceGuDrawBuffer(GU_PSM_8888, fbp0, BUF_WIDTH);
  sceGuDispBuffer(SCR_WIDTH, SCR_HEIGHT, fbp1, BUF_WIDTH);
  sceGuDepthBuffer(zbp, BUF_WIDTH);
  sceGuOffset(2048 - (SCR_WIDTH / 2), 2048 - (SCR_HEIGHT / 2));
  sceGuViewport(2048, 2048, SCR_WIDTH, SCR_HEIGHT);
  sceGuDepthRange(65535, 0);
  sceGuScissor(0, 0, SCR_WIDTH, SCR_HEIGHT);
  sceGuEnable(GU_SCISSOR_TEST);
  sceGuDepthFunc(GU_GEQUAL);
  sceGuDisable(GU_CULL_FACE);
  sceGuEnable(GU_BLEND);
  sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
  sceGuShadeModel(GU_SMOOTH);
  sceGuFinish();
  sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
  sceDisplayWaitVblankStart();
  sceGuDisplay(GU_TRUE);

  sceCtrlSetSamplingCycle(0);
  sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
  unsigned int prev_btn = 0;
  const float dt = 1.0f / 60.0f;

  while (g_running) {
    SceCtrlData pad;
    sceCtrlReadBufferPositive(&pad, 1);
    unsigned int held = pad.Buttons;
    unsigned int pressed = held & ~prev_btn;
    prev_btn = held;

    float ax = (pad.Lx - 128) / 128.0f;
    float ay = (pad.Ly - 128) / 128.0f;
    if (fabsf(ax) < 0.18f) ax = 0.0f;
    if (fabsf(ay) < 0.18f) ay = 0.0f;
    if (held & PSP_CTRL_LEFT)  ax = -1.0f;
    if (held & PSP_CTRL_RIGHT) ax =  1.0f;
    if (held & PSP_CTRL_UP)    ay = -1.0f;
    if (held & PSP_CTRL_DOWN)  ay =  1.0f;

    g_time += dt;
    for (int i = 0; i < 24; i++) {
      g_bokeh[i].y -= g_bokeh[i].sp * dt;
      if (g_bokeh[i].y < -16) g_bokeh[i].y = 288;
    }

    sceGuStart(GU_DIRECT, gu_list);
    sceGuClearColor(RGBA(4, 8, 24, 255));
    sceGuClearDepth(0);
    sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);
    sceGuDisable(GU_DEPTH_TEST);

    switch (g_state) {
      case ST_TITLE:
        draw_night_bg(1);
        draw_text(132, 82, 2.0f, RGBA(255, 211, 105, 255), "PRIMER AÑO");
        draw_text(136, 114, 1.1f, RGBA(255, 255, 255, 255), "La historia de Iker y Liss");
        draw_text(154, 138, 1.0f, RGBA(92, 225, 230, 255), "6 ENE 2026  ♥  NAVIDAD 2026");
        if (((int)(g_time * 2.5f)) & 1)
          draw_text(146, 206, 1.1f, RGBA(255, 232, 163, 255), "Presiona [X] o [START]");
        if (pressed & (PSP_CTRL_CROSS | PSP_CTRL_START)) {
          g_state = ST_HUB;
          audio_play_sfx(780.0f, 0.14f, 0);
        }
        break;

      case ST_HUB:
        draw_hub(pressed);
        break;

      case ST_STORY:
        draw_night_bg(0);
        draw_circle(240, 96, 26, ORB_COLS[g_cur_cap], 18);
        draw_text(145, 136, 1.1f, RGBA(255, 211, 105, 255), CAP_TITLES[g_cur_cap]);
        draw_vn_box(STORY_SPEAKER[g_cur_cap][g_story_step], STORY_LINES[g_cur_cap][g_story_step],
                    g_story_step == 0 ? "[X] Siguiente" : "[X] ¡Jugar!");
        if (pressed & PSP_CTRL_CROSS) {
          audio_play_sfx(660.0f, 0.08f, 0);
          if (g_story_step == 0) g_story_step = 1;
          else {
            if (g_cur_cap == 0) init_cap1();
            if (g_cur_cap == 1) init_cap2();
            if (g_cur_cap == 2) init_cap3();
            if (g_cur_cap == 3) init_cap4();
            if (g_cur_cap == 4) init_cap5();
          }
        }
        break;

      case ST_CAP1: update_draw_cap1(dt, ax, ay, held, pressed); break;
      case ST_CAP2: update_draw_cap2(dt, ax, held, pressed); break;
      case ST_CAP3: update_draw_cap3(dt, pressed); break;
      case ST_CAP4: update_draw_cap4(dt, held, pressed); break;
      case ST_CAP5: update_draw_cap5(dt, ax, ay, pressed); break;
      case ST_LETTER: draw_letter(dt, ay, pressed); break;
      case ST_ALBUM: draw_album(pressed); break;
    }

    if (g_state >= ST_CAP1 && g_state <= ST_CAP5 && (pressed & PSP_CTRL_START)) {
      g_state = ST_HUB;
      g_audio_mode = MUSIC_NIGHT;
    }

    sceGuFinish();
    sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
    sceDisplayWaitVblankStart();
    sceGuSwapBuffers();
  }

  audio_shutdown();
  sceGuTerm();
  sceKernelExitGame();
  return 0;
}
