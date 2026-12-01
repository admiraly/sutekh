/* Prepared schedule of one world (M0-07): an ordered, serial list of verified systems.
 *
 * All systems of a world share one schema (query, schema_version and layout_generation)
 * and one field table. The field table is the union of the systems' field bindings:
 * a field's world access is the union of its per-system access, so a system that
 * writes a field makes that field writable for the world (staging column), and every
 * system's reads see the committed/working state written by earlier systems in the
 * same tick (su_vm_run_system commits each system's staging on success).
 *
 * Each entry owns its verified module on the heap. The VM context borrows that module,
 * so replacing an entry (code-only install) never moves a module that a context points
 * to. Entries are swapped as whole structs; the caller destroys the old one. */
#ifndef SU_RUNTIME_SCHEDULE_H
#define SU_RUNTIME_SCHEDULE_H

#include <stddef.h>
#include <stdint.h>

#include "ir/su_lir.h"
#include "runtime/entity_tick.h"
#include "runtime/jobs/su_jobs.h"
#include "sutekh/abi.h"
#include "world/su_world.h"

/* Schedule capacity (issue 144). SU_SCHED_MAX_SYSTEMS is the hard maximum of any schedule (the size of
 * SuSchedule.sys). A schedule admits at most its own cap: SU_SCHED_DEFAULT_SYSTEMS after su_sched_init (every
 * control-plane world: worker, agent and their persisted formats keep their 8-system limit), or the value given
 * to su_sched_set_max_systems (the in-process host API sets SU_HOST_MAX_CAPSULES). Per-system costs are bounded
 * by the module limits (SU_LIMIT_FIELDS, SU_LIMIT_INSTRUCTIONS, SU_LIMIT_REGISTERS): at creation the union table is
 * O(systems * lanes * table lanes) and the effect analysis O(systems^2 * lanes + systems^3); a tick runs each system
 * once at its usual cost. */
#define SU_SCHED_MAX_SYSTEMS 64u
#define SU_SCHED_DEFAULT_SYSTEMS 8u
/* Tables per schedule (issue 140): 1 for every classic world, up to this many for a world with several entity
 * kinds. Table 0 is the schedule's own field table (SuSchedule.fields); tables 1..table_count-1 have their own
 * union tables in SuSchedule.tables[]. */
#define SU_SCHED_MAX_TABLES 8u

/* Entry kinds (M3-04a, OD-1b, contract M3_RTS_CONTRACT section 3.1). IR entries are the default
 * (kind 0, so every existing entry keeps its meaning). A host entry is an operator compiled into
 * the engine; it has no IR, no VM context and a declaration module with no instructions. */
#define SU_SYS_KIND_IR   0u
#define SU_SYS_KIND_HOST 1u

typedef struct SuHostField {
    uint32_t id;
    uint32_t type;        /* SU_TYPE_U32, or an IR 0.3 value type of a u32 storage lane (host_decl.h) */
    uint32_t access;      /* SU_ACCESS_READ and/or SU_ACCESS_WRITE; never 0 */
    const char *name;
} SuHostField;

/* Descriptor of one host operator. The descriptor is static (it outlives every schedule that uses
 * it). run is called once per tick, serially, with the working columns of its declared reads
 * (in `in`) and the staging columns of its declared writes (in `out`), and reads the entity table
 * of the working root through w (su_world_alive_view, su_world_generation_view). It returns SU_OK
 * after it has stored every declared write for every row, or a SU_E_* code (the tick aborts).
 * Deviation from section 3.1, recorded in the M3-04a handoff: the w argument was added because
 * sections 4.1 and 4.3 read alive and generation, which are not fields and are not in SuInvocation. */
/* A target table's read lanes as run_targets sees them (issue 140): the descriptor's target lanes, in descriptor
 * order, under the descriptor's own IDs. */
typedef struct SuHostTargetColumn {
    uint32_t field_id;
    const uint32_t *in;   /* rows cells, working values of the target table */
} SuHostTargetColumn;

/* The target set of one run (issue 140). own_base and base are WORLD slots (the local slot 0 of the operator's own
 * table and of the target table), so an operator that reports a row stores base + local slot, matching the host's
 * handles. */
typedef struct SuHostOpTargets {
    uint32_t table;             /* table index of the target set */
    uint64_t rows;              /* rows of the target table */
    uint64_t base;              /* world slot of the target table's local slot 0 */
    uint64_t own_base;          /* world slot of the operator's own table's local slot 0 */
    uint32_t column_count;      /* the descriptor's target_field_count */
    const SuHostTargetColumn *columns;
    const uint8_t *alive;       /* rows entries: 1 alive, 0 dead */
    const uint32_t *generation; /* rows entries */
} SuHostOpTargets;

typedef struct SuHostOpDesc {
    const char *system_id;          /* "rts.spatial", "rts.scatter"; 1..SU_DIAG_SYSTEM_BYTES-1 bytes */
    const char *schema_id;          /* must equal the world schema ID */
    uint32_t operator_version;      /* >= 1 */
    uint8_t constants_hash[32];     /* sha256 of the operator constants text */
    uint32_t field_count;           /* 1..SU_LIMIT_FIELDS */
    const SuHostField *fields;      /* declared set, ascending id, unique, access never 0 */
    uint32_t (*run)(const SuWorld *w, const SuInvocation *in, SuOutputs *out, void *host_ctx);
    void *host_ctx;                 /* operator scratch, admitted at creation, never allocated in the tick */
    /* Cross-table target set (issue 140; appended, so every earlier descriptor keeps its meaning): read-only lanes
     * the operator reads from ANOTHER table's rows, under the descriptor's own IDs. target_field_count 0 means the
     * operator has no target set and runs exactly as before. run_targets is the run function of an operator with a
     * target set (NULL: the operator takes none, and binding one is refused). */
    uint32_t target_field_count;    /* 0..SU_LIMIT_FIELDS */
    const SuHostField *target_fields; /* ascending id, unique, access SU_ACCESS_READ only */
    uint32_t (*run_targets)(const SuWorld *w, const SuInvocation *in, SuOutputs *out, const SuHostOpTargets *t,
                            void *host_ctx);
} SuHostOpDesc;

typedef struct SuSchedField {
    uint32_t id;
    uint32_t type;
    uint32_t access;
    char name[SU_WORLD_NAME_MAX + 1u];
    uint32_t value_type;  /* IR 0.3 numeric interpretation of the lane (SU_LIR_VALUE_TYPE); every system that binds
                           * the field must agree on it, like on type and name */
} SuSchedField;

/* Events a host entry's operator emitted in its last run (issue 172). events is count records in the operator's
 * emission order, owned by the operator's instance and valid until its next run; system_index, tick and event_seq
 * are the engine's to fill at commit. */
typedef struct SuHostOpEvents {
    SuEvent *events;
    uint32_t count;
} SuHostOpEvents;

/* Returns the records of the instance's last run (see SuHostOpEvents); writes the count. */
typedef SuEvent *(*SuHostEventDrain)(void *inst, uint32_t *count);

typedef struct SuQueuedSpawn {
    const SuWorldSpawnValue *values;
    uint32_t count;
    uint32_t external_id;
    uint32_t target;     /* 0: own table, 1: bound target */
    uint32_t chunk;
    uint32_t emit;
} SuQueuedSpawn;

/* The run's queue, in (chunk, emit) order. Current registered runs each have one chunk. */
typedef const SuQueuedSpawn *(*SuHostSpawnDrain)(void *inst, uint32_t *count);

typedef struct SuSysEntry {
    char system_id[SU_DIAG_SYSTEM_BYTES];
    SuLirModule *mod;        /* owned, heap; for a host entry, the declaration module (no instructions) */
    SuExecContext *ctx;      /* owned; borrows mod; NULL for a host entry */
    uint32_t kind;           /* SU_SYS_KIND_IR or SU_SYS_KIND_HOST */
    uint32_t table;          /* table this entry iterates (issue 140); 0 for every classic schedule */
    const SuHostOpDesc *host; /* host entries only (static, borrowed); NULL for IR entries */
    uint32_t *host_bind;     /* owned; host entries bound to another schema (su_sched_add_host_bound): the world
                              * field ID of each descriptor field, in descriptor order. NULL = the descriptor's IDs. */
    void *host_inst;         /* owned; host entries only: per-entry operator scratch passed to run instead of the
                              * descriptor's static host_ctx (su_sched_set_host_instance). NULL = d->host_ctx. */
    void (*host_inst_free)(void *inst); /* releases host_inst when the entry is destroyed */
    uint32_t host_spawn_cap;
    SuHostSpawnDrain host_spawn_drain;
    uint32_t host_event_cap; /* host entries: the operator's declared per-tick event cap (issue 172), 0 = none */
    SuHostEventDrain host_event_drain; /* host entries with host_event_cap: the events of the last run */
    uint32_t vm_tier;        /* IR entries: SU_VM_TIER_* of every VM context the entry runs on (its own ctx, and the
                              * entity runtime's per-call contexts); 0 = the process default (su_vm_default_tier) */
    /* Host entries bound to a target set (issue 140): the table its descriptor's target lanes read, the world slot
     * of that table's local slot 0, its rows, and the owned per-run alive/generation views. target_table is
     * UINT32_MAX for every entry without su_sched_set_host_target. */
    uint32_t target_table;
    uint32_t target_bind_count;   /* the descriptor's target_field_count */
    uint32_t *target_bind;        /* owned; target_bind_count world field IDs of the target table, descriptor order */
    uint64_t own_base;            /* world slot of the entry's own table's local slot 0 */
    uint64_t target_base;
    uint64_t target_rows;
    uint8_t *target_alive;        /* owned; target_rows entries, filled before every run */
    uint32_t *target_gen;         /* owned; target_rows entries */
    uint64_t txid;          /* registry transaction that made this module live; 0 = creation */
    uint64_t system_rev;     /* 1 at creation, +1 per installed revision */
    uint64_t installed_tick; /* effective tick of the install (0 at creation) */
    char source_hash[65];
    char capsule_hash[65];
    char semantic_hash[65];
#ifdef SU_HAVE_NATIVE
    uint64_t native_seq;     /* native kernel handle (native_versions.h); 0 = VM tier */
#endif
} SuSysEntry;

/* One table's schema (issue 140). Table 0's values are mirrored into the SuSchedule fields of the same names
 * (schema_id, schema_version, layout_generation, declared*, fields/field_count) by su_sched_declare_table and
 * su_sched_finalize, so every earlier caller reads table 0 exactly as before. */
typedef struct SuSchedTable {
    char schema_id[SU_WORLD_NAME_MAX + 1u];
    uint32_t schema_version;
    uint32_t layout_generation;
    uint32_t declared;         /* 1: the table's schema was declared, not derived from its systems */
    uint32_t declared_count;
    SuSchedField *declared_fields; /* owned; ascending id, access 0 */
    uint32_t field_count;
    SuSchedField *fields;      /* owned union table, ascending field id */
} SuSchedTable;

typedef struct SuSchedule {
    char schema_id[SU_WORLD_NAME_MAX + 1u];
    uint32_t schema_version;
    uint32_t layout_generation;
    uint32_t count;
    SuSysEntry sys[SU_SCHED_MAX_SYSTEMS];
    uint32_t field_count;
    SuSchedField *fields;    /* owned union table, ascending field id */
    SuEntRt *ent;            /* owned entity runtime (event log, caps); NULL until enabled (M2-00c3) */
    uint32_t max_systems;    /* admission cap; 0 = SU_SCHED_DEFAULT_SYSTEMS (su_sched_set_max_systems) */
    uint32_t declared;       /* 1: the world schema was declared (su_sched_declare_schema), not derived */
    uint32_t declared_count;
    SuSchedField *declared_fields; /* owned; the declared lanes, ascending id, access 0 */
    uint32_t table_count;    /* 1..SU_SCHED_MAX_TABLES; 1 for every classic schedule */
    SuSchedTable tables[SU_SCHED_MAX_TABLES]; /* per table; tables[0] mirrors the fields above */
    /* Worlds of the tick being run (issue 140): ws[t] is table t's world, so a host entry bound to a target table
     * can read that table's columns and entity table. Set by the tick functions for their duration, NULL outside a
     * tick; a schedule belongs to one world. */
    SuWorld *const *tick_worlds;
    uint32_t tick_nw;
} SuSchedule;

/* Test seam: called before each system of a tick. Returns nonzero to fail that system
 * with SU_E_CANDIDATE_FAILED. The worker passes NULL outside tests. */
typedef int (*SuSchedFault)(uint32_t system_index, void *ctx);

/* Tick execution options (M1 closure B). workers == 1 (default) runs every system serially
 * through its VM context or native kernel, exactly as before. workers > 1 runs a system whose
 * world has at least chunk_min_rows rows through su_jobs_run_system_chunked (VM tier) or
 * su_nv_run_system_chunked (native tier): the same canonical chunks on sliced column views.
 * chunk_fault is a test seam (NULL outside tests) that fails one chunk with SU_E_CANDIDATE_FAILED.
 * Tick workers stay opt-in: the default (1) is the serial path. */
typedef struct SuSchedTickOpts {
    uint32_t workers;          /* 1..SU_JOBS_MAX_WORKERS */
    uint64_t chunk_min_rows;   /* chunked execution only when rows >= this */
    SuJobsFault chunk_fault;   /* test seam, may be NULL */
    void *chunk_ctx;
    /* Test seam (M2-00 audit blocker 1): nonzero forces the chunk completion order of every entity system
     * in every tick to a seeded permutation (su_jobs_pool_run order). The merge must not depend on it. */
    int seeded_completion;
    uint64_t completion_seed;
} SuSchedTickOpts;

void su_sched_init(SuSchedule *s);
/* Destroys every context and module, and frees the field table. */
void su_sched_free(SuSchedule *s);
/* Admission cap of s (SU_SCHED_DEFAULT_SYSTEMS unless set). */
uint32_t su_sched_max_systems(const SuSchedule *s);
/* Sets the admission cap: 1..SU_SCHED_MAX_SYSTEMS and at least the current count, else SU_E_INVALID_ARGUMENT. */
uint32_t su_sched_set_max_systems(SuSchedule *s, uint32_t max_systems);
/* Declares the world schema independently of the systems (issue 144). Only on an empty schedule, at most once.
 * lanes (n entries, 1..SU_LIMIT_FIELDS) are storage lanes: type SU_TYPE_U32, value_type SU_TYPE_U32, I32, I64 or
 * Q32, unique IDs and names (1..SU_WORLD_NAME_MAX bytes); access is ignored. The schedule's schema_id,
 * schema_version and layout_generation (both >= 1) become the declared ones, and every later su_sched_add* must match
 * them (SU_E_SCHEMA_MISMATCH). su_sched_finalize then starts from the declared lanes (access 0) and refuses a system
 * field that is not one of them, or that disagrees with it in name, storage or value type (SU_E_SCHEMA_MISMATCH). Lanes
 * no system binds stay in the table with access 0. SU_E_INVALID_ARGUMENT for a malformed table, SU_E_RESOURCE_LIMIT
 * when memory runs out. */
uint32_t su_sched_declare_schema(SuSchedule *s, const char *schema_id, uint32_t schema_version, uint32_t gen,
                                 const SuSchedField *lanes, uint32_t n);
/* As su_sched_declare_schema for any table (issue 140). table 0 is exactly su_sched_declare_schema. A table must
 * be declared before its first entry when it is not table 0 (its schema cannot be derived from nothing when the
 * table has no systems); declaring it later is SU_E_INVALID_ARGUMENT. table_count grows to table + 1.
 * SU_E_RESOURCE_LIMIT when table >= SU_SCHED_MAX_TABLES or memory runs out. */
uint32_t su_sched_declare_table(SuSchedule *s, uint32_t table, const char *schema_id, uint32_t schema_version,
                                uint32_t gen, const SuSchedField *lanes, uint32_t n);
/* Tables the schedule has: 1 unless su_sched_declare_table / su_sched_add_table named a later one. */
uint32_t su_sched_table_count(const SuSchedule *s);
/* The table's union field table (built by su_sched_finalize; table 0 is the schedule's own). NULL before finalize. */
const SuSchedField *su_sched_table_fields(const SuSchedule *s, uint32_t table, uint32_t *count);

/* Appends a system. Takes ownership of mod on SU_OK only. Fails with
 * SU_E_SCHEMA_MISMATCH when query, schema_version or layout_generation differ from the
 * entries already present, SU_E_INVALID_ARGUMENT for a duplicate system_id, and
 * SU_E_RESOURCE_LIMIT when the schedule is full (su_sched_max_systems) or the VM context cannot be created. */
uint32_t su_sched_add(SuSchedule *s, SuLirModule *mod, uint32_t schema_version, uint32_t gen,
                      uint64_t txid, uint64_t system_rev, uint64_t tick);
/* As su_sched_add for a table other than 0 (issue 140): the module's query, schema_version and generation must
 * equal that table's declared schema. table 0 is exactly su_sched_add. */
uint32_t su_sched_add_table(SuSchedule *s, uint32_t table, SuLirModule *mod, uint32_t schema_version, uint32_t gen,
                            uint64_t txid, uint64_t system_rev, uint64_t tick);
/* Appends a host entry (M3-04a, section 3.1). decl is the declaration module built for d by
 * su_host_decl_build (or su_host_load); it must have no instructions and must match d in system ID,
 * query and field table, else SU_E_SCHEMA_MISMATCH (SU_E_INVALID_ARGUMENT for a malformed descriptor
 * or declaration). Schema and duplicate checks are as su_sched_add. The entry takes ownership of
 * decl on SU_OK only and never creates a VM context (ctx stays NULL). */
uint32_t su_sched_add_host(SuSchedule *s, const SuHostOpDesc *d, SuLirModule *decl, uint32_t schema_version,
                           uint32_t gen, uint64_t txid, uint64_t system_rev, uint64_t tick);
/* As su_sched_add_host for a declaration from su_host_load_bound. bind (d->field_count entries, the world field
 * ID of each descriptor field) may be NULL for an unbound declaration, which is then exactly su_sched_add_host.
 * With bind, the declaration must carry one lane per descriptor lane under bind's IDs with the descriptor's type and
 * access (else SU_E_SCHEMA_MISMATCH); the schedule schema is the declaration's query, and run passes the operator
 * the world's columns under the descriptor's field IDs. The entry copies bind. */
uint32_t su_sched_add_host_bound(SuSchedule *s, const SuHostOpDesc *d, SuLirModule *decl, const uint32_t *bind,
                                 uint32_t schema_version, uint32_t gen, uint64_t txid, uint64_t system_rev,
                                 uint64_t tick);
/* As su_sched_add_host and su_sched_add_host_bound for a table other than 0 (issue 140); table 0 is exactly the
 * calls above. The declaration must match the table's declared schema. */
uint32_t su_sched_add_host_table(SuSchedule *s, uint32_t table, const SuHostOpDesc *d, SuLirModule *decl,
                                 uint32_t schema_version, uint32_t gen, uint64_t txid, uint64_t system_rev,
                                 uint64_t tick);
uint32_t su_sched_add_host_bound_table(SuSchedule *s, uint32_t table, const SuHostOpDesc *d, SuLirModule *decl,
                                       const uint32_t *bind, uint32_t schema_version, uint32_t gen, uint64_t txid,
                                       uint64_t system_rev, uint64_t tick);
/* Gives host entry idx its own operator scratch (2026-10-18, in-process host API): run receives inst instead of
 * the descriptor's static host_ctx, so worlds in one process do not share operator state. The entry owns inst
 * and releases it with free_fn (may be NULL) when it is destroyed or replaced by another instance.
 * SU_E_INVALID_ARGUMENT when idx is not a host entry or inst is NULL. */
uint32_t su_sched_set_host_instance(SuSchedule *s, uint32_t idx, void *inst, void (*free_fn)(void *inst));
/* Declares that host entry idx appends events (issue 172): cap is its declared per-tick cap and drain returns the
 * records of the instance's last run (SuHostOpEvents). Set at world creation, before the first tick; the entry is
 * then run through the entity tick, so its records join the log in schedule order with the IR systems' events and
 * count toward the per-tick event cap. SU_E_INVALID_ARGUMENT when idx is not a host entry, cap is 0 or drain is
 * NULL. A host entry without this call keeps the plain path (no events, no entity runtime needed). */
uint32_t su_sched_set_host_events(SuSchedule *s, uint32_t idx, uint32_t cap, SuHostEventDrain drain);
/* Binds host entry idx to a target table (issue 140): the entry's operator reads its descriptor's target lanes from
 * table target_table, whose local slot 0 is world slot target_base and which has target_rows rows; bind holds the
 * world field ID of each descriptor target lane, in descriptor order (copied). Allocates the per-run alive and
 * generation views of the target table once, here (never in a tick). Set at world creation, before the first tick.
 * SU_E_INVALID_ARGUMENT when idx is not a host entry, target_table is out of range or bind is NULL,
 * SU_E_RESOURCE_LIMIT when the views cannot be allocated. */
uint32_t su_sched_set_host_target(SuSchedule *s, uint32_t idx, uint32_t target_table, uint64_t own_base,
                                  uint64_t target_base, uint64_t target_rows, const uint32_t *bind);
/* Builds the union field table from the current entries. Conflicting ID/name/type for
 * one field is SU_E_SCHEMA_MISMATCH. Call after the last su_sched_add. */
uint32_t su_sched_finalize(SuSchedule *s);
/* After su_sched_finalize fails with SU_E_SCHEMA_MISMATCH: writes a message naming the first two systems that
 * disagree on a field (ID, name, storage or value type), with a hint when one side is a lane of a 64-bit field
 * ("x.lo"/"x.hi": an IR 0.3 i64/q32 field "x" at ID J binds lanes "x.lo" at J and "x.hi" at J + 1). Writes an
 * empty string when no disagreement is found. */
void su_sched_explain_mismatch(const SuSchedule *s, char *msg, size_t cap);
/* As su_sched_explain_mismatch; *system receives the index of the system the message is about when the schema is
 * declared (a system disagreeing with the declared schema), else UINT32_MAX. */
void su_sched_explain_mismatch_ex(const SuSchedule *s, char *msg, size_t cap, uint32_t *system);
/* Index of the entry with this system_id, or -1. */
int su_sched_find(const SuSchedule *s, const char *system_id);

/* Checks that a verified module can replace an entry of this schedule without changing
 * the world: same query, schema_version and layout_generation, and every field the
 * module binds exists in the world table with the same ID, name and type, with access
 * contained in the world's access. Returns SU_OK or SU_E_SCHEMA_MISMATCH and writes the
 * reason into why. */
uint32_t su_sched_check_candidate(const SuSchedule *s, const SuLirModule *m, uint32_t schema_version,
                                  uint32_t gen, char *why, size_t cap);

/* Runs `ticks` complete ticks over the world: begin, every system in order, publish.
 * On failure the open tick is aborted (committed root unchanged), *failed_index is the
 * failing system (UINT32_MAX for begin/publish), and *done counts published ticks. */
uint32_t su_sched_run_ticks(SuWorld *w, SuSchedule *s, uint64_t ticks, SuSchedFault fault,
                            void *fault_ctx, uint64_t *done, uint32_t *failed_index);
/* As su_sched_run_ticks, with the tick options. opt == NULL means the serial path. The result
 * is canonical for every workers value: chunk boundaries depend only on the row count. */
uint32_t su_sched_run_ticks_opt(SuWorld *w, SuSchedule *s, uint64_t ticks, SuSchedFault fault,
                                void *fault_ctx, const SuSchedTickOpts *opt, uint64_t *done,
                                uint32_t *failed_index);
/* As su_sched_run_ticks_opt for a world with several tables (issue 140): ws[t] is table t's world, nw =
 * su_sched_table_count. Each entry runs on its table, and every table that has at least one entry is begun and
 * published once per tick; a failure aborts every open table. nw == 1 is exactly su_sched_run_ticks_opt. A
 * schedule with an entity-operations system needs nw == 1 (SU_E_CAPABILITY_DENIED otherwise): the entity tick
 * owns one table's chunk cache and entity table in this version. */
uint32_t su_sched_run_ticks_tables(SuWorld *const *ws, uint32_t nw, SuSchedule *s, uint64_t ticks, SuSchedFault fault,
                                   void *fault_ctx, const SuSchedTickOpts *opt, uint64_t *done,
                                   uint32_t *failed_index);

/* Enables entity state for this schedule: an event log of event_log_max records and per-tick caps.
 * Required before a schedule with uses_entity_ops systems can run (SU_E_INVALID_ARGUMENT otherwise).
 * Replaces an existing entity runtime (its log is discarded; callers enable once at creation). */
uint32_t su_sched_enable_entities(SuSchedule *s, uint64_t max_struct_tick, uint64_t max_events_tick,
                                  uint64_t event_log_max);
/* Installs an entity runtime built elsewhere (snapshot restore). Takes ownership of rt. */
uint32_t su_sched_adopt_entities(SuSchedule *s, SuEntRt *rt);
/* Runs one system of the schedule on the serial or chunked non-entity path (M0/M1 semantics). */
uint32_t su_sched_run_system(SuWorld *w, SuSchedule *s, uint32_t i, const SuSchedTickOpts *opt);
/* As su_sched_run_system; a host entry with events (su_sched_set_host_events) also hands back the records its run
 * appended (issue 172). ev->count is 0 for every other entry, and on failure. */
uint32_t su_sched_run_system_events(SuWorld *w, SuSchedule *s, uint32_t i, const SuSchedTickOpts *opt,
                                    SuHostOpEvents *ev);

/* Swaps entry idx with *fresh (ownership of its module and context moves into the
 * schedule) and returns the replaced entry in *old for the caller to destroy. */
void su_sched_swap(SuSchedule *s, uint32_t idx, SuSysEntry *fresh, SuSysEntry *old);
/* Destroys a standalone entry's context and module. Releases its native kernel, if any. */
void su_sched_entry_destroy(SuSysEntry *e);

#endif
