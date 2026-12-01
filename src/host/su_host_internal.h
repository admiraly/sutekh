/* Internal view of a host world, shared by su_host.c and su_replay.c. Not installed; not part of the ABI. */
/* SPDX-FileCopyrightText: 2026 admiraly */
/* SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 */
#ifndef SU_HOST_INTERNAL_H
#define SU_HOST_INTERNAL_H

#include <stdint.h>

#include "runtime/schedule.h"
#include "sutekh/host.h"
#include "world/entities/su_cmdq.h"
#include "world/su_world.h"

/* One tick's input record: writes sorted by (slot, field id), unique. */
typedef struct HostRecord {
    uint64_t tick;
    uint32_t count;
    uint32_t cap;
    SuHostInput *writes;
} HostRecord;

typedef struct HostRegOp HostRegOp; /* a registered operator (su_host_registered.c) */

/* One table of a host world (issue 140): an independent SuWorld plus its place in the world handle space. */
typedef struct HostTable {
    SuWorld *w;
    uint64_t base;      /* world slot of local slot 0 (0 for table 0) */
    uint64_t rows;      /* capacity */
} HostTable;

/* A host operator the in-process API can run: built in (su_host_operators.c) or registered
 * (su_host_registered.c, su_host_register_operator). Its descriptor, the record's operator name, and the
 * per-world scratch constructor and destructor (rows = the world's capacity). Every callback receives the operator
 * it belongs to (registered operators share one set of callbacks). */
typedef struct HostOperator {
    const SuHostOpDesc *desc;
    const char *operator_name;
    uint32_t (*create)(const struct HostOperator *op, uint64_t rows, void **inst);
    void (*destroy)(void *inst);
    /* Operator data (su_host_set_operator_data; NULL: the operator takes none). *shared is NULL for the first
     * instance of one call and keeps whatever that call parsed for the next ones (released by data_release after
     * the call); why receives a reason on failure. */
    uint32_t (*set_data)(const struct HostOperator *op, void *inst, const uint8_t *data, size_t len, void **shared,
                         char *why, size_t why_cap);
    void (*data_release)(void *shared);
    /* Registered operators: the entry (NULL for built-in operators), and the reason of the instance's last failed
     * run ("" when none; NULL callback for built-in operators). */
    const HostRegOp *reg;
    const char *(*last_error)(const void *inst);
    /* Registered operators: folds the world-specific part of the identity (flags, scratch size for the world's
     * capacity) into the entry's semantic hash at world creation. NULL for built-in operators. */
    void (*identity)(const void *inst, uint8_t semantic[32]);
    /* Registered operators: forgets the last failure reason (su_host_step, before every tick). NULL for built-ins. */
    void (*clear_error)(void *inst);
    /* SuHostOpDesc.operator_name override for the record check and the semantic hash: NULL for built-in operators
     * (their name is derived from the descriptor, host_decl.h), operator_name for registered ones. */
    const char *record_name;
    /* Registered operators: the instance's operator state (issue 139; NULL when it declares none). NULL callback for
     * built-in operators, which have no state. */
    SuHostState *(*state)(void *inst);
    /* Built-in operators with counters (the space3d family, issue 163; NULL otherwise): fills *out (struct_size and
     * reserved already checked) from the instance. */
    void (*counters)(const void *inst, SuHostOperatorCounters *out);
    /* Registered operators: the world slot of the operator's table's local slot 0 and the world's total slot count
     * (issue 140), set once at world creation. NULL for built-in operators, which have no operator state. */
    void (*set_base)(void *inst, uint64_t base, uint64_t world_slots);
} HostOperator;

/* Built-in operators first, then registered ones. NULL when system_id names neither. */
const HostOperator *su_host_operator_find(const char *system_id);
/* Built-in operators only (su_host_operators.c). */
const HostOperator *su_host_builtin_find(const char *system_id);
uint32_t su_host_builtin_count(void);
/* Registered operators (su_host_registered.c): lookup by system ID, count, and entry by registration index. */
const HostOperator *su_host_registered_find(const char *system_id);
uint32_t su_host_registered_count(void);
const HostOperator *su_host_registered_at(uint32_t index);
/* Bytes the operator's state reserves in each world (su_hstate_reservation of its declaration; 0 for built-in
 * operators and registered ones without state). Allocates nothing. */
uint64_t su_host_operator_state_reservation(const HostOperator *op);
/* Registered operators: the declared per-tick event cap (issue 172) and the callback that returns the records of the
 * instance's last run. 0 and NULL for built-in operators, which emit no events, and for operators that declare
 * none. Allocates nothing. */
void su_host_operator_spawn_config(const HostOperator *op, SuSysEntry *entry);
void su_host_operator_event_config(const HostOperator *op, uint32_t *cap, SuHostEventDrain *drain);

struct SuHostWorld {
    SuSchedule sched;              /* owns the modules, VM contexts and the entity runtime */
    SuWorld *w;                    /* table 0's world (== tabs[0].w); every single-table path uses it */
    uint32_t table_count;          /* 1 for every classic world (issue 140) */
    HostTable tabs[SU_HOST_MAX_TABLES];
    uint32_t hz;
    uint64_t seed;
    uint64_t max_struct;
    uint64_t max_events;
    uint64_t log_max;
    uint8_t identity[32];
    HostRecord *recs;              /* ascending tick */
    uint32_t rec_count;
    uint32_t rec_cap;
    SuHostInput *catchup_writes;    /* three in_max slices: retained writes, merge scratch, decode scratch */
    uint32_t catchup_in_use;
    SuEnts *rb_ents[SU_HOST_MAX_TABLES]; /* scratch for su_host_snapshot_restore_inplace (allocated on first use) */
    SuEventLog *rb_log;
    uint32_t stepped;              /* su_host_step ran at least one tick */
    uint64_t opdata_mask;          /* bit i: schedule entry i received operator data (SU_HOST_MAX_CAPSULES <= 64) */
    const HostOperator *ops[SU_SCHED_MAX_SYSTEMS]; /* host entry i's operator (NULL for IR entries), set at creation */
    SuHostState *opstate[SU_SCHED_MAX_SYSTEMS]; /* entry i's operator state (owned by its instance), or NULL */
    uint32_t opstate_count;        /* entries with state; 0 = version 1 snapshots */
    /* Input application storage (issue 149), allocated at creation so su_host_step allocates nothing: in_max
     * cells and values (the most writes one record can hold: SU_HOST_INPUT_MAX_WRITES, or fewer when the world
     * has fewer distinct (slot, field) cells), and one column of in_rows cells per table (issue 140: a record can
     * touch several tables). */
    struct UndoCell *in_cells;
    uint32_t *in_vals;
    uint32_t *in_col[SU_HOST_MAX_TABLES];
    uint32_t in_max;
    uint64_t in_rows;              /* the largest table capacity (in_col[t] holds in_col_rows[t] cells) */
    uint64_t in_col_rows[SU_HOST_MAX_TABLES];
};

#endif
