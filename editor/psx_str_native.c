/*
 * Fast, hardware-accurate PS1 MDEC v2 / v3 (.STR) frame decoder DLL
 * for Thousand Arms Studio (called from Python via ctypes).
 * Decodes a single PS1 .STR frame payload (starting at the 8-byte BS header:
 * len_u16, 0x3800, qscale_u16, version_u16) into tightly packed RGB24.
 */
#include <stdint.h>
#include <string.h>
#include <math.h>

#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#else
#define EXPORT
#endif

static const uint8_t kZigZag[64] = {
     0,  1,  8, 16,  9,  2,  3, 10,
    17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34,
    27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36,
    29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46,
    53, 60, 61, 54, 47, 55, 62, 63
};

static const uint8_t kDefaultQT[64] = {
     2, 16, 19, 22, 26, 27, 29, 34,
    16, 16, 22, 24, 27, 29, 34, 37,
    19, 22, 26, 27, 29, 34, 34, 38,
    22, 22, 26, 27, 29, 34, 37, 40,
    22, 26, 27, 29, 32, 35, 40, 48,
    26, 27, 29, 32, 35, 40, 48, 58,
    26, 27, 29, 34, 38, 46, 56, 69,
    27, 29, 35, 38, 46, 56, 69, 83
};

/* Standard MPEG-1 / PS1 BS v2/v3 AC VLC table: {code, bits, run, level}
 * run == -1 => EOB (code 10), run == -2 => ESCAPE (code 000001) */
typedef struct { uint16_t code; uint8_t bits; int8_t run; int16_t level; } VlcEntry;
static const VlcEntry kAcVlc[] = {
    {0x0002,  2, -1,  0}, /* EOB */
    {0x0003,  2,  0,  1},
    {0x0003,  3,  1,  1},
    {0x0004,  4,  0,  2},
    {0x0005,  4,  2,  1},
    {0x0005,  5,  0,  3},
    {0x0007,  5,  3,  1},
    {0x0006,  5,  4,  1},
    {0x0006,  6,  1,  2},
    {0x0007,  6,  5,  1},
    {0x0005,  6,  6,  1},
    {0x0004,  6,  7,  1},
    {0x0001,  6, -2,  0}, /* ESCAPE */
    {0x0006,  7,  0,  4},
    {0x0004,  7,  2,  2},
    {0x0007,  7,  8,  1},
    {0x0005,  7,  9,  1},
    {0x0026,  8,  0,  5},
    {0x0021,  8,  0,  6},
    {0x0025,  8,  1,  3},
    {0x0024,  8,  3,  2},
    {0x0027,  8, 10,  1},
    {0x0023,  8, 11,  1},
    {0x0022,  8, 12,  1},
    {0x0020,  8, 13,  1},
    {0x000A, 10,  0,  7},
    {0x000C, 10,  1,  4},
    {0x000B, 10,  2,  3},
    {0x000F, 10,  4,  2},
    {0x0009, 10,  5,  2},
    {0x000E, 10, 14,  1},
    {0x000D, 10, 15,  1},
    {0x0008, 10, 16,  1},
    {0x001D, 12,  0,  8},
    {0x0018, 12,  0,  9},
    {0x0013, 12,  0, 10},
    {0x0010, 12,  0, 11},
    {0x001B, 12,  1,  5},
    {0x0014, 12,  2,  4},
    {0x001C, 12,  3,  3},
    {0x0012, 12,  4,  3},
    {0x001E, 12,  6,  2},
    {0x0015, 12,  7,  2},
    {0x0011, 12,  8,  2},
    {0x001F, 12, 17,  1},
    {0x001A, 12, 18,  1},
    {0x0019, 12, 19,  1},
    {0x0017, 12, 20,  1},
    {0x0016, 12, 21,  1},
    {0x001A, 13,  0, 12},
    {0x0019, 13,  0, 13},
    {0x0018, 13,  0, 14},
    {0x0017, 13,  0, 15},
    {0x0016, 13,  1,  6},
    {0x0015, 13,  1,  7},
    {0x0014, 13,  2,  5},
    {0x0013, 13,  3,  4},
    {0x0012, 13,  5,  3},
    {0x0011, 13,  9,  2},
    {0x0010, 13, 10,  2},
    {0x001F, 13, 22,  1},
    {0x001E, 13, 23,  1},
    {0x001D, 13, 24,  1},
    {0x001C, 13, 25,  1},
    {0x001B, 13, 26,  1},
    {0x001F, 14,  0, 16},
    {0x001E, 14,  0, 17},
    {0x001D, 14,  0, 18},
    {0x001C, 14,  0, 19},
    {0x001B, 14,  0, 20},
    {0x001A, 14,  0, 21},
    {0x0019, 14,  0, 22},
    {0x0018, 14,  0, 23},
    {0x0017, 14,  0, 24},
    {0x0016, 14,  0, 25},
    {0x0015, 14,  0, 26},
    {0x0014, 14,  0, 27},
    {0x0013, 14,  0, 28},
    {0x0012, 14,  0, 29},
    {0x0011, 14,  0, 30},
    {0x0010, 14,  0, 31},
    {0x001F, 15,  1,  8},
    {0x001E, 15,  1,  9},
    {0x001D, 15,  1, 10},
    {0x001C, 15,  1, 11},
    {0x001B, 15,  1, 12},
    {0x001A, 15,  1, 13},
    {0x0019, 15,  1, 14},
    {0x0018, 15,  0, 32},
    {0x0017, 15,  0, 33},
    {0x0016, 15,  0, 34},
    {0x0015, 15,  0, 35},
    {0x0014, 15,  0, 36},
    {0x0013, 15,  0, 37},
    {0x0012, 15,  0, 38},
    {0x0011, 15,  0, 39},
    {0x0010, 15,  0, 40},
    {0x0013, 16,  1, 15},
    {0x0012, 16,  1, 16},
    {0x0011, 16,  1, 17},
    {0x0010, 16,  1, 18},
    {0x0014, 16,  6,  3},
    {0x001A, 16, 11,  2},
    {0x0019, 16, 12,  2},
    {0x0018, 16, 13,  2},
    {0x0017, 16, 14,  2},
    {0x0016, 16, 15,  2},
    {0x0015, 16, 16,  2},
    {0x001F, 16, 27,  1},
    {0x001E, 16, 28,  1},
    {0x001D, 16, 29,  1},
    {0x001C, 16, 30,  1},
    {0x001B, 16, 31,  1},
};

/* DC differential VLC tables for BS v3 (MPEG-1 intra luminance & chrominance) */
static const struct { uint16_t code; uint8_t bits; uint8_t size; } kDcLum[] = {
    {0x04, 3, 0}, {0x00, 2, 1}, {0x01, 2, 2}, {0x05, 3, 3}, {0x06, 3, 4},
    {0x0E, 4, 5}, {0x1E, 5, 6}, {0x3E, 6, 7}, {0x7E, 7, 8}
};
static const struct { uint16_t code; uint8_t bits; uint8_t size; } kDcChr[] = {
    {0x00, 2, 0}, {0x01, 2, 1}, {0x02, 2, 2}, {0x06, 3, 3}, {0x0E, 4, 4},
    {0x1E, 5, 5}, {0x3E, 6, 6}, {0x7E, 7, 7}, {0xFE, 8, 8}
};

typedef struct {
    const uint16_t *words;
    int n_words;
    int pos;
    uint32_t buf;
    int cnt;
} BitReader;

static inline void br_refill(BitReader *br) {
    while (br->cnt <= 16) {
        uint16_t w = (br->pos < br->n_words) ? br->words[br->pos++] : 0;
        br->buf |= ((uint32_t)w << (16 - br->cnt));
        br->cnt += 16;
    }
}
static inline uint32_t br_peek(BitReader *br, int n) {
    br_refill(br);
    return br->buf >> (32 - n);
}
static inline void br_skip(BitReader *br, int n) {
    br->buf <<= n;
    br->cnt -= n;
}
static inline uint32_t br_read(BitReader *br, int n) {
    uint32_t v = br_peek(br, n);
    br_skip(br, n);
    return v;
}

static float g_cos[8][8];
static int g_cos_ready = 0;
static void init_cos(void) {
    if (g_cos_ready) return;
    for (int x = 0; x < 8; ++x)
        for (int u = 0; u < 8; ++u)
            g_cos[x][u] = (float)((u == 0 ? 0.3535533905932738 : 0.5) * cos((2 * x + 1) * u * 3.14159265358979323846 / 16.0));
    g_cos_ready = 1;
}

static void idct8x8(const float in[64], float out[64]) {
    float tmp[64];
    for (int r = 0; r < 8; ++r) {
        const float *row = in + r * 8;
        for (int x = 0; x < 8; ++x) {
            float s = 0.0f;
            for (int u = 0; u < 8; ++u) if (row[u] != 0.0f) s += row[u] * g_cos[x][u];
            tmp[r * 8 + x] = s;
        }
    }
    for (int x = 0; x < 8; ++x) {
        for (int y = 0; y < 8; ++y) {
            float s = 0.0f;
            for (int v = 0; v < 8; ++v) {
                float tv = tmp[v * 8 + x];
                if (tv != 0.0f) s += tv * g_cos[y][v];
            }
            out[y * 8 + x] = s;
        }
    }
}

static int decode_dc_v3(BitReader *br, int is_chr, int *prev_dc) {
    int sz = 0;
    if (!is_chr) {
        for (int i = 0; i < 9; ++i) {
            if (br_peek(br, kDcLum[i].bits) == kDcLum[i].code) {
                br_skip(br, kDcLum[i].bits); sz = kDcLum[i].size; break;
            }
        }
    } else {
        for (int i = 0; i < 9; ++i) {
            if (br_peek(br, kDcChr[i].bits) == kDcChr[i].code) {
                br_skip(br, kDcChr[i].bits); sz = kDcChr[i].size; break;
            }
        }
    }
    int diff = 0;
    if (sz > 0) {
        int v = (int)br_read(br, sz);
        if (v < (1 << (sz - 1))) v -= (1 << sz) - 1;
        diff = v;
    }
    *prev_dc += diff;
    return *prev_dc;
}

static inline float clamp_coeff(int v) {
    if (v < -1024) v = -1024;
    if (v > 1023) v = 1023;
    return (float)v;
}

static void decode_block(BitReader *br, int qscale, int ver, int is_chr, int *prev_dc, float out[64]) {
    float coeff[64];
    memset(coeff, 0, sizeof(coeff));

    int dc;
    if (ver >= 3) {
        dc = decode_dc_v3(br, is_chr, prev_dc) * 4;
    } else {
        int raw_dc = (int)br_read(br, 10);
        if (raw_dc & 0x200) raw_dc -= 0x400;
        dc = raw_dc;
    }
    coeff[0] = clamp_coeff(dc * kDefaultQT[0]);

    int k = 0;
    while (1) {
        int matched = 0;
        for (int i = 0; i < (int)(sizeof(kAcVlc) / sizeof(kAcVlc[0])); ++i) {
            if (br_peek(br, kAcVlc[i].bits) == kAcVlc[i].code) {
                br_skip(br, kAcVlc[i].bits);
                matched = 1;
                if (kAcVlc[i].run == -1) {
                    goto done_block; /* EOB */
                } else if (kAcVlc[i].run == -2) {
                    int run = (int)br_read(br, 6);
                    int lvl = (int)br_read(br, 10);
                    if (lvl & 0x200) lvl -= 0x400;
                    k += run + 1;
                    if (k < 64) {
                        int ri = kZigZag[k];
                        coeff[ri] = clamp_coeff((lvl * kDefaultQT[ri] * qscale) / 8);
                    }
                } else {
                    int sign = (int)br_read(br, 1);
                    int lvl = sign ? -kAcVlc[i].level : kAcVlc[i].level;
                    k += kAcVlc[i].run + 1;
                    if (k < 64) {
                        int ri = kZigZag[k];
                        coeff[ri] = clamp_coeff((lvl * kDefaultQT[ri] * qscale) / 8);
                    }
                }
                break;
            }
        }
        if (!matched) break;
    }
done_block:
    idct8x8(coeff, out);
    for (int i = 0; i < 64; ++i) {
        if (out[i] < -128.0f) out[i] = -128.0f;
        if (out[i] >  127.0f) out[i] =  127.0f;
    }
}

static inline uint8_t clamp_u8(int v) { return v < 0 ? 0 : (v > 255 ? 255 : (uint8_t)v); }

EXPORT int decode_psx_bs_frame(const uint8_t *raw, int raw_len, int w, int h, uint8_t *rgb_out) {
    if (!raw || raw_len < 10 || !rgb_out || w <= 0 || h <= 0) return 0;
    init_cos();
    uint16_t qscale = (uint16_t)(raw[4] | (raw[5] << 8));
    uint16_t ver    = (uint16_t)(raw[6] | (raw[7] << 8));
    if (qscale == 0) qscale = 1;

    BitReader br;
    br.words = (const uint16_t *)(raw + 8);
    br.n_words = (raw_len - 8) / 2;
    br.pos = 0; br.buf = 0; br.cnt = 0;

    int mb_w = (w + 15) / 16;
    int mb_h = (h + 15) / 16;
    int prev_y = 0, prev_cr = 0, prev_cb = 0;
    float cr[64], cb[64], yblk[4][64];

    for (int mx = 0; mx < mb_w; ++mx) {
        for (int my = 0; my < mb_h; ++my) {
            decode_block(&br, qscale, ver, 1, &prev_cr, cr);
            decode_block(&br, qscale, ver, 1, &prev_cb, cb);
            for (int b = 0; b < 4; ++b)
                decode_block(&br, qscale, ver, 0, &prev_y, yblk[b]);

            for (int py = 0; py < 16; ++py) {
                int gy = my * 16 + py;
                if (gy >= h) continue;
                int cyi = (py >> 1) * 8;
                int byo = (py & 7) * 8;
                uint8_t *row = rgb_out + gy * w * 3;
                for (int px = 0; px < 16; ++px) {
                    int gx = mx * 16 + px;
                    if (gx >= w) continue;
                    float Y = yblk[(py >> 3) * 2 + (px >> 3)][byo + (px & 7)] + 128.0f;
                    int ci = cyi + (px >> 1);
                    float Cb = cb[ci], Cr = cr[ci];
                    row[gx * 3 + 0] = clamp_u8((int)(Y + 1.402f * Cr));
                    row[gx * 3 + 1] = clamp_u8((int)(Y - 0.344136f * Cb - 0.714136f * Cr));
                    row[gx * 3 + 2] = clamp_u8((int)(Y + 1.772f * Cb));
                }
            }
        }
    }
    return 1;
}

/* Hardware-accurate PS1 XA-ADPCM 4-bit stereo/mono sector decoder (from cdrom.c).
 * Decodes `n_sectors` concatenated 2324-byte Form 2 XA audio sectors into signed 16-bit PCM.
 * Returns total stereo sample frames written (each frame = 2 int16s: L, R). */
static inline int16_t clamp_s16(int32_t v) {
    return v < -32768 ? -32768 : (v > 32767 ? 32767 : (int16_t)v);
}

EXPORT int decode_xa_adpcm_sectors(const uint8_t *sectors, int n_sectors, int stereo, int16_t *pcm_out) {
    static const int k0[5] = { 0, 60, 115, 98, 122 };
    static const int k1[5] = { 0, 0, -52, -55, -60 };
    int32_t hl[2] = {0, 0}, hr[2] = {0, 0};
    int frames = 0;

    for (int s = 0; s < n_sectors; ++s) {
        const uint8_t *data = sectors + s * 2324;
        for (int g = 0; g < 18; ++g) {
            const uint8_t *grp = data + g * 128;
            if (stereo) {
                for (int blk = 0; blk < 4; ++blk) {
                    uint8_t h_l = grp[4 + blk * 2];
                    uint8_t h_r = grp[4 + blk * 2 + 1];
                    int sl = 12 - (int)(h_l & 0x0F); if (sl < 0) sl = 0;
                    int sr = 12 - (int)(h_r & 0x0F); if (sr < 0) sr = 0;
                    int fl = (h_l >> 4) & 3;
                    int fr = (h_r >> 4) & 3;
                    for (int i = 0; i < 28; ++i) {
                        uint8_t b = grp[16 + blk + i * 4];
                        int32_t nl = b & 0x0F; if (nl >= 8) nl -= 16;
                        int32_t nr = (b >> 4) & 0x0F; if (nr >= 8) nr -= 16;
                        int32_t out_l = clamp_s16((nl << sl) + ((k0[fl] * hl[0] + k1[fl] * hl[1] + 32) >> 6));
                        int32_t out_r = clamp_s16((nr << sr) + ((k0[fr] * hr[0] + k1[fr] * hr[1] + 32) >> 6));
                        hl[1] = hl[0]; hl[0] = out_l;
                        hr[1] = hr[0]; hr[0] = out_r;
                        pcm_out[frames * 2 + 0] = (int16_t)out_l;
                        pcm_out[frames * 2 + 1] = (int16_t)out_r;
                        frames++;
                    }
                }
            } else {
                for (int blk = 0; blk < 8; ++blk) {
                    uint8_t hm = grp[4 + blk];
                    int sm = 12 - (int)(hm & 0x0F); if (sm < 0) sm = 0;
                    int fm = (hm >> 4) & 3;
                    int byte_col = blk >> 1;
                    int hi_nib = blk & 1;
                    for (int i = 0; i < 28; ++i) {
                        uint8_t b = grp[16 + byte_col + i * 4];
                        int32_t nm = hi_nib ? ((b >> 4) & 0x0F) : (b & 0x0F);
                        if (nm >= 8) nm -= 16;
                        int32_t out_m = clamp_s16((nm << sm) + ((k0[fm] * hl[0] + k1[fm] * hl[1] + 32) >> 6));
                        hl[1] = hl[0]; hl[0] = out_m;
                        pcm_out[frames * 2 + 0] = (int16_t)out_m;
                        pcm_out[frames * 2 + 1] = (int16_t)out_m;
                        frames++;
                    }
                }
            }
        }
    }
    return frames;
}
