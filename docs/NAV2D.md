<!-- SPDX-FileCopyrightText: 2026 admiraly -->
<!-- SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1 -->
# nav2d

Link `Sutekh::nav2d` and call `su_nav2d_register` before creating the world.
Add `profiles/nav2d/nav2d_flow.capsule.json` to its schedule. Assign
`capsule_table` to the mover table and `capsule_target_table` to a different
table for map features. The feature table may contain gameplay fields and
systems of its own. Bind its four navigation lanes by name, using u32 fields.
The mover schema and its lane IDs appear in the capsule.

| Table | Lanes | Meaning |
| --- | --- | --- |
| Movers | `nav_x`, `nav_y` | Cell coordinates from 0 to 255, with x increasing east and y increasing south |
| Movers | `nav_direction` | 0 for stop, then 1–8 clockwise from north, as defined in `sutekh/nav2d.h` |
| Movers | `nav_distance` | Remaining integer cost. A goal is 0. Blocked, unreachable or out-of-grid rows get `UINT32_MAX` and stop |
| Features | `nav_x`, `nav_y` | Cell to affect |
| Features | `nav_kind`, `nav_weight` | 1 for terrain, 2 for wall, 3 for goal. Terrain weights are clamped to 1–127 |

Empty cells have weight 1. The largest terrain weight wins among overlapping
terrain rows and walls override both terrain and goals. Dead rows, coordinates
outside the grid and unrecognized kinds have no effect. Spawn or despawn
feature rows for placement or removal, or write the feature fields through
tick inputs or an earlier system. The operator reads the host's working alive
and column views at its schedule position. The profile uses the serial operator
contract, so ordinary host worker-count changes do not change its behavior.

The cost of entering a cell is its weight multiplied by 10 for a cardinal step
or 14 for a diagonal step. Diagonals require both adjacent cardinal cells to be
passable. The lowest total cost to any enabled goal wins. Equal-cost first
steps select the lowest direction code. There is no occupancy from mover rows.

The first tick builds the field from all goals. Subsequent ticks compare the
effective map against the committed occupancy and weights. Edits invalidate
the changed cells, any neighboring cells with potentially changed diagonal
edges, and their dependent paths. A reverse Dijkstra search seeded from the
remaining boundary and invalidated goals repairs those paths and propagates
any improvements. Unchanged ticks only scan the map and look up each live
mover. A single edit can affect paths across the grid.

The profile declares one 393,216-byte state entry. Its reservation against
`SuHostWorldDesc.state_budget_bytes` is 1,572,916 bytes plus the engine state
header. The host separately preallocates 851,968 bytes of temporary scratch.
The entry stores occupancy, little-endian distances and directions, so
snapshots, replay keyframes and digests preserve the field. The Linux test
wraps allocations around steady and edited ticks after the host's lazy entity
cache warm-up.

Run `ctest --test-dir <build> -R '^nav2d$' -V` for the replay drill, the
incremental versus full rebuild comparison, and timings for steady ticks and
wall placement/removal on a 256×256 grid with 5,000 live movers.
