/* SPDX-FileCopyrightText: 2026 admiraly
 * SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include "sutekh/nav2d.h"

#include "sutekh/abi.h"
#include "sutekh/ir.h"

#define SIDE SU_NAV2D_SIDE
#define CELLS (SIDE * SIDE)
#define INF SU_NAV2D_UNREACHABLE
#define GOAL 128u
#define WEIGHT 127u
/* Canonical state at key (0, 0): every cell has distance (LE u32), cost/goal and direction. */
#define CELL_BYTES 6u
#define GRID_BYTES (CELLS * CELL_BYTES)

typedef struct NavScratch {
    uint32_t invalid[CELLS];
    uint32_t heap[CELLS];
    uint32_t position[CELLS]; /* heap index + 1, zero when absent */
    uint8_t input[CELLS];
} NavScratch;

static const int dx[8] = {0, 1, 1, 1, 0, -1, -1, -1};
static const int dy[8] = {-1, -1, 0, 1, 1, 1, 0, -1};

static uint32_t neighbor(uint32_t cell, unsigned dir) {
    const int x = (int)(cell % SIDE) + dx[dir];
    const int y = (int)(cell / SIDE) + dy[dir];
    if (x < 0 || x >= (int)SIDE || y < 0 || y >= (int)SIDE) {
        return CELLS;
    }
    return (uint32_t)y * SIDE + (uint32_t)x;
}

static uint32_t distance(const uint8_t *grid, uint32_t cell) {
    const uint8_t *p = grid + cell * CELL_BYTES;
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void set_path(uint8_t *grid, uint32_t cell, uint32_t dist, uint8_t dir) {
    uint8_t *p = grid + cell * CELL_BYTES;
    p[0] = (uint8_t)dist;
    p[1] = (uint8_t)(dist >> 8);
    p[2] = (uint8_t)(dist >> 16);
    p[3] = (uint8_t)(dist >> 24);
    p[5] = dir;
}

static uint8_t direction(const uint8_t *grid, uint32_t cell) {
    return grid[cell * CELL_BYTES + 5u];
}

static uint32_t weight(const uint8_t *grid, uint32_t cell) {
    return grid[cell * CELL_BYTES + 4u] & WEIGHT;
}

/* Both endpoints are in bounds, so the side cells of a diagonal are too. */
static uint32_t edge(const uint8_t *grid, uint32_t from, uint32_t to, unsigned dir) {
    if (weight(grid, from) == 0u) {
        return 0u;
    }
    if ((dir & 1u) != 0u &&
        (weight(grid, neighbor(from, (dir + 7u) % 8u)) == 0u ||
         weight(grid, neighbor(from, (dir + 1u) % 8u)) == 0u)) {
        return 0u;
    }
    return weight(grid, to) * ((dir & 1u) != 0u ? 14u : 10u);
}

static int earlier(const uint8_t *grid, uint32_t a, uint32_t b) {
    const uint32_t da = distance(grid, a), db = distance(grid, b);
    return da < db || (da == db && a < b);
}

static void heap_set(NavScratch *s, uint32_t idx, uint32_t cell) {
    s->heap[idx] = cell;
    s->position[cell] = idx + 1u;
}

static void heap_offer(NavScratch *s, const uint8_t *grid, uint32_t *count, uint32_t cell) {
    uint32_t idx = s->position[cell] != 0u ? s->position[cell] - 1u : (*count)++;
    while (idx != 0u) {
        const uint32_t parent = (idx - 1u) / 2u;
        if (!earlier(grid, cell, s->heap[parent])) {
            break;
        }
        heap_set(s, idx, s->heap[parent]);
        idx = parent;
    }
    heap_set(s, idx, cell);
}

static uint32_t heap_pop(NavScratch *s, const uint8_t *grid, uint32_t *count) {
    const uint32_t root = s->heap[0], last = s->heap[--*count];
    uint32_t idx = 0u;
    s->position[root] = 0u;
    if (*count == 0u) {
        return root;
    }
    while (2u * idx + 1u < *count) {
        uint32_t child = 2u * idx + 1u;
        if (child + 1u < *count && earlier(grid, s->heap[child + 1u], s->heap[child])) {
            ++child;
        }
        if (!earlier(grid, s->heap[child], last)) {
            break;
        }
        heap_set(s, idx, s->heap[child]);
        idx = child;
    }
    heap_set(s, idx, last);
    return root;
}

static void collect(const SuHostOperatorRun *r, uint8_t *input) {
    const SuHostOperatorColumn *c = r->target_columns;
    memset(input, 1, CELLS);
    for (uint64_t i = 0; i < r->target_rows; ++i) {
        const uint32_t x = c[0].in[i], y = c[1].in[i], kind = c[2].in[i], cost = c[3].in[i];
        uint8_t *p;
        if (r->target_alive[i] == 0u || x >= SIDE || y >= SIDE) {
            continue;
        }
        p = &input[y * SIDE + x];
        if (kind == SU_NAV2D_WALL) {
            *p = 0u;
        } else if ((*p & WEIGHT) != 0u) {
            if (kind == SU_NAV2D_GOAL) {
                *p = (uint8_t)(*p | GOAL);
            } else if (kind == SU_NAV2D_TERRAIN && cost > (*p & WEIGHT)) {
                *p = (uint8_t)((*p & GOAL) | (cost > WEIGHT ? WEIGHT : cost));
            }
        }
    }
}

/* position doubles as a dirty-set membership flag until the heap is built. */
static void invalidate(NavScratch *s, uint8_t *grid, uint32_t *count, uint32_t cell) {
    if (s->position[cell] == 0u) {
        s->position[cell] = 1u;
        s->invalid[(*count)++] = cell;
        set_path(grid, cell, INF, SU_NAV2D_STOP);
    }
}

static void offer_path(NavScratch *s, uint8_t *grid, uint32_t *count, uint32_t cell,
                       uint32_t next_dist, uint32_t cost, uint8_t dir) {
    const uint32_t old = distance(grid, cell);
    if (cost == 0u || next_dist >= INF - cost) {
        return;
    }
    if (next_dist + cost < old) {
        set_path(grid, cell, next_dist + cost, dir);
        heap_offer(s, grid, count, cell);
    } else if (next_dist + cost == old && dir < direction(grid, cell)) {
        set_path(grid, cell, old, dir);
    }
}

static void repair(NavScratch *s, uint8_t *grid, int initial) {
    uint32_t dirty = 0, pending = 0;
    for (uint32_t cell = 0; cell < CELLS; ++cell) {
        uint8_t *flags = &grid[cell * CELL_BYTES + 4u];
        if (initial || *flags != s->input[cell]) {
            /* A blocked side cell also changes edges between its neighbors. */
            if (!initial && ((*flags == 0u) != (s->input[cell] == 0u))) {
                for (unsigned d = 0; d < 8u; ++d) {
                    const uint32_t n = neighbor(cell, d);
                    if (n != CELLS) {
                        invalidate(s, grid, &dirty, n);
                    }
                }
            }
            *flags = s->input[cell];
            invalidate(s, grid, &dirty, cell);
        }
    }
    /* Remaining old paths are valid upper bounds. Only follow old parent edges
     * out from the edited region, including a removed goal's dependents. */
    for (uint32_t i = 0; i < dirty && !initial; ++i) {
        const uint32_t cell = s->invalid[i];
        for (unsigned d = 0; d < 8u; ++d) {
            const uint32_t n = neighbor(cell, d);
            if (n != CELLS && direction(grid, n) == (d + 4u) % 8u + 1u) {
                invalidate(s, grid, &dirty, n);
            }
        }
    }
    for (uint32_t i = 0; i < dirty; ++i) {
        s->position[s->invalid[i]] = 0u;
    }
    for (uint32_t i = 0; i < dirty; ++i) {
        const uint32_t cell = s->invalid[i];
        if ((s->input[cell] & GOAL) != 0u) {
            set_path(grid, cell, 0u, SU_NAV2D_STOP);
            heap_offer(s, grid, &pending, cell);
        } else if (!initial && s->input[cell] != 0u) {
            for (unsigned d = 0; d < 8u; ++d) {
                const uint32_t n = neighbor(cell, d);
                if (n != CELLS) {
                    offer_path(s, grid, &pending, cell, distance(grid, n), edge(grid, cell, n, d),
                               (uint8_t)(d + 1u));
                }
            }
        }
    }
    while (pending != 0u) {
        const uint32_t cell = heap_pop(s, grid, &pending);
        const uint32_t dist = distance(grid, cell);
        for (unsigned d = 0; d < 8u; ++d) {
            const uint32_t n = neighbor(cell, d);
            const unsigned back = (d + 4u) % 8u;
            if (n != CELLS) {
                offer_path(s, grid, &pending, n, dist, edge(grid, n, cell, back), (uint8_t)(back + 1u));
            }
        }
    }
}

static uint32_t scratch_size(uint64_t capacity, size_t *bytes, void *user) {
    (void)capacity;
    (void)user;
    *bytes = sizeof(NavScratch);
    return SU_OK;
}

static uint32_t run(const SuHostOperatorRun *r, void *user) {
    const SuHostOperatorColumn *c = r->columns;
    NavScratch *s = r->scratch;
    const void *old = NULL;
    void *edit = NULL;
    uint32_t len = 0, st;
    int initial, dirty;
    (void)user;
    if (r->struct_size < SU_HOST_OPERATOR_RUN_TARGETS_SIZE || r->target_column_count != 4u ||
        r->state == NULL || r->scratch_bytes < sizeof *s) {
        return SU_E_INVALID_ARGUMENT;
    }
    st = su_host_state_get(r->state, 0u, 0u, &old, &len);
    if (st != SU_OK) {
        return st;
    }
    if (old != NULL && len != GRID_BYTES) {
        return SU_E_SCHEMA_MISMATCH;
    }
    collect(r, s->input);
    initial = old == NULL;
    dirty = initial;
    for (uint32_t i = 0; !dirty && i < CELLS; ++i) {
        dirty = ((const uint8_t *)old)[i * CELL_BYTES + 4u] != s->input[i];
    }
    if (dirty) {
        st = initial ? su_host_state_alloc(r->state, 0u, 0u, GRID_BYTES, &edit)
                         : su_host_state_modify(r->state, 0u, 0u, &edit, &len);
        if (st != SU_OK) {
            return st;
        }
        repair(s, edit, initial);
        old = edit;
    }
    for (uint64_t i = r->row_begin; i < r->row_end; ++i) {
        const uint32_t x = c[0].in[i], y = c[1].in[i];
        if (r->alive[i] != 0u) {
            const uint32_t cell = y < SIDE && x < SIDE ? y * SIDE + x : CELLS;
            c[2].out[i] = cell == CELLS ? SU_NAV2D_STOP : direction(old, cell);
            c[3].out[i] = cell == CELLS ? INF : distance(old, cell);
        }
    }
    return SU_OK;
}

uint32_t su_nav2d_register(SuHostError *err) {
    static const SuHostOperatorField movers[] = {
        {1u, SU_TYPE_U32, SU_ACCESS_READ, 0u, "nav_x"},
        {2u, SU_TYPE_U32, SU_ACCESS_READ, 0u, "nav_y"},
        {3u, SU_TYPE_U32, SU_ACCESS_WRITE, 0u, "nav_direction"},
        {4u, SU_TYPE_U32, SU_ACCESS_WRITE, 0u, "nav_distance"},
    };
    static const SuHostOperatorField features[] = {
        {1u, SU_TYPE_U32, SU_ACCESS_READ, 0u, "nav_x"},
        {2u, SU_TYPE_U32, SU_ACCESS_READ, 0u, "nav_y"},
        {3u, SU_TYPE_U32, SU_ACCESS_READ, 0u, "nav_kind"},
        {4u, SU_TYPE_U32, SU_ACCESS_READ, 0u, "nav_weight"},
    };
    static const uint8_t hash[32] = {
        0x34, 0x96, 0x58, 0x94, 0xe4, 0x03, 0x64, 0xf2, 0x31, 0x0d, 0x3b, 0x20, 0x80, 0x03, 0x22, 0xd0,
        0x53, 0x48, 0x61, 0x32, 0x50, 0xca, 0x1a, 0x90, 0x4b, 0xa3, 0xa4, 0x42, 0xc4, 0xdb, 0xa0, 0x1b,
    };
    SuHostOperatorDesc d;
    SU_HOST_OPERATOR_DESC_INIT(&d);
    d.system_id = "nav2d.flow";
    d.schema_id = "nav2d.mover";
    d.operator_name = "nav2d";
    d.operator_version = 1u;
    d.fields = movers;
    d.field_count = 4u;
    d.target_fields = features;
    d.target_field_count = 4u;
    memcpy(d.constants_hash, hash, sizeof hash);
    d.scratch_size = scratch_size;
    d.run = run;
    d.state_max_entries = 1u;
    d.state_max_bytes = GRID_BYTES;
    return su_host_register_operator(&d, err);
}
