// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once

/*
 * Adaptive start bitrate (VitaRPS5-opt).
 *
 * The PS5 does not renegotiate the bitrate during a session, so the start value is final. On a
 * crowded 2.4 GHz network (the only band the Vita has) the Latency Mode value can be more than the
 * link carries, and every session then loses frames from start to end. This module keeps a
 * ceiling for the start bitrate, learned from how the previous sessions of this app run went:
 *
 *   - a session that lost too many frames, or died of a transport failure, lowers the ceiling one
 *     step (x0.75, never below ADAPTIVE_BITRATE_FLOOR_KBPS);
 *   - a long, clean session raises it one step (x1.25); once it reaches the Latency Mode value the
 *     ceiling is removed and the user's own choice applies again.
 *
 * The ceiling never raises a bitrate above what the Latency Mode asks for. It lives in memory for
 * the app run. Pure logic, no Vita calls, so it builds and tests on the host.
 */

#include <stdbool.h>
#include <stdint.h>

#define ADAPTIVE_BITRATE_FLOOR_KBPS 1500u
/* A session shorter than this says too little about the link, unless it died of transport. */
#define ADAPTIVE_BITRATE_MIN_JUDGE_US (20ull * 1000 * 1000)
/* A raise needs a clean session at least this long. */
#define ADAPTIVE_BITRATE_MIN_RAISE_US (120ull * 1000 * 1000)
/* Lost frames per thousand expected frames. */
#define ADAPTIVE_BITRATE_LOWER_PERMILLE 20u /* 2 %: lower the ceiling */
#define ADAPTIVE_BITRATE_RAISE_PERMILLE 3u  /* 0.3 %: clean enough to raise */

typedef enum {
  ADAPTIVE_BITRATE_KEEP = 0,
  ADAPTIVE_BITRATE_LOWERED,
  ADAPTIVE_BITRATE_RAISED,
  ADAPTIVE_BITRATE_CLEARED,
} AdaptiveBitrateDecision;

/** Forget any learned ceiling (setting turned off, or tests). */
void adaptive_bitrate_reset(void);

/**
 * adaptive_bitrate_apply() - The start bitrate to request: @requested_kbps (Latency Mode, after
 * the PSN cap) limited by the learned ceiling. Remembers @requested_kbps and @fps for the
 * judgement at session end.
 */
uint32_t adaptive_bitrate_apply(uint32_t requested_kbps, uint32_t fps);

/** The current ceiling in kbps, 0 when there is none. */
uint32_t adaptive_bitrate_ceiling_kbps(void);

/**
 * adaptive_bitrate_on_session_end() - Judge one finished session that showed video.
 * @frames_lost: frames lost over the session.
 * @duration_us: time from the first video frame to the end.
 * @transport_death: the session ended because the transport failed.
 * Return: what was decided; the new ceiling is adaptive_bitrate_ceiling_kbps().
 */
AdaptiveBitrateDecision adaptive_bitrate_on_session_end(uint32_t frames_lost, uint64_t duration_us,
                                                        bool transport_death);
