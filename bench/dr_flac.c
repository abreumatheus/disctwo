/* Third-party: dr_flac by David Reid (https://github.com/mackron/dr_libs), public domain (Unlicense) or MIT-0.
 * Only the benchmark's baseline; the player does not need it. */
#include "rt.h"
#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
#define DR_FLAC_NO_SIMD
#define DR_FLAC_NO_CRC        /* the CD drive's own error correction already covers this */
#define DRFLAC_ASSERT(x)
#include "dr_flac.h"
