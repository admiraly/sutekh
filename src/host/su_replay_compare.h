/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#ifndef SU_REPLAY_COMPARE_H
#define SU_REPLAY_COMPARE_H

#include "sutekh/replay.h"

typedef struct SuReplayComparison {
    uint64_t first_difference;
    uint64_t comparable_checkpoints;
    int different;
} SuReplayComparison;

/* Tool-only API. Compares recorded state hashes at shared ticks, without running a simulation. */
uint32_t su_replay_compare_checkpoints(const SuReplay *left, const SuReplay *right, SuReplayComparison *out);

#endif
