// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "adaptive_bitrate.h"

static uint32_t s_ceiling_kbps = 0;   /* 0 = no ceiling */
static uint32_t s_last_used_kbps = 0; /* what the last session actually asked for */
static uint32_t s_last_requested_kbps = 0;
static uint32_t s_last_fps = 30;

static uint32_t round_down_100(uint32_t kbps) {
  return (kbps / 100u) * 100u;
}

void adaptive_bitrate_reset(void) {
  s_ceiling_kbps = 0;
  s_last_used_kbps = 0;
  s_last_requested_kbps = 0;
  s_last_fps = 30;
}

uint32_t adaptive_bitrate_apply(uint32_t requested_kbps, uint32_t fps) {
  uint32_t used = requested_kbps;
  if (s_ceiling_kbps && s_ceiling_kbps < used)
    used = s_ceiling_kbps;
  s_last_requested_kbps = requested_kbps;
  s_last_used_kbps = used;
  s_last_fps = fps ? fps : 30;
  return used;
}

uint32_t adaptive_bitrate_ceiling_kbps(void) {
  return s_ceiling_kbps;
}

AdaptiveBitrateDecision adaptive_bitrate_on_session_end(uint32_t frames_lost, uint64_t duration_us,
                                                        bool transport_death) {
  if (!s_last_used_kbps)
    return ADAPTIVE_BITRATE_KEEP;
  if (!transport_death && duration_us < ADAPTIVE_BITRATE_MIN_JUDGE_US)
    return ADAPTIVE_BITRATE_KEEP;

  uint64_t expected_frames = (duration_us / 1000ull) * (uint64_t)s_last_fps / 1000ull;
  if (expected_frames == 0)
    expected_frames = 1;
  uint64_t loss_permille = ((uint64_t)frames_lost * 1000ull) / expected_frames;

  if (transport_death || loss_permille >= ADAPTIVE_BITRATE_LOWER_PERMILLE) {
    uint32_t lowered = round_down_100((s_last_used_kbps * 3u) / 4u);
    if (lowered < ADAPTIVE_BITRATE_FLOOR_KBPS)
      lowered = ADAPTIVE_BITRATE_FLOOR_KBPS;
    if (lowered >= s_last_used_kbps)
      return ADAPTIVE_BITRATE_KEEP; /* already at the floor */
    s_ceiling_kbps = lowered;
    return ADAPTIVE_BITRATE_LOWERED;
  }

  if (s_ceiling_kbps && loss_permille <= ADAPTIVE_BITRATE_RAISE_PERMILLE &&
      duration_us >= ADAPTIVE_BITRATE_MIN_RAISE_US) {
    uint32_t raised = round_down_100(s_ceiling_kbps + s_ceiling_kbps / 4u);
    if (raised >= s_last_requested_kbps) {
      s_ceiling_kbps = 0;
      return ADAPTIVE_BITRATE_CLEARED;
    }
    s_ceiling_kbps = raised;
    return ADAPTIVE_BITRATE_RAISED;
  }

  return ADAPTIVE_BITRATE_KEEP;
}
