/* SPDX-FileCopyrightText: 2026 admiraly
 * SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#include "sutekh/nav2d.h"
#include "sutekh/abi.h"
#include "sutekh/ir.h"
#include "sutekh/replay.h"

#include <stdio.h>
#include <stdlib.h>
#include "platform/su_platform.h"

#ifdef SU_TEST_WRAP_ALLOC
static int measuring;
static unsigned allocations;
void *__real_malloc(size_t n);
void *__real_calloc(size_t n, size_t size);
void *__real_realloc(void *p, size_t n);
void *__wrap_malloc(size_t n) {
    allocations += (unsigned)measuring;
    return __real_malloc(n);
}
void *__wrap_calloc(size_t n, size_t size) {
    allocations += (unsigned)measuring;
    return __real_calloc(n, size);
}
void *__wrap_realloc(void *p, size_t n) {
    allocations += (unsigned)measuring;
    return __real_realloc(p, n);
}
#endif

static SuHostError error;

static void require(int ok, const char *expr, int line) {
    if (!ok) {
        fprintf(stderr, "line %d: %s (%s)\n", line, expr, error.message);
        exit(EXIT_FAILURE);
    }
}
#define CHECK(expr) require((expr), #expr, __LINE__)

static uint8_t capsule[4096];
static size_t capsule_len;

static SuHostWorld *world(uint32_t capacity, uint64_t budget, uint32_t expected) {
    static const SuHostSchemaField movers[] = {
        {1u, SU_TYPE_U32, "nav_x"}, {2u, SU_TYPE_U32, "nav_y"},
        {3u, SU_TYPE_U32, "nav_direction"}, {4u, SU_TYPE_U32, "nav_distance"},
    };
    /* Different IDs demonstrate that target binding is by lane name. */
    static const SuHostSchemaField features[] = {
        {11u, SU_TYPE_U32, "nav_x"}, {12u, SU_TYPE_U32, "nav_y"},
        {13u, SU_TYPE_U32, "nav_kind"}, {14u, SU_TYPE_U32, "nav_weight"},
    };
    const SuHostSchema ms = {(uint32_t)sizeof ms, 4u, movers, "nav2d.mover", 1u, 1u};
    const SuHostSchema fs = {(uint32_t)sizeof fs, 4u, features, "nav2d.feature", 1u, 1u};
    SuHostTableDesc tables[2] = {0};
    const uint32_t own = 1u, target = 0u;
    SuHostCapsule c = {0};
    SuHostWorldDesc d = {0};
    SuHostWorld *w = NULL;
    tables[0].struct_size = (uint32_t)sizeof tables[0];
    tables[0].schema = &fs;
    tables[0].max_entities = 32u;
    tables[1].struct_size = (uint32_t)sizeof tables[1];
    tables[1].schema = &ms;
    tables[1].max_entities = capacity;
    c.capsule_json = capsule;
    c.capsule_len = capsule_len;
    d.struct_size = (uint32_t)sizeof d;
    d.capsules = &c;
    d.capsule_count = 1u;
    d.tick_rate_hz = 60u;
    d.table_count = 2u;
    d.tables = tables;
    d.capsule_table = &own;
    d.capsule_target_table = &target;
    d.state_budget_bytes = budget;
    CHECK(su_host_world_create(&d, &w, &error) == expected);
    return w;
}

static uint64_t spawn(SuHostWorld *w, uint32_t table, uint32_t x, uint32_t y, uint32_t kind, uint32_t cost) {
    const uint32_t first = table == 0u ? 11u : 1u;
    const SuHostValue v[] = {{first, x}, {first + 1u, y}, {first + 2u, kind}, {first + 3u, cost}};
    uint64_t handle = 0u;
    CHECK(su_host_spawn_in(w, table, v, table == 0u ? 4u : 2u, 0u, &handle, &error) == SU_OK);
    return handle;
}

static void edit(SuHostWorld *w, uint64_t entity, uint32_t kind) {
    const SuHostInput in = {entity, 13u, kind};
    CHECK(su_host_input_push(w, su_host_tick(w), &in, 1u, &error) == SU_OK);
}

static void step(SuHostWorld *w, int hot) {
    uint64_t done = 0u;
    uint32_t status;
#ifdef SU_TEST_WRAP_ALLOC
    allocations = 0u;
    measuring = hot;
#else
    (void)hot;
#endif
    status = su_host_step(w, 1u, &done, &error);
#ifdef SU_TEST_WRAP_ALLOC
    measuring = 0;
    CHECK(allocations == 0u);
#endif
    CHECK(status == SU_OK && done == 1u);
}

static void output(SuHostWorld *w, uint32_t row, uint32_t expected_dir, uint32_t expected_dist) {
    uint32_t dir = 0u, dist = 0u;
    CHECK(su_host_read_in(w, 1u, 3u, row, 1u, &dir) == SU_OK);
    CHECK(su_host_read_in(w, 1u, 4u, row, 1u, &dist) == SU_OK);
    if (dir != expected_dir || dist != expected_dist) {
        fprintf(stderr, "row %u: got %u/%u, expected %u/%u\n",
                (unsigned)row, (unsigned)dir, (unsigned)dist, (unsigned)expected_dir, (unsigned)expected_dist);
        exit(EXIT_FAILURE);
    }
}

static void drill(void) {
    SuHostWorld *w = world(8u, 0u, SU_OK);
    uint8_t *snapshot, *record = NULL;
    uint8_t digest[32], actual[32];
    size_t size = 0u, record_len = 0u;
    SuReplayWriter *writer = NULL;
    SuReplay *replay = NULL;
    const SuReplayOptions opt = {(uint32_t)sizeof opt, 0u, 8u, 1u};
    uint64_t done = 0u;
    const uint64_t west = spawn(w, 0u, 0u, 2u, SU_NAV2D_GOAL, 0u);
    const uint64_t east = spawn(w, 0u, 4u, 2u, SU_NAV2D_GOAL, 0u);
    const uint64_t wall = spawn(w, 0u, 3u, 2u, 0u, 10u);
    const uint64_t corner_x = spawn(w, 0u, 1u, 0u, SU_NAV2D_WALL, 0u);
    (void)spawn(w, 0u, 0u, 1u, SU_NAV2D_WALL, 0u);
    (void)spawn(w, 1u, 2u, 2u, 0u, 0u);
    (void)spawn(w, 1u, 0u, 0u, 0u, 0u);
    (void)spawn(w, 1u, 4u, 2u, 0u, 0u);
    (void)spawn(w, 1u, 256u, 0u, 0u, 0u);
    step(w, 0); /* host entity cache is lazy */
    output(w, 0u, SU_NAV2D_EAST, 20u); /* equal-cost goals, east wins */
    output(w, 1u, SU_NAV2D_STOP, SU_NAV2D_UNREACHABLE);
    output(w, 2u, SU_NAV2D_STOP, 0u);
    output(w, 3u, SU_NAV2D_STOP, SU_NAV2D_UNREACHABLE);
    CHECK(su_host_snapshot_size(w, &size) == SU_OK);
    snapshot = malloc(size);
    CHECK(snapshot != NULL);
    CHECK(su_host_snapshot_write(w, snapshot, size, &size) == SU_OK);

    edit(w, wall, SU_NAV2D_WALL);
    step(w, 1);
    output(w, 0u, SU_NAV2D_WEST, 20u);
    edit(w, west, 0u);
    step(w, 1);
    output(w, 0u, SU_NAV2D_NORTH, 40u);
    edit(w, wall, SU_NAV2D_TERRAIN);
    step(w, 1);
    output(w, 0u, SU_NAV2D_NORTHEAST, 28u);
    edit(w, wall, 0u);
    edit(w, corner_x, 0u);
    step(w, 1);
    output(w, 0u, SU_NAV2D_EAST, 20u);
    output(w, 1u, SU_NAV2D_EAST, 48u);
    edit(w, east, 0u);
    step(w, 1);
    output(w, 0u, SU_NAV2D_STOP, SU_NAV2D_UNREACHABLE);
    edit(w, east, SU_NAV2D_GOAL);
    step(w, 1);
    output(w, 0u, SU_NAV2D_EAST, 20u);
    CHECK(su_host_digest(w, digest) == SU_OK);

    CHECK(su_host_snapshot_restore_inplace(w, snapshot, size, &error) == SU_OK);
    CHECK(su_replay_writer_begin(w, &opt, &writer, &error) == SU_OK);
    for (unsigned i = 0; i < 6u; ++i) {
        switch (i) {
        case 0: edit(w, wall, SU_NAV2D_WALL); break;
        case 1: edit(w, west, 0u); break;
        case 2: edit(w, wall, SU_NAV2D_TERRAIN); break;
        case 3: edit(w, wall, 0u); edit(w, corner_x, 0u); break;
        case 4: edit(w, east, 0u); break;
        default: edit(w, east, SU_NAV2D_GOAL); break;
        }
        CHECK(su_replay_writer_step(writer, w, 1u, &done, &error) == SU_OK && done == 1u);
    }
    CHECK(su_host_digest(w, actual) == SU_OK && memcmp(digest, actual, sizeof digest) == 0);
    CHECK(su_replay_writer_finish(writer, w, &record, &record_len) == SU_OK);
    CHECK(su_replay_open(record, record_len, &replay, &error) == SU_OK);
    CHECK(su_replay_seek(replay, w, 7u, &error) == SU_OK);
    CHECK(su_host_digest(w, actual) == SU_OK && memcmp(digest, actual, sizeof digest) == 0);
    printf("rollback_digest=");
    for (size_t i = 0; i < sizeof digest; ++i) {
        printf("%02x", (unsigned)digest[i]);
    }
    putchar('\n');
    su_replay_close(replay);
    su_replay_free(record);
    su_replay_writer_destroy(writer);
    free(snapshot);
    su_host_world_destroy(w);
}

static const void *grid(const SuHostWorld *w, uint32_t *size) {
    const SuHostState *state = NULL;
    const void *data = NULL;
    CHECK(su_host_operator_state(w, 0u, &state) == SU_OK && state != NULL);
    CHECK(su_host_state_get(state, 0u, 0u, &data, size) == SU_OK && data != NULL);
    return data;
}

/* Compare incremental results, including every tie direction, to clean builds
 * of the same grid after simultaneous changes, duplicate features and despawn. */
static void compare_rebuilds(void) {
    SuHostWorld *w = world(1u, 0u, SU_OK);
    uint64_t handles[16];
    uint32_t kinds[16] = {0};
    (void)spawn(w, 0u, 10u, 10u, SU_NAV2D_GOAL, 0u);
    for (uint32_t i = 0; i < 16u; ++i) {
        handles[i] = spawn(w, 0u, 8u + i % 4u, 8u + (i / 4u) % 3u, 0u, i + 2u);
    }
    step(w, 0);
    for (uint32_t tick = 0; tick < 12u; ++tick) {
        SuHostWorld *fresh = world(1u, 0u, SU_OK);
        uint32_t old_size = 0u, new_size = 0u;
        const void *old_grid, *new_grid;
        if (tick == 11u) {
            CHECK(su_host_despawn_in(w, 0u, handles[0], &error) == SU_OK);
        }
        (void)spawn(fresh, 0u, 10u, 10u, SU_NAV2D_GOAL, 0u);
        for (uint32_t i = 0; i < 16u; ++i) {
            if (tick == 11u && i == 0u) {
                continue;
            }
            if ((i + tick) % 3u == 0u) {
                kinds[i] = (kinds[i] + 1u + tick % 2u) % 4u;
                edit(w, handles[i], kinds[i]);
            }
            (void)spawn(fresh, 0u, 8u + i % 4u, 8u + (i / 4u) % 3u, kinds[i], i + 2u);
        }
        step(w, 1);
        step(fresh, 0);
        old_grid = grid(w, &old_size);
        new_grid = grid(fresh, &new_size);
        CHECK(old_size == new_size && memcmp(old_grid, new_grid, old_size) == 0);
        su_host_world_destroy(fresh);
    }
    su_host_world_destroy(w);
}

static uint64_t clock_ns(void) {
    uint64_t t = 0u;
    CHECK(su_platform_monotonic_ns(&t) != 0);
    return t;
}

static int compare_time(const void *a, const void *b) {
    const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

static void benchmark(void) {
    SuHostWorld *w = world(5000u, 0u, SU_OK);
    uint64_t samples[2][21];
    const uint64_t wall = spawn(w, 0u, 252u, 252u, 0u, 0u);
    (void)spawn(w, 0u, 255u, 255u, SU_NAV2D_GOAL, 0u);
    for (uint32_t i = 0; i < 5000u; ++i) {
        (void)spawn(w, 1u, i % SU_NAV2D_SIDE, i / SU_NAV2D_SIDE, 0u, 0u);
    }
    step(w, 0);
    output(w, 0u, SU_NAV2D_SOUTHEAST, 3570u);
    for (unsigned i = 0; i < 21u; ++i) {
        for (unsigned mode = 0; mode < 2u; ++mode) {
            uint64_t start, end;
            if (mode == 1u) {
                edit(w, wall, (i & 1u) == 0u ? SU_NAV2D_WALL : 0u);
            }
            start = clock_ns();
            step(w, 1);
            end = clock_ns();
            CHECK(end >= start);
            samples[mode][i] = end - start;
        }
        if ((i & 1u) == 0u) {
            output(w, 0u, SU_NAV2D_EAST, 3582u);
        } else {
            output(w, 0u, SU_NAV2D_SOUTHEAST, 3570u);
        }
    }
    for (unsigned mode = 0; mode < 2u; ++mode) {
        qsort(samples[mode], 21u, sizeof samples[mode][0], compare_time);
        printf("256x256/5000 %s ns/tick (n=21) min=%llu median=%llu p95=%llu max=%llu\n",
               mode == 0u ? "steady" : "wall toggle",
               (unsigned long long)samples[mode][0], (unsigned long long)samples[mode][10],
               (unsigned long long)samples[mode][19], (unsigned long long)samples[mode][20]);
    }
    su_host_world_destroy(w);
}

int main(int argc, char **argv) {
    FILE *file = NULL;
    CHECK(argc == 2);
#ifdef _MSC_VER
    CHECK(fopen_s(&file, argv[1], "rb") == 0);
#else
    file = fopen(argv[1], "rb");
#endif
    CHECK(file != NULL);
    capsule_len = fread(capsule, 1u, sizeof capsule, file);
    CHECK(capsule_len != 0u && capsule_len < sizeof capsule && feof(file));
    CHECK(fclose(file) == 0);
    CHECK(su_nav2d_register(&error) == SU_OK);
    CHECK(world(1u, 1u, SU_E_RESOURCE_LIMIT) == NULL);
    drill();
    compare_rebuilds();
    benchmark();
    return EXIT_SUCCESS;
}
