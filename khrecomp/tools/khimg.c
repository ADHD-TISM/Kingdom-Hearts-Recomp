/* Unpack every file of Kingdom Hearts' hidden index: khimg <image.iso> <outdir> [code]
 * "code" keeps only files with MIPS functions (jr ra). Names are the index hashes: <outdir>/<hash>.bin */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef unsigned char u8; typedef unsigned u32;
static u8 *unpack(const u8 *b, long len, long *out) {   /* written backwards: key, 24-bit size, then data */
    long i = len - 1; if (len < 4) return NULL;
    u8 key = b[i]; long n = b[i-1] | b[i-2] << 8 | b[i-3] << 16, p = n - 1; i -= 4;
    u8 *o = calloc(n + 1, 1);
    while (p >= 0 && i >= 0) {
        u8 c = b[i--];
        if (c == key && i >= 0) {
            int k = b[i--];
            if (k && i >= 0) { for (int l = b[i--] + 3; l && p >= 0; l--, p--) o[p] = p + k < n ? o[p + k] : 0; continue; }
        }
        o[p--] = c;
    }
    *out = n; return o;
}
int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: khimg image outdir [code]\n"); return 2; }
    FILE *f = fopen(argv[1], "rb"); if (!f) { perror(argv[1]); return 1; }
    static u32 idx[57344 / 4];
    _fseeki64(f, 2380LL * 2048, SEEK_SET); if (fread(idx, 1, sizeof idx, f) != sizeof idx) return 1;
    for (int e = 0; e < 57344 / 16; e++) {
        u32 *x = idx + e * 4; if (!x[3] || x[3] > 100000000) continue;   /* the image itself */
        u8 *b = malloc(x[3]); long n = x[3];
        _fseeki64(f, (x[2] + 278LL) * 2048, SEEK_SET); if (fread(b, 1, n, f) != (size_t)n) { printf("short %08x\n", x[0]); free(b); continue; }
        u8 *o = b; if (x[1] & 1) { o = unpack(b, n, &n); if (!o) o = b, n = x[3]; }
        int jr = 0; for (long i = 0; i + 4 <= n; i += 4) jr += !memcmp(o + i, "\x08\x00\xe0\x03", 4);
        if (argc < 4 || jr) {
            char p[600]; snprintf(p, sizeof p, "%s/%08x.bin", argv[2], x[0]);
            FILE *g = fopen(p, "wb"); if (g) { fwrite(o, 1, n, g); fclose(g); }
            if (jr) printf("%08x flag %u lsn %u packed %u size %ld jr %d\n", x[0], x[1], x[2], x[3], n, jr);
        }
        if (o != b) free(o);
        free(b);
    }
    return 0;
}
