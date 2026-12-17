Private streaming decoder derived from libdeflate v1.25 (MIT, see COPYING).
Source https://github.com/ebiggers/libdeflate/releases/tag/v1.25

Only the raw inflate kernel and supporting headers are included. Lumen replaces
the public entry points with stream.h and adds sliding input/output windows in
decompress_template.h. The caller handles the zlib header and checksums.
