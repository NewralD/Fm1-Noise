/* SPDX-License-Identifier: GPL-3.0-only */
/* Brusverk: a harsh noise wall instrument for the M-VAVE FM-1, on Dinghy's platform. engine.h is the sound, this file
 * the panel and the screen. Every key, button and knob does something: README.md has the map. */
#include <stdint.h>
#define APP_NAME "BRUSVERK"
static void app_idle(void);
#define LCD_IDLE app_idle                       /* the keys are read while the screen's DMA runs */
#include "platform.c"
#include "engine.h"

static void app_audio(int32_t *out, uint32_t n) { engine(out, n); }

/* ---- pages: four values each on KNOB 1..4. \1 \2 \3 = A-ring, A-dots, O-dots (text() draws them) */
static const char *const PNAME[NP] = {"MUR", "GRUS", "FR\2S", "SKROT", "TJUT", "KOD", "K.FART", "TON", "FEEDB", "KORS",
    "LOOP A", "LOOP B", "FILTER", "RESON", "TYP", "KLANG", "MASSA", "BITAR", "VIK", "RUM", "RASERI", "FART", "FILTER", "LOOP",
    "TAKT", "RYTM", "NIV\1", "DUCK", "TON", "FALL", "SVEP", "DIST"};
static const char *const PAGE[8] = {"V\2GG", "K\2LLA", "LOOP", "FILTER", "MASSA", "KAOS", "KICK 1", "KICK 2"};
#define KICK_PAGE 6u                             /* HOME again and again: wall, kick 1, kick 2 */
static const char *const RNAME[8] = {"4/4", "HALV", "8-DEL", "GALOPP", "BRUTEN", "SYNK", "16-DEL", "SLUMP"};
static const uint8_t KICK0[NP - NW] = {50, 0, 110, 85, 40, 46, 75, 36};   /* 140 bpm, 4/4 */
static const uint8_t PAGE_BTN[6] = {BTN_HOME, BTN_ENV, BTN_GLO, BTN_EDIT, BTN_FX, BTN_LFO};
static const char *const GNAME[NG] = {"HACKA", "FRYS", "STRIMLA", "KAPA", "KROSSA", "STOPP", "SKRIK", "RAS"};
static const char *const TNAME[4] = {"L\1G", "BAND", "H\3G", "NOTCH"};

#define NPRE 7u
static const char *const PRE_NAME[NPRE] = {"BETONG", "LAVIN", "PL\1T", "MODEM", "INGEN INPUT", "DAMM", "STRUPE"};
static const uint8_t PRE[NPRE][NW] = {
    /* mur gru frs skr tju kod kfa ton  fb crs  la  lb cut res typ kla mas bit vik rum rag far kfi klo */
    {127, 120,  75,  45,   0,  60,  70,  30,  82, 53, 30, 63, 112, 10,  0, 92, 118, 127, 20,  8,   0, 88,  8, 10},
    {115, 105,  95, 100,  80,  95,  80,  50,  95, 85, 20, 87, 116, 40,  0,114, 100, 127, 50, 10,  85, 97, 57, 50},
    { 45,  40,  25, 127,  45,  25,  60,  60,  86, 74, 10, 31,  92, 85, 32,118,  92, 127, 30, 50,  40, 66, 64, 38},
    {  0,  15,   0,  35,  50, 127,  50,  90,  55, 21, 85, 95,  55, 70, 64,114,  80,  40,  0,  8,  70, 82, 64,  0},
    {  0,   0,   0,   0,   0,   0,  60,  40, 114, 85,  8, 20, 104, 70,  0,110,  70, 127, 10, 25,  20, 38, 57, 44},
    { 25, 127,  20,   0,   0,  15,  10,  40,  77, 53, 44,109, 104, 20,  0,110,  55, 127,  0, 60,  12, 72, 38, 12},
    { 45,  30,  40,  70, 127,   0,  60,  74, 109,105, 15, 43,  98,100, 32,122, 104, 127, 35, 25,  45, 95, 45, 64}};

/* ---- what survives a power-off (SAVE) */
static struct { uint8_t ver, pre, kick, v[NP]; } set;
static uint8_t undo[8][NW], undo_n, undo_w;
static uint32_t page, pre, latch, latched, held_keys, flash_msg_t, rage_mem = 60;
static char msg[16];

static char *put(char *p, const char *a) { while (*a) *p++ = *a++; *p = 0; return p; }
static char *put_u(char *p, uint32_t v)
{
    char b[10];
    uint32_t n = 0;
    do { b[n++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    while (n) *p++ = b[--n];
    *p = 0;
    return p;
}
static void say(const char *s) { put(msg, s); flash_msg_t = fm1_ms; }
static void say_val(uint32_t id)                /* "FILTER 80" */
{
    char *p = put(msg, PNAME[id]);
    *p++ = ' ';
    put_u(p, id == K_TAKT ? K_BPM(par[id]) : par[id] * 100u / 127u);
    flash_msg_t = fm1_ms;
}
static void keep(void)                          /* for SEL held = undo */
{
    uint32_t i;
    for (i = 0; i < NW; i++) undo[undo_w][i] = par[i];
    undo_w = (uint8_t)((undo_w + 1u) & 7u);
    if (undo_n < 8u) undo_n++;
}
static void preset(uint32_t n)
{
    uint32_t i;
    for (i = 0; i < NW; i++) par[i] = PRE[n % NPRE][i];
    say(PRE_NAME[n % NPRE]);
}
static void kick_set(uint32_t on)
{
    kick_on = on;
    if (on) { kick_sync = 1; running = 1; }
    say(on ? "KICK P\1" : "KICK AV");
}
static uint32_t rmain(void) { static uint32_t x = 0x2545F491u; x += fm1_ms; x ^= x << 13; x ^= x >> 17; x ^= x << 5; x |= !x; return x >> 8; }
static uint32_t rr(uint32_t a, uint32_t b) { return a + rmain() % (b - a + 1u); }
static void randomize(void)
{
    uint32_t i;
    for (i = 0; i < NW; i++) par[i] = (uint8_t)rr(0, 127);
    par[P_FB] = (uint8_t)rr(45, 100); par[P_CUT] = (uint8_t)rr(65, 127); par[P_KLANG] = (uint8_t)rr(60, 127);
    par[P_MASSA] = (uint8_t)rr(50, 127); par[P_RES] = (uint8_t)rr(0, 95); par[P_RUM] = (uint8_t)rr(0, 50);
    par[P_KLOOP] = (uint8_t)rr(0, 70);
    if (rr(0, 2)) par[P_BITAR] = 127;
    if (rr(0, 2)) par[P_TYP] = 0;
    say("SLUMP");
}

/* ---- the keys. White 1-8: the glitches. White 9-16: stutter in eight lengths. Black 1-6: the six layers on and off.
 * Black 7-11: metal hits */
static const uint8_t WHITE[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
static const uint8_t BLACK[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};
static const uint32_t HIT[5] = {17530387u, 31166000u, 53566000u, 89600000u, 158700000u};   /* 180 Hz .. 1.6 kHz */
static uint8_t layer_mem[6];

static void key_down(uint32_t k)
{
    uint32_t i;
    for (i = 0; i < 16u; i++) if (WHITE[i] == k) {
        if (i >= 8u) hack_sel = i - 8u;
        else if (latch) latched ^= 1u << i;
        running = 1;
        return;
    }
    for (i = 0; i < 11u; i++) if (BLACK[i] == k) {
        if (i < 6u) {                           /* a layer off, or back as it was */
            if (par[i]) { layer_mem[i] = par[i]; par[i] = 0; }
            else par[i] = layer_mem[i] ? layer_mem[i] : 100u;
            say_val(i);
        } else { hit_inc = HIT[i - 6u]; running = 1; say("SLAG"); }
        return;
    }
}

/* SEQ: a gesture loop. First press arms it, the first key starts it, the second press closes the loop and plays it,
 * the third ends it. Keys played meanwhile sound on top */
#define SEQ_MAX 256u
static struct { uint32_t t, keys; } seq_ev[SEQ_MAX];
static uint32_t seq_n, seq_t0, seq_len, seq_i, seq_keys;
static uint32_t seq_mode;                       /* 0 off, 1 armed / recording, 2 playing */
static void seq_press(void)
{
    if (seq_mode == 0u) { seq_mode = 1; seq_n = 0; say("SPELA IN"); }
    else if (seq_mode == 1u && seq_n) {
        seq_len = fm1_ms - seq_t0;
        if (seq_len < 60u) seq_len = 60u;
        seq_t0 = fm1_ms; seq_i = 0; seq_mode = 2; say("SLINGA");
    } else { seq_mode = 0; seq_keys = 0; say("SLINGA AV"); }
}
static void seq_run(uint32_t live)
{
    static uint32_t last;
    if (seq_mode == 1u) {
        if (live != last || !seq_n) {
            if (!seq_n && live) seq_t0 = fm1_ms;
            if ((seq_n || live) && seq_n < SEQ_MAX) { seq_ev[seq_n].t = fm1_ms - seq_t0; seq_ev[seq_n].keys = live; seq_n++; }
        }
    } else if (seq_mode == 2u) {
        if (fm1_ms - seq_t0 >= seq_len) { seq_t0 += seq_len; seq_i = 0; }
        while (seq_i < seq_n && seq_ev[seq_i].t <= fm1_ms - seq_t0) seq_keys = seq_ev[seq_i++].keys;
    }
    last = live;
}

static uint32_t midi_keys;                      /* MIDI notes play the same keys (F3 = 53 the first) */
static void keys_scan(void)
{
    static uint32_t prev;
    uint32_t live = fm1_in.notes | midi_keys, keys, down, k, g = 0;
    seq_run(live);
    keys = live | seq_keys;
    down = keys & ~prev;
    prev = keys;
    for (k = 0; k < 27u; k++) if (down >> k & 1u) key_down(k);
    held_keys = keys;
    if (!latch) for (k = 0; k < 8u; k++) if (keys >> WHITE[k] & 1u) g |= 1u << k;
    for (k = 8; k < 16u; k++) if (keys >> WHITE[k] & 1u) g |= 1u << G_HACKA;
    gl_held = g | latched;
}
static void midi_in(void)                       /* notes: the keys. CC 20..51: the 32 values, in the pages' order */
{
    uint8_t st, a, b;
    while (midi_get(&st, &a, &b)) {
        uint32_t t = st & 0xF0u;
        if ((t == 0x90u || t == 0x80u) && a >= 53u && a < 80u) {
            if (t == 0x90u && b) midi_keys |= 1u << (a - 53u);
            else midi_keys &= ~(1u << (a - 53u));
            keys_scan();
        } else if (t == 0xB0u) {
            if (a >= 20u && a < 20u + NP) par[a - 20u] = b & 127u;
            else if (a == 123u || a == 120u) { midi_keys = 0; latched = 0; }
        }
    }
}
static uint32_t idle_ok;
static void app_idle(void) { if (idle_ok) { idle_ok = 0; midi_in(); keys_scan(); idle_ok = 1; } }

/* ---- the screen: a photocopy. Black, dirty white, one red */
#define C_PAP RGB(233, 229, 220)
#define C_RED RGB(224, 24, 12)
#define C_COAL RGB(44, 40, 36)

static int32_t text(int32_t x, int32_t y, const felucca_font_t *f, const char *s, uint16_t c)   /* cv_text and A-ring, dots */
{
    for (; *s; s++) {
        char t[2] = {*s, 0};
        int32_t m;
        if (*s > 3) { x = cv_text(x, y, f, t, c); continue; }
        t[0] = *s == 3 ? 'O' : 'A';
        m = x + text_w(f, t) / 2 - 1;
        if (*s == 1) { cv_rect(m - 1, y - 1, 3, 1, c); cv_pset(m - 1, y, c); cv_pset(m + 1, y, c); cv_rect(m - 1, y + 1, 3, 1, c); }
        else { cv_rect(m - 2, y, 2, 2, c); cv_rect(m + 2, y, 2, 2, c); }
        x = cv_text(x, y, f, t, c);
    }
    return x;
}
static int32_t tw(const felucca_font_t *f, const char *s)
{
    int32_t w = 0;
    for (; *s; s++) { char t[2] = {*s > 3 ? *s : *s == 3 ? 'O' : 'A', 0}; w += text_w(f, t); }
    return w;
}
static uint32_t srnd(void) { static uint32_t x = 77u; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }

#define WF_ROWS 32u
static uint8_t wf[WF_ROWS][15];                 /* 120 cells a row, a bit each */
static uint32_t wf_top;

static void draw_wall(void)                     /* 240 x 64: the wall falls, torn sideways when it glitches */
{
    uint32_t r, i, g = gl_held | gl_auto, tear = running && g ? 24u : 0u;
    if (running && !(g >> G_FRYS & 1u)) {
        wf_top = (wf_top + WF_ROWS - 1u) % WF_ROWS;
        for (i = 0; i < 15u; i++) wf[wf_top][i] = 0;
        for (i = 0; i < WF_N; i++)
            if (wf_lvl[i] > (srnd() >> 24)) wf[wf_top][i >> 3] |= (uint8_t)(1u << (i & 7u));
    }
    cv_begin(240, 64, C_BLACK);
    for (r = 0; r < WF_ROWS; r++) {
        const uint8_t *row = wf[(wf_top + r) % WF_ROWS];
        uint32_t ofs = tear && !(srnd() >> 30) ? srnd() % tear : 0u;
        uint16_t c = ofs > 12u ? C_RED : C_PAP;
        for (i = 0; i < WF_N; i++) {
            uint32_t j = (i + ofs) % WF_N;
            if (row[j >> 3] >> (j & 7u) & 1u) cv_rect((int32_t)(2u * i), (int32_t)(2u * r), 2, 2, c);
        }
    }
    cv_blit(0, 32);
}
static void label(int32_t x, const char *s, uint16_t c)   /* the letters sit on black, like a label maker's */
{
    cv_rect(x, 6, tw(&FONT_S, s) + 10, 20, C_BLACK);
    text(x + 5, 8, &FONT_S, s, c);
}
static void draw_head(void)
{
    const char *s = *msg && fm1_ms - flash_msg_t < 1500u ? msg : PRE_NAME[pre % NPRE], *t;
    t = !running ? "PLAY" : seq_mode == 1u ? "SEQ REC" : latch ? "L\1S" : seq_mode == 2u ? "SLINGA" : PAGE[page];
    cv_begin(240, 32, running ? C_RED : C_COAL);
    label(4, s, C_WHITE);
    label(226 - tw(&FONT_S, t), t, C_PAP);
    cv_blit(0, 0);
}
static void draw_glitch(uint32_t g)             /* eight lamps and the glitch that sounds, big */
{
    uint32_t i;
    cv_begin(240, 38, C_BLACK);
    for (i = 0; i < 8u; i++)
        cv_rect((int32_t)(i * 30u) + 1, 0, 28, 4, g >> i & 1u ? C_RED : C_COAL);
    for (i = 0; i < NG && !(g >> i & 1u); i++) ;
    if (i < NG) cv_text(120 - text_w(&FONT_L, GNAME[i]) / 2, 5, &FONT_L, GNAME[i], C_WHITE);
    cv_blit(0, 98);
}
static void draw_knobs(void)                    /* four torn paper bars, over KNOB 1..4: 240 x 104 in two strips */
{
    uint32_t half, i, x;
    for (half = 0; half < 2u; half++) {
        int32_t o = (int32_t)half * 52;
        cv_begin(240, 52, C_BLACK);
        for (i = 0; i < 4u; i++) {
            uint32_t id = page * 4u + i, v = par[id], seed = id * 2654435761u + 1u;
            int32_t x0 = (int32_t)(i * 60u) + 3, top = 82 - (int32_t)(v * 62u / 127u) - o;
            char b[12];
            const char *t = b;
            cv_rect(x0, 20 - o, 54, 62, C_COAL);
            for (x = 0; x < 54u && v; x += 3u) {
                int32_t j;
                seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
                j = (int32_t)(seed >> 30);
                if (82 - o > top + j) cv_rect(x0 + (int32_t)x, top + j, 3, 82 - o - top - j, C_PAP);
            }
            put_u(b, id == K_TAKT ? K_BPM(v) : v * 100u / 127u);
            if (id == K_RYTM) t = RNAME[v >> 4];
            if (id == P_TYP) t = TNAME[v >> 5];
            if (!half) text(x0 + 27 - tw(&FONT_S, t) / 2, 2, &FONT_S, t, C_WHITE);
            else text(x0 + 27 - tw(&FONT_S, PNAME[id]) / 2, 34, &FONT_S, PNAME[id], C_PAP);
        }
        cv_blit(0, 136 + half * 52u);
    }
}

static void turn(uint32_t id, int32_t d) { par[id] = (uint8_t)clampi((int32_t)par[id] + d, 0, 127); }

static void app_main(void)
{
    static const uint8_t KN[4] = {ENC_KNOB1, ENC_KNOB2, ENC_KNOB3, ENC_KNOB4};
    uint32_t i, t_wall = 0, head = ~0u, gdrawn = ~0u, kdrawn = ~0u, save_t = 0, sel_t = 0, glo_t = 0, arp_t = 0, tap_t = 0, beat = 0, beat_t = 0;
    preset(0);
    for (i = NW; i < NP; i++) par[i] = KICK0[i - NW];
    if (!settings_load(&set, sizeof set) && set.ver == 2u) {
        for (i = 0; i < NP; i++) par[i] = set.v[i] & 127u;
        pre = set.pre % NPRE;
        kick_on = set.kick & 1u;
    }
    *msg = 0;
    lcd_fill(0, 0, 240, 240, C_BLACK);
    for (i = 0; i < WF_ROWS * 15u; i++) wf[i / 15u][i % 15u] = (uint8_t)(srnd() & (srnd() >> 9));

    for (;;) {
        uint32_t b, rel, g, h;
        int32_t e1, big = 0;
        platform_poll();
        midi_in();
        keys_scan();
        b = fm1_input_edges(&rel);
        for (i = 0; i < 6u; i++) if (b >> PAGE_BTN[i] & 1u) page = i ? i : page == 0u ? KICK_PAGE : page == KICK_PAGE ? KICK_PAGE + 1u : 0u;
        if (b >> BTN_PLAY & 1u) {
            running ^= 1u;
            if (!running) { latched = 0; seq_mode = 0; seq_keys = 0; }
        }
        if (b >> BTN_REC & 1u) { latch ^= 1u; if (!latch) latched = 0; say(latch ? "L\1S P\1" : "L\1S AV"); }
        if (b >> BTN_SEQ & 1u) seq_press();
        /* ARP: tapped = RASERI (on the kick's pages: the kick), held = the kick, from any page */
        if (b >> BTN_ARP & 1u) { if (page >= KICK_PAGE) kick_set(!kick_on); else arp_t = fm1_ms | 1u; }
        if (arp_t && fm1_in.buttons >> BTN_ARP & 1u) {
            if (fm1_ms - arp_t > 500u) { arp_t = 0; kick_set(!kick_on); }
        } else if (arp_t) {                     /* the machine plays itself, or not */
            arp_t = 0;
            if (par[P_RAGE]) { rage_mem = par[P_RAGE]; par[P_RAGE] = 0; } else par[P_RAGE] = (uint8_t)rage_mem;
            say(par[P_RAGE] ? "RASERI P\1" : "RASERI AV");
        }
        if (page >= KICK_PAGE) {                /* here SEL taps the tempo, OCT nudges it */
            if (b >> BTN_SEL & 1u) {
                uint32_t d = fm1_ms - tap_t;
                if (tap_t && d >= 204u && d <= 1500u) { par[K_TAKT] = (uint8_t)clampi(((int32_t)(60000u / d) - 39) / 2, 0, 127); say_val(K_TAKT); }
                else say("TAKT...");
                tap_t = fm1_ms | 1u;
                kick_sync = 1;                  /* (the tap is the one) */
            }
            if (b >> BTN_OCT_DOWN & 1u) { turn(K_TAKT, -1); say_val(K_TAKT); }
            if (b >> BTN_OCT_UP & 1u) { turn(K_TAKT, 1); say_val(K_TAKT); }
            b &= ~(1u << BTN_SEL | 1u << BTN_OCT_DOWN | 1u << BTN_OCT_UP);
        }
        /* SEL: tapped = random, held = undo. GLO: tapped = the LOOP page, held = empty the loops */
        if (b >> BTN_SEL & 1u) sel_t = fm1_ms | 1u;
        if (sel_t && fm1_ms - sel_t > 500u && fm1_in.buttons >> BTN_SEL & 1u) {
            sel_t = 0;
            if (undo_n) {
                undo_n--; undo_w = (uint8_t)((undo_w + 7u) & 7u);
                for (i = 0; i < NW; i++) par[i] = undo[undo_w][i];
                say("\1NGRAT");
            } else say("INGET KVAR");
        } else if (sel_t && !(fm1_in.buttons >> BTN_SEL & 1u)) { sel_t = 0; keep(); randomize(); }
        if (b >> BTN_GLO & 1u) glo_t = fm1_ms | 1u;
        if (glo_t && !(fm1_in.buttons >> BTN_GLO & 1u)) glo_t = 0;
        if (glo_t && fm1_ms - glo_t > 700u) { glo_t = 0; eng_reset = 1; latched = 0; say("RENSAT"); }
        if (b >> BTN_OCT_DOWN & 1u) { turn(P_TON, -17); say_val(P_TON); }   /* the pitch, an octave */
        if (b >> BTN_OCT_UP & 1u) { turn(P_TON, 17); say_val(P_TON); }
        if (b >> BTN_SAVE & 1u) {               /* (the sound drops out for some 50 ms) */
            set.ver = 2; set.kick = kick_on != 0; set.pre = (uint8_t)pre;
            for (i = 0; i < NP; i++) set.v[i] = par[i];
            say(settings_save(&set, sizeof set) ? "FEL" : "SPARAT");
            save_t = fm1_ms | 1u;
        }
        for (i = 0; i < 4u; i++) if ((e1 = fm1_enc_take(KN[i])) != 0)
{
            uint32_t id = page * 4u + i;
            turn(id, e1 * (id == P_TYP ? 32 : id == K_RYTM ? 16 : id == K_TAKT ? 1 : 3));
        }
        if ((e1 = fm1_enc_take(ENC_ALGORITHM)) != 0) { turn(P_CUT, e1 * 4); say_val(P_CUT); big += e1 < 0 ? -e1 : e1; }
        if ((e1 = fm1_enc_take(ENC_SELECT)) != 0) { turn(P_FB, e1 * 4); say_val(P_FB); big += e1 < 0 ? -e1 : e1; }
        if (big) rip_add = (uint32_t)(big > 6 ? 6 : big);   /* these two also tear, the harder the faster */
        if ((e1 = fm1_enc_take(ENC_PRESETS)) != 0) {
            keep();
            pre = (uint32_t)(((int32_t)pre + e1 % (int32_t)NPRE + (int32_t)NPRE) % (int32_t)NPRE);
            preset(pre);
        }

        g = running ? gl_held | gl_auto : 0u;
        for (i = 0; i < 8u; i++) {
            fm1_led_key(KEY_LED(WHITE[i]), g >> i & 1u);
            fm1_led_key(KEY_LED(WHITE[8u + i]), (g >> G_HACKA & 1u) && hack_sel == i);
        }
        for (i = 0; i < 6u; i++) fm1_led_key(KEY_LED(BLACK[i]), par[i] != 0);
        for (i = 6; i < 11u; i++) fm1_led_key(KEY_LED(BLACK[i]), held_keys >> BLACK[i] & 1u);
        for (i = 0; i < 6u; i++) fm1_led_key(PAGE_BTN[i], page == i || (!i && page >= KICK_PAGE));
        if (kick_n != beat) { beat = kick_n; beat_t = fm1_ms; }
        if (kick_on && running) fm1_led_key(BTN_HOME, fm1_ms - beat_t < 70u);   /* HOME beats with the kick */
        fm1_led_key(BTN_PLAY, running != 0);
        fm1_led_key(BTN_REC, latch != 0);
        fm1_led_key(BTN_ARP, page >= KICK_PAGE ? kick_on != 0 : par[P_RAGE] != 0);
        fm1_led_key(BTN_SEQ, seq_mode == 2u || (seq_mode == 1u && (fm1_ms >> 7 & 1u)));
        fm1_led_key(BTN_SEL, fm1_in.buttons >> BTN_SEL & 1u);
        fm1_led_key(BTN_OCT_DOWN, par[P_TON] < 25u);
        fm1_led_key(BTN_OCT_UP, par[P_TON] > 70u);
        if (save_t && fm1_ms - save_t > 600u) save_t = 0;
        fm1_led_key(BTN_SAVE, save_t != 0);

        idle_ok = 1;
        if (fm1_ms - t_wall >= 45u) { t_wall = fm1_ms; draw_wall(); }
        h = page | (running != 0) << 4 | latch << 5 | (uint32_t)(*msg && fm1_ms - flash_msg_t < 1500u) << 6 | seq_mode << 7
            | pre << 9 | (flash_msg_t & 0x7FFFFu) << 13;
        if (h != head) { head = h; draw_head(); }
        if (g != gdrawn) { gdrawn = g; draw_glitch(g); }
        h = page;
        for (i = 0; i < 4u; i++) h = h * 131u + par[page * 4u + i];
        if (h != kdrawn) { kdrawn = h; draw_knobs(); }
        idle_ok = 0;
    }
}
