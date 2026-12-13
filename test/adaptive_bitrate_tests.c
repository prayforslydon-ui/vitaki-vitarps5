// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

// Native tests for the adaptive start bitrate (vita/src/adaptive_bitrate.c, VitaRPS5-opt).
//
//   cc -std=c99 -Wall -Wextra -I vita/include \
//      test/adaptive_bitrate_tests.c vita/src/adaptive_bitrate.c -o /tmp/adaptive_bitrate_tests && \
//      /tmp/adaptive_bitrate_tests

#include <assert.h>
#include <stdio.h>

#include "adaptive_bitrate.h"

#define SEC (1000ull * 1000ull)

/* No history: the Latency Mode value goes out unchanged. */
static void test_no_ceiling_passes_through(void) {
  adaptive_bitrate_reset();
  assert(adaptive_bitrate_apply(6000, 30) == 6000);
  assert(adaptive_bitrate_ceiling_kbps() == 0);
}

/* A lossy session (3 % of 30 fps over 60 s) lowers the next start to 75 %. */
static void test_lossy_session_lowers(void) {
  adaptive_bitrate_reset();
  adaptive_bitrate_apply(6000, 30);
  assert(adaptive_bitrate_on_session_end(54, 60 * SEC, false) == ADAPTIVE_BITRATE_LOWERED);
  assert(adaptive_bitrate_ceiling_kbps() == 4500);
  assert(adaptive_bitrate_apply(6000, 30) == 4500);
}

/* A transport death lowers even when the session was short. */
static void test_transport_death_lowers(void) {
  adaptive_bitrate_reset();
  adaptive_bitrate_apply(3500, 30);
  assert(adaptive_bitrate_on_session_end(0, 2 * SEC, true) == ADAPTIVE_BITRATE_LOWERED);
  assert(adaptive_bitrate_ceiling_kbps() == 2600);
}

/* Too short to judge, no transport death: nothing changes. */
static void test_short_session_kept(void) {
  adaptive_bitrate_reset();
  adaptive_bitrate_apply(6000, 30);
  assert(adaptive_bitrate_on_session_end(100, 5 * SEC, false) == ADAPTIVE_BITRATE_KEEP);
  assert(adaptive_bitrate_ceiling_kbps() == 0);
}

/* Never below the floor. */
static void test_floor(void) {
  adaptive_bitrate_reset();
  adaptive_bitrate_apply(1500, 30);
  assert(adaptive_bitrate_on_session_end(0, 1 * SEC, true) == ADAPTIVE_BITRATE_KEEP);
  assert(adaptive_bitrate_ceiling_kbps() == 0);
  adaptive_bitrate_apply(2000, 30);
  assert(adaptive_bitrate_on_session_end(0, 1 * SEC, true) == ADAPTIVE_BITRATE_LOWERED);
  assert(adaptive_bitrate_ceiling_kbps() == ADAPTIVE_BITRATE_FLOOR_KBPS);
}

/* Long clean sessions climb back and finally clear the ceiling. */
static void test_clean_sessions_raise_then_clear(void) {
  adaptive_bitrate_reset();
  adaptive_bitrate_apply(6000, 30);
  adaptive_bitrate_on_session_end(0, 1 * SEC, true); /* 4500 */
  adaptive_bitrate_apply(6000, 30);
  assert(adaptive_bitrate_on_session_end(0, 180 * SEC, false) == ADAPTIVE_BITRATE_RAISED);
  assert(adaptive_bitrate_ceiling_kbps() == 5600);
  adaptive_bitrate_apply(6000, 30);
  assert(adaptive_bitrate_on_session_end(0, 180 * SEC, false) == ADAPTIVE_BITRATE_CLEARED);
  assert(adaptive_bitrate_ceiling_kbps() == 0);
  assert(adaptive_bitrate_apply(6000, 30) == 6000);
}

/* A clean but short session does not raise. */
static void test_clean_short_does_not_raise(void) {
  adaptive_bitrate_reset();
  adaptive_bitrate_apply(6000, 30);
  adaptive_bitrate_on_session_end(0, 1 * SEC, true);
  adaptive_bitrate_apply(6000, 30);
  assert(adaptive_bitrate_on_session_end(0, 60 * SEC, false) == ADAPTIVE_BITRATE_KEEP);
  assert(adaptive_bitrate_ceiling_kbps() == 4500);
}

/* The ceiling never raises a lower user choice. */
static void test_ceiling_never_raises(void) {
  adaptive_bitrate_reset();
  adaptive_bitrate_apply(6000, 30);
  adaptive_bitrate_on_session_end(0, 1 * SEC, true); /* 4500 */
  assert(adaptive_bitrate_apply(2500, 30) == 2500);
}

int main(void) {
  test_no_ceiling_passes_through();
  test_lossy_session_lowers();
  test_transport_death_lowers();
  test_short_session_kept();
  test_floor();
  test_clean_sessions_raise_then_clear();
  test_clean_short_does_not_raise();
  test_ceiling_never_raises();
  printf("adaptive_bitrate_tests: all passed\n");
  return 0;
}
