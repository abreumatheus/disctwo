/* Output hashes of the default clips: GMP3 checked against ffmpeg (tests/mp3.sh), FLAC bit-exact against clip.wav.
 * They make a wrong GTE result on the real console visible. Update EXPECT_GMP3 when a change alters rounding. */
#ifdef OWN_CLIPS
#define EXPECT_GMP3 0
#define EXPECT_FLAC 0
#define EXPECT_OUT 0
#else
#define EXPECT_GMP3 0x171fbc47
#define EXPECT_FLAC 0x196f83ad
#define EXPECT_OUT 0x73a70ed6
#endif
