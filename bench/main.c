/* PS1 decode benchmark: how much of the 33.8688 MHz CPU does each decoder need? */
#include "rt.h"
#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
#define DR_FLAC_NO_SIMD
#include "dr_flac.h"
#include "gmp3.h"
#include "gflac.h"
#include "out.h"
#include "expected.h"

#define CPU_HZ 33868800u
extern const u8 clip_mp3[], clip_mp3_end[], clip_flac[], clip_flac_end[];

static s16 pcm[4608 * 2] __attribute__((aligned(4)));
static u32 busy, peak, hash, frames, rate;
#ifdef DUMP
static s16 *dump_at;
#endif

static void begin(void) { heap_reset(); busy = peak = frames = 0; hash = 5381; rate = 44100;
#ifdef DUMP
  dump_at = (s16 *)0x80120000;
#endif
}
/* n = stereo sample pairs just decoded, t = cycles they took. Hashing is outside the timed part. */
static void account(u32 n, u32 t) {
  u32 i, *w = (u32 *)pcm, h = hash;
  for (i = 0; i < n; i++) h = (h << 5) + h + w[i];
  hash = h; busy += t; frames += n;
#ifdef DUMP
  for (i = 0; i < n; i++, dump_at += 2) if ((u32)dump_at < 0x801f0000) *(u32 *)dump_at = w[i];
#endif
  if (n && t / n > peak) peak = t / n;
}
static void report(const char *name, int err, u32 want) {
  u32 per = frames ? busy / frames : 0;            /* cycles per stereo sample */
  u32 load = per * (rate / 100) / (CPU_HZ / 100000), worst = peak * (rate / 100) / (CPU_HZ / 100000);
  print("%s\n", name);
  if (err || !frames) { print("  FAILED, code %d after %u samples\n\n", err, frames); return; }
  print("  CPU load %5f%%   worst frame %5f%%\n", load, worst);
  print("  %5f MHz of 33.9  -> %s\n", per * (rate / 100) / 1000, load < 850 ? "REAL TIME" : load < 1000 ? "BARELY" : "TOO SLOW");
  print("  output %x %s\n\n", hash, !want ? "(no reference)" : hash == want ? "OK" : "** WRONG **");
}

static void bench_flac(void) {
  begin();
  drflac *f = drflac_open_memory(clip_flac, clip_flac_end - clip_flac, 0);
  if (!f || f->channels != 2) { report("FLAC (dr_flac, C)", -1, 0); return; }
  rate = f->sampleRate;
  for (;;) {
    u32 t = cycles(), n = (u32)drflac_read_pcm_frames_s16(f, 4096, pcm);
    t = cycles() - t;
    if (!n) break;
    account(n, t);
  }
  report("FLAC (dr_flac, C)", 0, EXPECT_FLAC);
}

static void bench_gflac(void) {
  begin();
  gflac f; const u8 *p = clip_flac; int left = clip_flac_end - clip_flac, n = gflac_open(&f, p, left);
  for (; n > 0;) {
    if (!frames) p += n, left -= n;
    rate = f.rate;
    u32 t = cycles(); int used; n = gflac_frame(&f, p, left, pcm, &used); t = cycles() - t;
    p += used; left -= used;
    if (n > 0) account(n, t);
  }
  report("FLAC (GTE + assembly)", n, EXPECT_FLAC);
#ifdef DUMP
  print("samples predicted in C %u\n", f.slow);
#endif
}

static void bench_gmp3(void) {
  begin();
  gmp3 *d = rt_malloc(sizeof *d); int err = 0; gmp3_init(d);
  const u8 *p = clip_mp3; int left = clip_mp3_end - clip_mp3;
  while (left > 4) {
    u32 t = cycles(); int used, e = gmp3_frame(d, p, left, pcm, &used); t = cycles() - t;
    if (e == GMP3_END) break;
    p += used; left -= used;
    if (e == GMP3_SKIP) continue;
    if (e) err = e;
    if (!used) break;
    if (e) continue;                         /* damaged frame: drop it and go on */
    rate = d->rate; account(d->samples, t);
  }
  report("MP3 (GTE + assembly)", err, EXPECT_GMP3);
#ifdef DUMP
  print("retries %u clamps %u\n", d->retries, d->clamps);
#endif
}

static u32 staging[8 * OUT_PLANE / 4];
static void bench_out(void) {          /* the player's last step, on the FLAC clip's first block */
  begin();
  gflac f; int used, i, n = gflac_open(&f, clip_flac, clip_flac_end - clip_flac); u32 h = 5381, t, sum = 0; const u32 *p = (u32 *)pcm + 3;
  gflac_frame(&f, clip_flac + n, clip_flac_end - clip_flac - n, pcm, &used);
  for (n = 0; n < 4; n++, p += OUT_UNIT) { t = cycles(); out_convert(p, staging + n * 36); t = cycles() - t; sum += t; if (t / OUT_UNIT > peak) peak = t / OUT_UNIT; }
  for (i = 0; i < 8 * OUT_PLANE / 4; i++) h = (h << 5) + h + staging[i];
  busy = sum; frames = 4 * OUT_UNIT; hash = h; report("Sound output (GTE + assembly)", 0, EXPECT_OUT);
#ifdef DUMP
  for (i = 0; i < 4 * OUT_UNIT + 6; i++, dump_at += 2) *(u32 *)dump_at = ((u32 *)pcm)[i];
  for (i = 0; i < 8 * OUT_PLANE / 4; i++, dump_at += 2) *(u32 *)dump_at = staging[i];
#endif
}

int main(void) {
  rt_init(); cycles();
  print("PS1 DECODE BENCHMARK\n");
  print("mp3 %u KB, flac %u KB\n\n", (clip_mp3_end - clip_mp3) >> 10, (clip_flac_end - clip_flac) >> 10);
#ifndef ONLY
#define ONLY 15
#endif
  if (ONLY & 1) bench_gmp3();
  if (ONLY & 8) bench_gflac();
  if (ONLY & 2) bench_out();
  if (ONLY & 4) bench_flac();
  print("done\n");
  if (!IN_SIM()) for (;;) ;
#ifdef DUMP
  { register u32 v1 __asm__("$3") = (u32)dump_at - 0x80120000; __asm__ volatile("" : "+r"(v1)); return 0x80120000; }
#endif
  return 0;
}
