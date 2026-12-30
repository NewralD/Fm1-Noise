/* SPDX-License-Identifier: GPL-3.0-only */
/* Brusverk: the noise engine. Integers only, no 64-bit division, no float: the FM-1's chip has neither.
 * Six wall layers -> saturation -> two cross-coupled feedback loops -> filter -> mass (fold + clip) -> crush ->
 * history buffer (stutter, tape stop) -> gate -> small room -> DC block. Runs in the audio interrupt. */

enum { P_MUR, P_GRUS, P_FRAS, P_SKROT, P_TJUT, P_KOD, P_RATE, P_TON, P_FB, P_CROSS, P_LENA, P_LENB,
       P_CUT, P_RES, P_TYP, P_KLANG, P_MASSA, P_BITAR, P_VIK, P_RUM, P_RAGE, P_FART, P_KFIL, P_KLOOP, NW,
       K_TAKT = NW, K_RYTM, K_NIVA, K_DUCK, K_TON, K_FALL, K_SVEP, K_DIST, NP };   /* NW: the wall's; the rest: the kick's */
enum { G_HACKA, G_FRYS, G_STRIMLA, G_KAPA, G_KROSSA, G_STOPP, G_SKRIK, G_RAS, NG };

static volatile uint8_t par[NP];                 /* 0..127, the main loop writes */
static volatile uint32_t gl_held;                /* glitches held by keys, a bit each */
static volatile uint32_t gl_auto;                /* ... and by RASERI (the engine writes) */
static volatile uint32_t hack_sel = 3;           /* stutter length, 0 (long) .. 7 (short) */
static volatile uint32_t hit_inc;                /* a metal hit: its pitch, 0 = none */
static volatile uint32_t rip_add;                /* the big knobs turned: tearing */
static volatile uint32_t running;                /* PLAY */
static volatile uint32_t kick_on;                /* the kick drum */
static volatile uint32_t kick_sync;              /* start the bar now */
static volatile uint32_t kick_n;                 /* kicks so far (for the lamp) */
static volatile uint32_t eng_reset;              /* empty the loops */

#define LBITS 15u                                /* 32768 samples: 0.74 s a loop */
#define LMASK ((1u << LBITS) - 1u)
static int16_t dla[1u << LBITS] __attribute__((section(".pool")));
static int16_t dlb[1u << LBITS] __attribute__((section(".pool")));
static int16_t hist[2u << LBITS] __attribute__((section(".pool")));   /* stereo, 0.74 s */
static int16_t room[3][2048] __attribute__((section(".pool")));

#define WF_N 120u
static volatile uint8_t wf_lvl[WF_N];            /* for the screen: the last block, 120 levels */
static volatile uint32_t wf_seq;

static uint32_t nrng = 0x1F123BB5u;
static inline uint32_t rnd(void) { nrng ^= nrng << 13; nrng ^= nrng >> 17; nrng ^= nrng << 5; return nrng; }
static inline int32_t clampi(int32_t x, int32_t a, int32_t b) { return x < a ? a : x > b ? b : x; }
/* soft clip: slope 1.5 at 0, flat at +-32767 */
static inline int32_t sat(int32_t x)
{
    int32_t q;
    if (x > 32767) return 32767;
    if (x < -32767) return -32767;
    q = (x * x) >> 15;                           /* x^2, Q15 (0..32766) */
    return (x * 3 - ((q * x) >> 15)) >> 1;
}
/* the fold: past full scale the wave turns back instead of flattening (needs |x| < 2^30) */
static inline int32_t fold(int32_t x)
{
    uint32_t u = (uint32_t)(x + 32768) & 0x1FFFFu;   /* period 4 full scales */
    return u < 65536u ? (int32_t)u - 32768 : 98303 - (int32_t)u;
}

/* 2^(x/4096) in Q16, x 0..4095 (33 points, straight lines between) */
static const uint32_t EXP2[33] = {
    65536, 66971, 68438, 69936, 71468, 73032, 74632, 76266, 77936, 79642, 81386, 83169, 84990, 86851, 88752, 90696, 92682,
    94711, 96785, 98905, 101070, 103283, 105545, 107856, 110218, 112631, 115098, 117618, 120194, 122825, 125515, 128263, 131072};
static uint32_t exp2q(uint32_t base, uint32_t x)     /* base * 2^(x/4096); the caller keeps it under 2^32 */
{
    uint32_t f = x & 4095u, i = f >> 7, m = EXP2[i] + (((EXP2[i + 1u] - EXP2[i]) * (f & 127u)) >> 7);
    return (uint32_t)(((uint64_t)base * m) >> 16) << (x >> 12);
}

static uint32_t eff(uint32_t id, uint32_t g)     /* a value as heard: the glitches bend it */
{
    uint32_t v = par[id];
    if (g >> G_RAS & 1u) switch (id) {
        case P_MUR: case P_GRUS: case P_MASSA: return 127;
        case P_FRAS: case P_SKROT: return 100;
        case P_FB: return 95;
        case P_CROSS: return 88;
        case P_CUT: return 124;
        default: break;
    }
    if (g >> G_SKRIK & 1u) switch (id) {
        case P_FB: return 118;
        case P_CROSS: return 104;
        case P_LENA: return 12;
        case P_LENB: return 27;
        case P_KLANG: return 122;
        case P_RES: return 76;
        default: break;
    }
    if (g >> G_KROSSA & 1u && id == P_BITAR) return 18;
    return v;
}
static inline int32_t lvl(uint32_t v) { return (int32_t)((v * v * 32767u) / 16129u); }   /* 0..127 squared -> Q15 */

/* the kick's bars: sixteen steps, bit 0 the first. The last pattern throws dice instead */
static const uint16_t KPAT[8] = {0x1111, 0x0101, 0x5555, 0xDDDD, 0x0C05, 0x1449, 0xFFFF, 0};
#define K_BPM(v) (40u + 2u * (v))                /* 40 .. 294 */

static struct {
    uint32_t clk, step, ph, env, pit;            /* step clock, step, the drum's phase; envelopes in Q30 */
} kk;

static struct {
    /* noise layers */
    int32_t brown, mu1, mu2, gr, grh, glp, frl, shp;
    uint32_t kopos;
    uint32_t m1, m2, m3, o1, o2, chp;
    int32_t chaos, chs;                          /* the step, slewed */
    /* loops */
    uint32_t w, lena_q8, lenb_q8;
    int32_t ya, yb, la, lb, ha, hb;
    /* filter, two channels: low, band */
    int32_t lo[2], bp[2], cutq;
    /* history */
    uint32_t hw, hstart, hpos, hlen, tape, tapev;
    uint8_t hon, ton;
    uint32_t chop;
    int32_t gate, run, rip, hit;
    uint32_t hitph, hitinc;
    uint32_t rp;
    int32_t rl, dcx[2], dcy[2], g[6];
    uint32_t at[2];                              /* RASERI: blocks left */
    uint8_t ag[2];
} e;

#ifdef DINGHY_HOST
#define KOD_MASK 4095u
#else
#define KOD_MASK 32767u                          /* the firmware plays 32 KB of its own machine code */
#endif
static void engine(int32_t *out, uint32_t n);

static void raseri(void)                         /* once a block (5.8 ms): the machine glitches by itself */
{
    static const uint8_t PICK[8] = {G_HACKA, G_HACKA, G_STRIMLA, G_KROSSA, G_KAPA, G_STOPP, G_SKRIK, G_FRYS};
    uint32_t r = running ? par[P_RAGE] : 0u, k, a = 0;
    for (k = 0; k < 2u; k++) {
        if (e.at[k]) { e.at[k]--; }
        else if (r > 2u && (rnd() >> 16) < r * r / 5u + 20u) {
            uint32_t x = rnd() >> 24;
            e.ag[k] = PICK[rnd() >> 29];
            e.at[k] = e.ag[k] == G_KAPA ? 4u + (x >> 4) : 7u + ((x * x) >> 9);   /* 40 ms .. 0.8 s */
            if (!(gl_held >> G_HACKA & 1u)) hack_sel = rnd() >> 29;
        }
        if (e.at[k]) a |= 1u << e.ag[k];
    }
    gl_auto = a;
}

static void engine(int32_t *out, uint32_t n)
{
    const uint8_t *kod = (const uint8_t *)(uintptr_t)engine;
    uint32_t g, i, k, typ, bits, thr, inc1, inc2, m1i, m2i, m3i, chi, chopi, ta, tb, froze, vik, kstep;
    uint32_t kclk, kinc, kdec, kpat, ksw, kdg;
    int32_t klev, kduck;
    int32_t tg[6], fbk, crs, damp, cutb, kfil, kloop, dmp, mass, rum, fmamt;
    raseri();
    g = running ? gl_held | gl_auto : 0;
    if (eng_reset) {
        for (i = 0; i <= LMASK; i++) dla[i] = dlb[i] = 0;
        e.ya = e.yb = 0; eng_reset = 0;
    }
    if (!running && e.run == 0) return;          /* silent: costs nothing */
    for (k = 0; k < 6u; k++) tg[k] = lvl(eff(k, g));
    froze = g >> G_FRYS & 1u;
    fbk = (int32_t)(eff(P_FB, g) * 361u);        /* up to 1.4, Q15 */
    crs = (int32_t)(eff(P_CROSS, g) * 310u);     /* up to 1.2 */
    if (froze) { fbk = 32700; crs = 0; }
    damp = (int32_t)exp2q(700u, eff(P_KLANG, g) * 178u);   /* one-pole k, Q15: 150 Hz .. ~30000 */
    if (damp > 30000 || froze) damp = 32000;
    ta = exp2q(34000u, eff(P_LENA, g) * 251u);   /* samples, Q8: 3 ms .. 0.7 s */
    tb = exp2q(34000u, eff(P_LENB, g) * 251u);
    if (ta > (32000u << 8)) ta = 32000u << 8;
    if (tb > (32000u << 8)) tb = 32000u << 8;
    kloop = (int32_t)par[P_KLOOP];
    cutb = (int32_t)(eff(P_CUT, g) * 280u);      /* 1/4096 octaves above 40 Hz: 8.7 octaves */
    kfil = (int32_t)par[P_KFIL];
    typ = par[P_TYP] >> 5;
    dmp = 32767 - (int32_t)(eff(P_RES, g) * 246u);   /* 1/Q, Q15: 1 .. 0.047 */
    mass = 160 + (int32_t)((eff(P_MASSA, g) * eff(P_MASSA, g)) >> 1);   /* Q8: 0.6 .. 32 */
    vik = par[P_VIK];
    bits = eff(P_BITAR, g);
    bits = bits > 120u ? 0u : 15u - bits / 9u;    /* low bits dropped: 2 .. 15 */
    if (bits > 14u) bits = 14u;
    rum = (int32_t)(par[P_RUM] * 200u);
    thr = 5000000u + par[P_GRUS] * 90000u;       /* crackle density */
    inc1 = exp2q(1947821u, par[P_TON] * 247u);   /* 20 Hz .. 4 kHz */
    inc2 = inc1 + (inc1 >> 1) + (inc1 >> 7);
    m1i = inc1 * 4u + (inc1 >> 2) * 2u; m2i = inc1 * 6u + (inc1 >> 1) + (inc1 >> 3); m3i = inc1 + (inc1 >> 2);
    chi = exp2q(1220u << 4, par[P_FART] * 278u); /* chaos steps: 0.2 .. 80 a second */
    chopi = exp2q(292174u, (hack_sel << 12) * 5u / 8u);   /* 3 .. 60 Hz */
    kstep = exp2q(1311u, par[P_RATE] * 214u);    /* bytes a frame, Q16: 0.02 .. 2 */
    fmamt = tg[4];
    kclk = kick_on && running ? K_BPM(par[K_TAKT]) * 6493u : 0u;   /* a wrap = a sixteenth */
    kpat = par[K_RYTM] >> 4;
    kinc = exp2q(2921731u, par[K_TON] * 64u);    /* 30 .. 120 Hz */
    kdec = exp2q(1300u, (127u - par[K_FALL]) * 172u);   /* 1/time constant, Q26: 1.2 s .. 30 ms */
    ksw = par[K_SVEP];
    kdg = 256u + ((par[K_DIST] * par[K_DIST]) >> 1);    /* Q8: 1 .. 32 */
    klev = (int32_t)(par[K_NIVA] * 258u);
    kduck = (int32_t)par[K_DUCK];
    if (kick_sync) { kick_sync = 0; kk.step = 15; kk.clk = ~0u; }
    if (rip_add) { e.rip += (int32_t)(rip_add * 5000u); rip_add = 0; if (e.rip > 32767) e.rip = 32767; }
    if (hit_inc) { e.hitinc = hit_inc; e.hit = 32767; hit_inc = 0; }

    {                                            /* stutter: remember where the slice starts */
        uint32_t on = g >> G_HACKA & 1u;
        e.hlen = (20000u >> (hack_sel >> 1)) - ((hack_sel & 1u) ? (6000u >> (hack_sel >> 1)) : 0u);
        if (on && !e.hon) { e.hstart = e.hw; e.hpos = 0; }
        e.hon = (uint8_t)on;
        on = g >> G_STOPP & 1u;
        if (on && !e.ton) { e.tape = 0; e.tapev = 0; }
        e.ton = (uint8_t)on;
    }

    for (i = 0; i < n; i++) {
        int32_t w = (int32_t)rnd() >> 16, x, s = 0, a, b, c, dly, ch, l, r;
        /* chaos: random steps, slewed a little */
        { uint32_t o = e.chp; e.chp += chi; if (e.chp < o) e.chs = (int32_t)rnd() >> 16; }
        e.chaos += (e.chs - e.chaos) >> 6;
        ch = e.chaos;
        if (!(i & 15u)) {                        /* 2.7 kHz: levels and the filter glide */
            for (k = 0; k < 6u; k++) e.g[k] += (tg[k] - e.g[k]) >> 3;
            c = cutb + ((ch * kfil) >> 9) + (e.rip >> 3);   /* +-2 octaves */
            c = clampi(c, 0, 35200);
            c = (int32_t)exp2q(93u * 4u, (uint32_t)c) >> 2;  /* 2 pi 40 / 88200, Q15 */
            if (c > 27000) c = 27000;
            e.cutq += (c - e.cutq) >> 2;
            e.rip -= (e.rip >> 6) + (e.rip > 0);
            e.hit -= (e.hit >> 8) + (e.hit > 0);
            e.run += running ? (32767 - e.run + 15) >> 4 : -((e.run >> 4) + (e.run > 0));
        }

        /* MUR: brown noise, two poles near 190 Hz that chaos moves, fuzz */
        e.brown += ((w - e.brown) * 1700) >> 15;
        a = 900 + (ch >> 6);
        e.mu1 += ((e.brown - e.mu1) * a) >> 15;
        e.mu2 += ((e.mu1 - e.mu2) * (a * 4)) >> 15;
        x = sat(e.mu2 * 44 + 3000);
        s += (x * (e.g[0] >> 1)) >> 14;
        /* GRUS: crackle with a held level, high-passed, fuzz */
        e.gr = (e.gr * 30800) >> 15;
        if (rnd() < thr * 2u) e.gr = w * 2;
        if (!(rnd() >> 19)) e.grh = (int32_t)(rnd() >> 18);
        x = (e.gr >> 1) * (6000 + e.grh) >> 13;
        e.glp += ((x - e.glp) * 1600) >> 15;
        s += (sat((x - e.glp) * 2) * (e.g[1] >> 1)) >> 14;
        /* FRAS: white noise without its lower half */
        e.frl += ((w - e.frl) * 13500) >> 15;
        s += ((w - e.frl) * (e.g[2] >> 1)) >> 15;
        /* SKROT: three oscillators ring-modulated, chaos detunes them; the hits and the tearing use it too */
        e.m1 += m1i + (uint32_t)((ch >> 5) * (int32_t)(m1i >> 11));
        e.m2 += m2i;
        e.m3 += m3i + (uint32_t)((ch >> 5) * (int32_t)(m3i >> 11));
        x = (int32_t)e.m2 >> 16;
        if ((int32_t)e.m1 < 0) x = -x;
        if ((int32_t)e.m3 < 0) x = (e.gr >> 1) - (x >> 1);
        e.shp += ((x - e.shp) * 1000) >> 15;
        x -= e.shp;
        s += (sat(x) * (e.g[3] >> 1)) >> 15;
        s += (((x + w) >> 1) * (e.rip >> 1)) >> 13;
        if (e.hit) {
            e.hitph += e.hitinc;
            a = (int32_t)e.hitph >> 16;
            if ((int32_t)(e.hitph * 5u + (e.hitph >> 1)) < 0) a = -a;
            if ((int32_t)(e.hitph * 3u - (e.hitph >> 2)) < 0) a = -a;
            s += (a * (e.hit >> 1)) >> 13;
        }
        /* TJUT: two oscillators, frequency-modulated by loop A */
        e.o2 += inc2;
        a = (int32_t)e.o2 < 0 ? -9000 : 9000;
        e.o1 += inc1 + (uint32_t)(((e.ya * (fmamt >> 5)) >> 10) * 12000) + (uint32_t)(e.rip * 2000)
              + (uint32_t)((a >> 6) * (int32_t)(inc1 >> 9));
        s += ((((int32_t)e.o1 >> 17) + a) * (e.g[4] >> 1)) >> 14;
        /* KOD: machine code as 8-bit sound */
        e.kopos += kstep + (uint32_t)(e.rip << 1);
        x = ((int32_t)kod[(e.kopos >> 16) & KOD_MASK] - 128) * 220;
        s += (x * (e.g[5] >> 1)) >> 14;

        s = sat(s);
        /* the loops. The lengths glide (tape-like); chaos shakes them against each other */
        e.lena_q8 += (uint32_t)((int32_t)(ta - e.lena_q8) >> 11);
        e.lenb_q8 += (uint32_t)((int32_t)(tb - e.lenb_q8) >> 11);
        b = froze ? 0 : s >> 1;
        c = (ch * kloop) >> 13;                  /* +-508 */
        dly = (int32_t)e.lena_q8 + (int32_t)(e.lena_q8 >> 10) * c;
        dly = clampi(dly, 512, (int32_t)(32700u << 8));
        k = e.w - ((uint32_t)dly >> 8);
        x = dla[k & LMASK]; a = dla[(k - 1u) & LMASK];
        x += ((a - x) * (dly & 255)) >> 8;
        e.la += ((x - e.la) * damp) >> 15;
        e.ha += (e.la - e.ha) >> 8;
        e.ya = sat(((e.la - e.ha) * 21845) >> 15);   /* (sat's slope is 1.5: unity for small signals) */
        dly = (int32_t)e.lenb_q8 - (int32_t)(e.lenb_q8 >> 10) * c;
        dly = clampi(dly, 512, (int32_t)(32700u << 8));
        k = e.w - ((uint32_t)dly >> 8);
        x = dlb[k & LMASK]; a = dlb[(k - 1u) & LMASK];
        x += ((a - x) * (dly & 255)) >> 8;
        e.lb += ((x - e.lb) * damp) >> 15;
        e.hb += (e.lb - e.hb) >> 8;
        e.yb = sat(((e.lb - e.hb) * 21845) >> 15);
        a = b + (int32_t)(((int64_t)e.ya * fbk + (int64_t)e.yb * crs) >> 15) + (w >> 10);   /* (a spark: never dead silent) */
        c = b + (int32_t)(((int64_t)e.yb * fbk + (int64_t)e.ya * crs) >> 15) - (w >> 10);
        dla[e.w & LMASK] = (int16_t)clampi(a, -32767, 32767);
        dlb[e.w & LMASK] = (int16_t)clampi(c, -32767, 32767);
        e.w++;

        l = b + e.ya + (e.yb >> 3);
        r = b + e.yb + (e.ya >> 3);
        for (k = 0; k < 2u; k++) {               /* the filter (state variable, twice a frame), then the mass */
            int32_t in = (k ? r : l) >> 1, lo = e.lo[k], bp = e.bp[k], hp, y, z;
            for (z = 0; z < 2; z++) {
                lo += (int32_t)(((int64_t)bp * e.cutq) >> 15);
                hp = in - lo - (int32_t)(((int64_t)bp * dmp) >> 15);
                bp += (int32_t)(((int64_t)hp * e.cutq) >> 15);
                bp = clampi(bp, -150000, 150000);
                lo = clampi(lo, -150000, 150000);
            }
            e.lo[k] = lo; e.bp[k] = bp;
            y = typ == 0u ? lo : typ == 1u ? bp : typ == 2u ? hp : lo + hp;
            y = clampi(y, -200000, 200000);
            y = (int32_t)(((int64_t)y * mass) >> 7);
            z = sat(y + 1500);
            if (vik) z += ((fold(y) - z) * (int32_t)vik) >> 7;
            if (bits) z = ((z >> bits) * (1 << bits)) + (1 << bits >> 1);
            if (k) r = z; else l = z;
        }

        /* the history: tape stop reads ever slower, the stutter repeats the slice before it */
        hist[(e.hw & LMASK) * 2u] = (int16_t)clampi(l, -32767, 32767);
        hist[(e.hw & LMASK) * 2u + 1u] = (int16_t)clampi(r, -32767, 32767);
        if (e.ton) {
            if (e.tapev < 65536u) e.tapev += 3u;     /* how much slower: standstill after 0.5 s */
            e.tape += e.tapev;
            k = e.tape >> 16;
            if (k > 32000u) { l = r = 0; }
            else {
                k = (e.hw - k) & LMASK;
                l = hist[k * 2u]; r = hist[k * 2u + 1u];
                if (e.tapev >= 65536u) l = r = 0;
            }
        } else if (e.hon) {
            k = (e.hstart - e.hlen + e.hpos) & LMASK;
            l = hist[k * 2u]; r = hist[k * 2u + 1u];
            if (++e.hpos >= e.hlen) e.hpos = 0;
        }
        if (!e.hon || e.ton || e.hw - e.hstart < 11999u) e.hw++;   /* (a held stutter stops the recording) */

        /* STRIMLA, KAPA, PLAY */
        e.chop += chopi;
        a = (g >> G_KAPA & 1u) || ((g >> G_STRIMLA & 1u) && (int32_t)e.chop < 0) ? 0 : 32767;
        e.gate += (a - e.gate) >> 4;
        l = (l * (e.gate >> 1)) >> 14; r = (r * (e.gate >> 1)) >> 14;

        if (rum) {                               /* three combs */
            static const uint16_t RL[3] = {1481, 1777, 2011};
            int32_t in = (l + r) >> 3;
            a = 0;
            for (k = 0; k < 3u; k++) {
                x = room[k][(e.rp - RL[k]) & 2047u];
                a += x;
                room[k][e.rp & 2047u] = (int16_t)clampi(in + ((x * 27500) >> 15), -32767, 32767);
            }
            e.rp++;
            e.rl += ((a - e.rl) * 14000) >> 15;
            l += (e.rl * rum) >> 15; r += ((a - e.rl) * rum) >> 15;
        }
        /* the kick: a sine that falls, driven; the wall ducks under it. The glitches leave it alone: it holds the beat */
        if (kclk) {
            uint32_t o = kk.clk;
            kk.clk += kclk;
            if (kk.clk < o) {
                kk.step = (kk.step + 1u) & 15u;
                if (kpat < 7u ? KPAT[kpat] >> kk.step & 1u : !kk.step || (rnd() >> 30) == 0u) {
                    kk.env = kk.pit = 1u << 30; kk.ph = 0; kick_n++;
                }
            }
        }
        if (kk.env > 32768u) {
            kk.env -= ((kk.env >> 14) * kdec) >> 12;
            kk.pit -= ((kk.pit >> 14) * 60000u) >> 12;   /* 25 ms */
            kk.ph += kinc + (kinc >> 8) * (((kk.pit >> 15) * ksw) >> 11);
            x = (int32_t)kk.ph >> 16;
            x = (x * (32768 - (x < 0 ? -x : x))) >> 13;
            x = clampi(x, -32767, 32767);
            a = (int32_t)(kk.env >> 15);         /* Q15 */
            if (a > 32767) a = 32767;
            x = (x * a) >> 15;
            x += (((w * (int32_t)(kk.pit >> 18)) >> 12) * (int32_t)ksw) >> 10;   /* the beater */
            x = sat((x * (int32_t)kdg) >> 8);
            x = (x * klev) >> 15;
            a = 32767 - ((a * kduck) >> 7);
            l = ((l * (a >> 1)) >> 14) + x;
            r = ((r * (a >> 1)) >> 14) + x;
        }
        for (k = 0; k < 2u; k++) {               /* DC away, a last soft clip, PLAY's fade; ~-3 dB */
            x = k ? r : l;
            e.dcy[k] = x - e.dcx[k] + e.dcy[k] - (e.dcy[k] >> 8);
            e.dcx[k] = x;
            x = sat((e.dcy[k] * 5) >> 3);
            out[2u * i + k] += (((x * 23000) >> 15) * (e.run >> 1)) >> 14;
        }
    }
    for (i = 0; i < WF_N; i++) {                 /* the screen's line */
        int32_t v = out[4u * i];
        wf_lvl[i] = (uint8_t)((v < 0 ? -v : v) >> 7);
    }
    wf_seq++;
}
