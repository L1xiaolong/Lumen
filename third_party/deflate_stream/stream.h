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
#ifdef __cplusplus
}
#endif
