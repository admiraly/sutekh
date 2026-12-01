/* SPDX-FileCopyrightText: 2026 admiraly
 * SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#ifndef SUTEKH_NAV2D_H
#define SUTEKH_NAV2D_H

#include "sutekh/host.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SU_NAV2D_SIDE 256u
#define SU_NAV2D_UNREACHABLE UINT32_MAX

enum {
    SU_NAV2D_TERRAIN = 1,
    SU_NAV2D_WALL = 2,
    SU_NAV2D_GOAL = 3
};

enum {
    SU_NAV2D_STOP = 0,
    SU_NAV2D_NORTH,
    SU_NAV2D_NORTHEAST,
    SU_NAV2D_EAST,
    SU_NAV2D_SOUTHEAST,
    SU_NAV2D_SOUTH,
    SU_NAV2D_SOUTHWEST,
    SU_NAV2D_WEST,
    SU_NAV2D_NORTHWEST
};

/* Link Sutekh::nav2d and register once per process before creating a world.
 * Use profiles/nav2d/nav2d_flow.capsule.json on the mover table. Bind its
 * target set to a different table declaring the u32 lanes nav_x, nav_y,
 * nav_kind, nav_weight. See docs/NAV2D.md for input and output semantics. */
uint32_t su_nav2d_register(SuHostError *err);

#ifdef __cplusplus
}
#endif
#endif
