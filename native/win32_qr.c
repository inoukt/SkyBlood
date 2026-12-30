/* Minimal self-contained ISO 18004 QR Code encoder (Versions 1..6, ECC Level L, Byte mode).
   Zero external dependencies; encodes up to 134 UTF-8 bytes (SkyBlood pairing URLs are ~60 bytes -> Version 4, 33x33). */
#include <stdint.h>
#include <string.h>

#define SB_QR_MAX_SIZE 41 /* Version 6 = 41x41 */

typedef struct {
    int ver;
    int size;
    int data_bytes;
    int ecc_bytes;
    int blocks;
    int align_pos; /* 0 if none, else second alignment coordinate (first is always 6) */
} QrVerSpec;

/* ECC Level L specs for Versions 1..6 (all single-block except V6 which is 2 equal blocks) */
static const QrVerSpec kQrSpecs[6] = {
    { 1, 21,  19,  7, 1,  0 },
    { 2, 25,  34, 10, 1, 18 },
    { 3, 29,  55, 15, 1, 22 },
    { 4, 33,  80, 20, 1, 26 },
    { 5, 37, 108, 26, 1, 30 },
    { 6, 41, 136, 18, 2, 34 }, /* 2 blocks of 68 data + 18 ECC */
};

static uint8_t gf_mul(uint8_t a, uint8_t b) {
    uint8_t r = 0;
    for (int i = 0; i < 8; i++) {
        if (b & 1) r ^= a;
        uint8_t hi = a & 0x80;
        a <<= 1;
        if (hi) a ^= 0x1D; /* x^8 + x^4 + x^3 + x^2 + 1 */
        b >>= 1;
    }
    return r;
}

static void rs_compute_ecc(const uint8_t *data, int data_len, uint8_t *ecc, int ecc_len) {
    uint8_t gen[32];
    memset(gen, 0, sizeof(gen));
    gen[ecc_len - 1] = 1;
    uint8_t root = 1;
    for (int i = 0; i < ecc_len; i++) {
        for (int j = 0; j < ecc_len; j++) {
            gen[j] = gf_mul(gen[j], root);
            if (j + 1 < ecc_len) gen[j] ^= gen[j + 1];
        }
        root = gf_mul(root, 2);
    }
    memset(ecc, 0, (size_t)ecc_len);
    for (int i = 0; i < data_len; i++) {
        uint8_t factor = data[i] ^ ecc[0];
        memmove(ecc, ecc + 1, (size_t)(ecc_len - 1));
        ecc[ecc_len - 1] = 0;
        for (int j = 0; j < ecc_len; j++) {
            ecc[j] ^= gf_mul(gen[j], factor);
        }
    }
}

static void set_func(uint8_t mod[SB_QR_MAX_SIZE][SB_QR_MAX_SIZE],
                     uint8_t is_func[SB_QR_MAX_SIZE][SB_QR_MAX_SIZE],
                     int sz, int x, int y, int dark) {
    if (x < 0 || y < 0 || x >= sz || y >= sz) return;
    mod[y][x] = dark ? 1 : 0;
    is_func[y][x] = 1;
}

static void draw_finder(uint8_t mod[SB_QR_MAX_SIZE][SB_QR_MAX_SIZE],
                        uint8_t is_func[SB_QR_MAX_SIZE][SB_QR_MAX_SIZE],
                        int sz, int cx, int cy) {
    for (int dy = -4; dy <= 4; dy++) {
        for (int dx = -4; dx <= 4; dx++) {
            int adx = dx < 0 ? -dx : dx;
            int ady = dy < 0 ? -dy : dy;
            int dist = adx > ady ? adx : ady;
            int dark = (dist != 2 && dist != 4);
            set_func(mod, is_func, sz, cx + dx, cy + dy, dark);
        }
    }
}

static void draw_alignment(uint8_t mod[SB_QR_MAX_SIZE][SB_QR_MAX_SIZE],
                           uint8_t is_func[SB_QR_MAX_SIZE][SB_QR_MAX_SIZE],
                           int sz, int cx, int cy) {
    for (int dy = -2; dy <= 2; dy++) {
        for (int dx = -2; dx <= 2; dx++) {
            int adx = dx < 0 ? -dx : dx;
            int ady = dy < 0 ? -dy : dy;
            int dist = adx > ady ? adx : ady;
            set_func(mod, is_func, sz, cx + dx, cy + dy, dist != 1);
        }
    }
}

static void draw_format_bits(uint8_t mod[SB_QR_MAX_SIZE][SB_QR_MAX_SIZE],
                             uint8_t is_func[SB_QR_MAX_SIZE][SB_QR_MAX_SIZE],
                             int sz, int mask) {
    /* ECC Level L = 01 (bits 4..3), mask = bits 2..0 */
    int data = (1 << 3) | (mask & 7);
    int rem = data;
    for (int i = 0; i < 10; i++) {
        rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    }
    int bits = ((data << 10) | rem) ^ 0x5412;

    for (int i = 0; i <= 5; i++) set_func(mod, is_func, sz, 8, i, (bits >> i) & 1);
    set_func(mod, is_func, sz, 8, 7, (bits >> 6) & 1);
    set_func(mod, is_func, sz, 8, 8, (bits >> 7) & 1);
    set_func(mod, is_func, sz, 7, 8, (bits >> 8) & 1);
    for (int i = 9; i < 15; i++) set_func(mod, is_func, sz, 14 - i, 8, (bits >> i) & 1);

    for (int i = 0; i < 8; i++) set_func(mod, is_func, sz, sz - 1 - i, 8, (bits >> i) & 1);
    for (int i = 8; i < 15; i++) set_func(mod, is_func, sz, 8, sz - 15 + i, (bits >> i) & 1);
    set_func(mod, is_func, sz, 8, sz - 8, 1); /* Always dark module */
}

static int mask_bit(int mask, int x, int y) {
    switch (mask) {
        case 0: return ((x + y) % 2) == 0;
        case 1: return (y % 2) == 0;
        case 2: return (x % 3) == 0;
        case 3: return ((x + y) % 3) == 0;
        case 4: return (((y / 2) + (x / 3)) % 2) == 0;
        case 5: return (((x * y) % 2) + ((x * y) % 3)) == 0;
        case 6: return ((((x * y) % 2) + ((x * y) % 3)) % 2) == 0;
        default: return ((((x + y) % 2) + ((x * y) % 3)) % 2) == 0;
    }
}

static int score_penalty(const uint8_t mod[SB_QR_MAX_SIZE][SB_QR_MAX_SIZE], int sz) {
    int pen = 0;
    /* Rule 1: runs of 5+ same color in rows & cols */
    for (int y = 0; y < sz; y++) {
        int run = 1;
        for (int x = 1; x < sz; x++) {
            if (mod[y][x] == mod[y][x - 1]) {
                run++;
                if (run == 5) pen += 3;
                else if (run > 5) pen += 1;
            } else run = 1;
        }
    }
    for (int x = 0; x < sz; x++) {
        int run = 1;
        for (int y = 1; y < sz; y++) {
            if (mod[y][x] == mod[y - 1][x]) {
                run++;
                if (run == 5) pen += 3;
                else if (run > 5) pen += 1;
            } else run = 1;
        }
    }
    /* Rule 2: 2x2 solid blocks */
    for (int y = 0; y < sz - 1; y++) {
        for (int x = 0; x < sz - 1; x++) {
            uint8_t c = mod[y][x];
            if (c == mod[y][x + 1] && c == mod[y + 1][x] && c == mod[y + 1][x + 1]) pen += 3;
        }
    }
    /* Rule 4: dark/light balance */
    int dark = 0;
    for (int y = 0; y < sz; y++)
        for (int x = 0; x < sz; x++)
            dark += mod[y][x];
    int total = sz * sz;
    int pct_diff = (dark * 100 / total) - 50;
    if (pct_diff < 0) pct_diff = -pct_diff;
    pen += (pct_diff / 5) * 10;
    return pen;
}

/* Encodes UTF-8 string into out_modules (row-major, 1=dark, 0=light).
   Returns QR matrix dimension (21..41), or 0 on error. */
int sb_qr_encode(const char *text, uint8_t out_modules[SB_QR_MAX_SIZE * SB_QR_MAX_SIZE]) {
    if (!text || !out_modules) return 0;
    int len = (int)strlen(text);
    if (len <= 0 || len > 134) return 0;

    /* Pick smallest version that fits: 4-bit mode (0100) + 8-bit len + 8*len data + 4-bit terminator */
    const QrVerSpec *spec = NULL;
    for (int i = 0; i < 6; i++) {
        if (len + 2 <= kQrSpecs[i].data_bytes) {
            spec = &kQrSpecs[i];
            break;
        }
    }
    if (!spec) return 0;

    /* Pack bit stream (Byte mode 0100, 8-bit count) */
    uint8_t raw[160];
    memset(raw, 0, sizeof(raw));
    int bit_pos = 0;
    #define QR_PUT_BITS(val, nbits) do { \
        for (int _b = (nbits) - 1; _b >= 0; _b--) { \
            if (((val) >> _b) & 1) raw[bit_pos >> 3] |= (uint8_t)(1u << (7 - (bit_pos & 7))); \
            bit_pos++; \
        } \
    } while (0)

    QR_PUT_BITS(0x4, 4);
    QR_PUT_BITS(len, 8);
    for (int i = 0; i < len; i++) {
        QR_PUT_BITS((unsigned char)text[i], 8);
    }
    int cap_bits = spec->data_bytes * 8;
    int term = cap_bits - bit_pos;
    if (term > 4) term = 4;
    if (term > 0) QR_PUT_BITS(0, term);
    while (bit_pos & 7) bit_pos++;
    uint8_t pad = 0xEC;
    while (bit_pos < cap_bits) {
        raw[bit_pos >> 3] = pad;
        bit_pos += 8;
        pad = (pad == 0xEC) ? 0x11 : 0xEC;
    }
    #undef QR_PUT_BITS

    /* Compute Reed-Solomon ECC and interleave blocks */
    uint8_t codewords[200];
    int cw_len = 0;
    int blk_data = spec->data_bytes / spec->blocks;
    uint8_t ecc_blocks[2][32];
    for (int b = 0; b < spec->blocks; b++) {
        rs_compute_ecc(raw + b * blk_data, blk_data, ecc_blocks[b], spec->ecc_bytes);
    }
    for (int i = 0; i < blk_data; i++) {
        for (int b = 0; b < spec->blocks; b++) {
            codewords[cw_len++] = raw[b * blk_data + i];
        }
    }
    for (int i = 0; i < spec->ecc_bytes; i++) {
        for (int b = 0; b < spec->blocks; b++) {
            codewords[cw_len++] = ecc_blocks[b][i];
        }
    }

    int sz = spec->size;
    uint8_t base_mod[SB_QR_MAX_SIZE][SB_QR_MAX_SIZE];
    uint8_t is_func[SB_QR_MAX_SIZE][SB_QR_MAX_SIZE];
    memset(base_mod, 0, sizeof(base_mod));
    memset(is_func, 0, sizeof(is_func));

    /* Timing patterns */
    for (int i = 0; i < sz; i++) {
        set_func(base_mod, is_func, sz, 6, i, (i % 2) == 0);
        set_func(base_mod, is_func, sz, i, 6, (i % 2) == 0);
    }
    /* Finder patterns */
    draw_finder(base_mod, is_func, sz, 3, 3);
    draw_finder(base_mod, is_func, sz, sz - 4, 3);
    draw_finder(base_mod, is_func, sz, 3, sz - 4);
    /* Alignment pattern (Versions 2..6 have one at (align_pos, align_pos)) */
    if (spec->align_pos > 0) {
        draw_alignment(base_mod, is_func, sz, spec->align_pos, spec->align_pos);
    }
    /* Reserve format info modules */
    draw_format_bits(base_mod, is_func, sz, 0);

    /* Place codewords in standard zigzag scan */
    int idx = 0;
    int total_bits = cw_len * 8;
    for (int right = sz - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int vert = 0; vert < sz; vert++) {
            for (int j = 0; j < 2; j++) {
                int x = right - j;
                int upward = ((right + 1) & 2) == 0;
                int y = upward ? (sz - 1 - vert) : vert;
                if (!is_func[y][x] && idx < total_bits) {
                    base_mod[y][x] = (uint8_t)((codewords[idx >> 3] >> (7 - (idx & 7))) & 1);
                    idx++;
                }
            }
        }
    }

    /* Evaluate all 8 masks and pick lowest penalty */
    int best_mask = 0;
    int best_pen = 1 << 30;
    uint8_t cand[SB_QR_MAX_SIZE][SB_QR_MAX_SIZE];
    uint8_t best_mod[SB_QR_MAX_SIZE][SB_QR_MAX_SIZE];
    for (int m = 0; m < 8; m++) {
        memcpy(cand, base_mod, sizeof(cand));
        uint8_t dummy[SB_QR_MAX_SIZE][SB_QR_MAX_SIZE];
        memcpy(dummy, is_func, sizeof(dummy));
        for (int y = 0; y < sz; y++) {
            for (int x = 0; x < sz; x++) {
                if (!is_func[y][x] && mask_bit(m, x, y)) {
                    cand[y][x] ^= 1;
                }
            }
        }
        draw_format_bits(cand, dummy, sz, m);
        int pen = score_penalty(cand, sz);
        if (pen < best_pen) {
            best_pen = pen;
            best_mask = m;
            memcpy(best_mod, cand, sizeof(best_mod));
        }
    }
    (void)best_mask;

    for (int y = 0; y < sz; y++) {
        for (int x = 0; x < sz; x++) {
            out_modules[y * sz + x] = best_mod[y][x];
        }
    }
    return sz;
}
