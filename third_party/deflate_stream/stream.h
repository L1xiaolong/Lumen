#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

// read fills up to capacity bytes. A short read signals end of input.
// write returns zero on failure. trailing receives the four-byte zlib checksum.
#define LUMEN_INFLATE_WINDOW (1024u * 1024u)
struct lumen_stream {
    void *context;
    size_t (*read)(void *, unsigned char *, size_t);
    // Transfer the current window to the consumer and return the next one.
    unsigned char *(*write)(void *, size_t);
    unsigned char *output;
    unsigned char trailing[4];
};
int lumen_inflate(struct lumen_stream *stream);

// Decode whole blocks up to the first boundary at or beyond stop_bit.
// The caller supplies history_size bytes of history at the start of output.
// On failure end_bit records the last complete block, for sizing retries.
struct lumen_range {
    unsigned start_bit;
    size_t history_size, stop_bit;
    size_t end_bit, written;
    int final_block;
};
int lumen_inflate_range(struct lumen_range *range, const unsigned char *input,
                        size_t size, unsigned char *output, size_t capacity);
#ifdef __cplusplus
}
#endif
