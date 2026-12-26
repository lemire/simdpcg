#ifndef SIMDXORSHIFT128PLUS_H
#define SIMDXORSHIFT128PLUS_H

#include <stdint.h> // life is short, please use a C99-compliant compiler

#if defined(_MSC_VER)
/* Microsoft C/C++-compatible compiler */
#include <intrin.h>
#elif defined(__GNUC__) && (defined(__x86_64__) || defined(__i386__))
/* GCC-compatible compiler, targeting x86/x86-64 */
#include <x86intrin.h>
#elif defined(__GNUC__) && defined(__ARM_NEON__)
/* GCC-compatible compiler, targeting ARM with NEON */
#include <arm_neon.h>
#elif defined(__GNUC__) && defined(__IWMMXT__)
/* GCC-compatible compiler, targeting ARM with WMMX */
#include <mmintrin.h>
#elif (defined(__GNUC__) || defined(__xlC__)) &&                               \
    (defined(__VEC__) || defined(__ALTIVEC__))
/* XLC or GCC-compatible compiler, targeting PowerPC with VMX/VSX */
#include <altivec.h>
#elif defined(__GNUC__) && defined(__SPE__)
/* GCC-compatible compiler, targeting PowerPC with SPE */
#include <spe.h>
#endif

#ifdef __AVX2__
#define AVX2PCG
typedef struct avx2_pcg_state_setseq_64 {
  __m256i state[2]; // RNG state.  All values are possible.
  __m256i inc[2];   // Controls which RNG sequence (stream) is selected. Must
                    // *always* be odd.
  __m256i
      pcg32_mult_l; // set to _mm256_set1_epi64x(UINT64_C(0x5851f42d4c957f2dULL)
                    // & 0xffffffffu);
  __m256i
      pcg32_mult_h; // set to _mm256_set1_epi64x(UINT64_C(0x5851f42d4c957f2dULL)
                    // >> 32);

} avx2_pcg32_random_t;

static inline void avx2_pcg32_initialize(avx2_pcg32_random_t *rng,
                                         uint64_t state, uint64_t inc) {
  const uint64_t multiplier = 0x5851f42d4c957f2d;
  uint64_t inc_sum = 0;
  uint64_t multiplier_prod = 1;
  for (int i = 0; i < 8; i++) {
    ((uint64_t *)&rng->state)[i] = state;
    state = state * multiplier + inc;
    inc_sum = inc_sum * multiplier + inc;
    multiplier_prod *= multiplier;
  }
  rng->inc[0] = _mm256_set1_epi64x(
      inc_sum); // TODO: shall we drop the second `inc` attribute?
  rng->inc[1] = _mm256_set1_epi64x(inc_sum);
  rng->pcg32_mult_l = _mm256_set1_epi64x(multiplier_prod & 0xffffffff);
  rng->pcg32_mult_h = _mm256_set1_epi64x(multiplier_prod >> 32);
}

// credit Wenzel Jakob
// https://github.com/wjakob/pcg32/blob/master/pcg32_8.h
static inline __m256i avx2_pcg32_random_r(avx2_pcg32_random_t *rng) {
  __m256i s0 = rng->state[0], s1 = rng->state[1];

  /* Improve high bits using xorshift step */
  __m256i s0s = _mm256_srli_epi64(s0, 18);
  __m256i s1s = _mm256_srli_epi64(s1, 18);

  __m256i s0x = _mm256_xor_si256(s0s, s0);
  __m256i s1x = _mm256_xor_si256(s1s, s1);

  __m256i s0xs = _mm256_srli_epi64(s0x, 27);
  __m256i s1xs = _mm256_srli_epi64(s1x, 27);

  /* Use high bits to choose a bit-level rotation */
  __m256i rot0 = _mm256_srli_epi64(s0, 59);
  __m256i rot1 = _mm256_srli_epi64(s1, 59);

  /* Advance 64-bit LCG state */
#if defined(__AVX512DQ__) && defined(__AVX512VL__)
  __m256i mult = _mm256_blend_epi32(
      rng->pcg32_mult_l, _mm256_slli_epi64(rng->pcg32_mult_h, 32), 0xAA);
  __m256i s0n = _mm256_mullo_epi64(s0, mult);
  __m256i s1n = _mm256_mullo_epi64(s1, mult);
#else
  /* 64-bit multiplication using 32-bit partial products; _mm256_mul_epu32
   * ignores the upper 32 bits of each 64-bit lane so no low-word mask is needed. */
  __m256i s0_h = _mm256_srli_epi64(s0, 32);
  __m256i s1_h = _mm256_srli_epi64(s1, 32);

  __m256i m0_hl = _mm256_mul_epu32(s0_h, rng->pcg32_mult_l);
  __m256i m1_hl = _mm256_mul_epu32(s1_h, rng->pcg32_mult_l);
  __m256i m0_lh = _mm256_mul_epu32(s0, rng->pcg32_mult_h);
  __m256i m1_lh = _mm256_mul_epu32(s1, rng->pcg32_mult_h);
  __m256i m0_ll = _mm256_mul_epu32(s0, rng->pcg32_mult_l);
  __m256i m1_ll = _mm256_mul_epu32(s1, rng->pcg32_mult_l);

  __m256i m0hs = _mm256_slli_epi64(_mm256_add_epi64(m0_hl, m0_lh), 32);
  __m256i m1hs = _mm256_slli_epi64(_mm256_add_epi64(m1_hl, m1_lh), 32);

  __m256i s0n = _mm256_add_epi64(m0hs, m0_ll);
  __m256i s1n = _mm256_add_epi64(m1hs, m1_ll);
#endif

  rng->state[0] = _mm256_add_epi64(s0n, rng->inc[0]);
  rng->state[1] = _mm256_add_epi64(s1n, rng->inc[1]);

#if defined(__AVX512VL__)
  /* Rotate even 32-bit lanes first, then pack the 8 results in one shuffle+permute. */
  __m256i r0 = _mm256_rorv_epi32(s0xs, rot0);
  __m256i r1 = _mm256_rorv_epi32(s1xs, rot1);
  __m256i packed = _mm256_castps_si256(
      _mm256_shuffle_ps(_mm256_castsi256_ps(r0), _mm256_castsi256_ps(r1), 0x88));
  return _mm256_permute4x64_epi64(packed, 0xD8);
#else
  /* Pack even 32-bit lanes of s0xs/s1xs and rot0/rot1 without cross-lane vpermd. */
  __m256i xors = _mm256_permute4x64_epi64(
      _mm256_castps_si256(_mm256_shuffle_ps(_mm256_castsi256_ps(s0xs),
                                            _mm256_castsi256_ps(s1xs), 0x88)),
      0xD8);
  __m256i rot = _mm256_permute4x64_epi64(
      _mm256_castps_si256(_mm256_shuffle_ps(_mm256_castsi256_ps(rot0),
                                            _mm256_castsi256_ps(rot1), 0x88)),
      0xD8);
  const __m256i const32 = _mm256_set1_epi32(32);

  /* Finally, rotate and return the result */
  return _mm256_or_si256(_mm256_srlv_epi32(xors, rot),
                         _mm256_sllv_epi32(xors, _mm256_sub_epi32(const32, rot)));
#endif
}

typedef struct avx256_pcg_state_setseq_64 { // Internals are *Private*.
  __m256i state; // (8x64bits) RNG state.  All values are possible.
  __m256i inc;   // (8x64bits)Controls which RNG sequences (stream) is
                 // selected. Must *always* be odd. You probably want
                 // distinct sequences
  __m256i
      pcg32_mult_l; // set to _mm256_set1_epi64x(UINT64_C(0x5851f42d4c957f2d) &
                    // 0xffffffff)
  __m256i
      pcg32_mult_h; // set to _mm256_set1_epi64x(UINT64_C(0x5851f42d4c957f2d) >>
                    // 32)

} avx256_pcg32_random_t;

static inline void avx256_pcg32_initialize(avx256_pcg32_random_t *rng,
                                           uint64_t state, uint64_t inc) {
  const uint64_t multiplier = 0x5851f42d4c957f2d;
  uint64_t inc_sum = 0;
  uint64_t multiplier_prod = 1;
  for (int i = 0; i < 4; i++) {
    ((uint64_t *)&rng->state)[i] = state;
    state = state * multiplier + inc;
    inc_sum = inc_sum * multiplier + inc;
    multiplier_prod *= multiplier;
  }
  rng->inc = _mm256_set1_epi64x(inc_sum);
  rng->pcg32_mult_l = _mm256_set1_epi64x(multiplier_prod & 0xffffffff);
  rng->pcg32_mult_h = _mm256_set1_epi64x(multiplier_prod >> 32);
}

static inline __m256i hacked_mm256_rorv_epi32(__m256i x, __m256i r) {
#if defined(__AVX512VL__)
  return _mm256_rorv_epi32(x, r);
#else
  return _mm256_or_si256(
      _mm256_sllv_epi32(x, _mm256_sub_epi32(_mm256_set1_epi32(32), r)),
      _mm256_srlv_epi32(x, r));
#endif
}

static inline __m256i hacked_mm256_mullo_epi64(__m256i x, __m256i ml,
                                               __m256i mh) {
#if defined(__AVX512DQ__) && defined(__AVX512VL__)
  __m256i mult = _mm256_blend_epi32(ml, _mm256_slli_epi64(mh, 32), 0xAA);
  return _mm256_mullo_epi64(x, mult);
#else
  __m256i xh = _mm256_srli_epi64(x, 32);
  __m256i hl = _mm256_mul_epu32(xh, ml);
  __m256i lh = _mm256_mul_epu32(x, mh);
  __m256i ll = _mm256_mul_epu32(x, ml);
  return _mm256_add_epi64(ll, _mm256_slli_epi64(_mm256_add_epi64(hl, lh), 32));
#endif
}

static inline __m128i avx256_pcg32_random_r(avx256_pcg32_random_t *rng) {
  __m256i oldstate = rng->state;
  rng->state =
      _mm256_add_epi64(hacked_mm256_mullo_epi64(rng->state, rng->pcg32_mult_l,
                                                rng->pcg32_mult_h),
                       rng->inc);
  __m256i xorshifted = _mm256_srli_epi64(
      _mm256_xor_si256(_mm256_srli_epi64(oldstate, 18), oldstate), 27);
  __m256i rot = _mm256_srli_epi64(oldstate, 59);
  __m256i rotated = hacked_mm256_rorv_epi32(xorshifted, rot);
  return _mm256_castsi256_si128(_mm256_permutevar8x32_epi32(
      rotated, _mm256_set_epi32(7, 7, 7, 7, 6, 4, 2, 0)));
}
#endif

#if defined(__AVX512F__) && defined(__AVX512DQ__)
#define AVX512PCG
typedef struct avx512_pcg_state_setseq_64 { // Internals are *Private*.
  __m512i state;      // (8x64bits) RNG state.  All values are possible.
  __m512i inc;        // (8x64bits)Controls which RNG sequences (stream) is
                      // selected. Must *always* be odd. You probably want
                      // distinct sequences
  __m512i multiplier; // set to _mm512_set1_epi64(0x5851f42d4c957f2d);
} avx512_pcg32_random_t;

static inline void avx512_pcg32_initialize(avx512_pcg32_random_t *rng,
                                           uint64_t state, uint64_t inc) {
  const uint64_t multiplier = 0x5851f42d4c957f2d;
  uint64_t inc_sum = 0;
  uint64_t multiplier_prod = 1;
  for (int i = 0; i < 8; i++) {
    ((uint64_t *)&rng->state)[i] = state;
    state = state * multiplier + inc;
    inc_sum = inc_sum * multiplier + inc;
    multiplier_prod *= multiplier;
  }
  rng->inc = _mm512_set1_epi64(inc_sum);
  rng->multiplier = _mm512_set1_epi64(multiplier_prod);
}

static inline __m256i avx512_pcg32_random_r(avx512_pcg32_random_t *rng) {
  __m512i oldstate = rng->state;
  rng->state = _mm512_add_epi64(_mm512_mullo_epi64(rng->multiplier, rng->state),
                                rng->inc);
  __m512i xorshifted = _mm512_srli_epi64(
      _mm512_xor_epi64(_mm512_srli_epi64(oldstate, 18), oldstate), 27);
  __m512i rot = _mm512_srli_epi64(oldstate, 59);
  return _mm512_cvtepi64_epi32(_mm512_rorv_epi32(xorshifted, rot));
}

typedef struct avx512bis_pcg_state_setseq_64 { // Internals are *Private*.
  __m512i state[2];   // (8x64bits) RNG state.  All values are possible.
  __m512i inc[2];     // (8x64bits)Controls which RNG sequences (stream) is
                      // selected. Must *always* be odd. You probably want
                      // distinct sequences
  __m512i multiplier; // set to _mm512_set1_epi64(0x5851f42d4c957f2d);
  __m512i pack_idx;   // set to 30 28 26 24 22 20 18 16 (high from xs1/rot1)
                      //        14 12 10  8  6  4  2  0 (low from xs0/rot0)
} avx512bis_pcg32_random_t;

static inline void avx512bis_pcg32_initialize(avx512bis_pcg32_random_t *rng,
                                              uint64_t state, uint64_t inc) {
  const uint64_t multiplier = 0x5851f42d4c957f2d;
  uint64_t inc_sum = 0;
  uint64_t multiplier_prod = 1;
  for (int i = 0; i < 16; i++) {
    ((uint64_t *)&rng->state)[i] = state;
    state = state * multiplier + inc;
    inc_sum = inc_sum * multiplier + inc;
    multiplier_prod *= multiplier;
  }
  rng->inc[0] = _mm512_set1_epi64(
      inc_sum); // TODO: shall we drop the second `inc` attribute?
  rng->inc[1] = _mm512_set1_epi64(inc_sum);
  rng->multiplier = _mm512_set1_epi64(multiplier_prod);
  rng->pack_idx = _mm512_set_epi32(30, 28, 26, 24, 22, 20, 18, 16, 14, 12, 10,
                                   8, 6, 4, 2, 0);
}

static inline __m512i avx512bis_pcg32_random_r(avx512bis_pcg32_random_t *rng) {
  __m512i oldstate0 = rng->state[0];
  __m512i oldstate1 = rng->state[1];

  rng->state[0] = _mm512_add_epi64(
      _mm512_mullo_epi64(rng->multiplier, rng->state[0]), rng->inc[0]);
  rng->state[1] = _mm512_add_epi64(
      _mm512_mullo_epi64(rng->multiplier, rng->state[1]), rng->inc[1]);

  __m512i xs0 = _mm512_srli_epi64(
      _mm512_xor_epi64(_mm512_srli_epi64(oldstate0, 18), oldstate0), 27);
  __m512i rot0 = _mm512_srli_epi64(oldstate0, 59);
  __m512i xs1 = _mm512_srli_epi64(
      _mm512_xor_epi64(_mm512_srli_epi64(oldstate1, 18), oldstate1), 27);
  __m512i rot1 = _mm512_srli_epi64(oldstate1, 59);
  __m512i r0 = _mm512_rorv_epi32(xs0, rot0);
  __m512i r1 = _mm512_rorv_epi32(xs1, rot1);
  return _mm512_permutex2var_epi32(r0, rng->pack_idx, r1);
}
#endif

#endif
