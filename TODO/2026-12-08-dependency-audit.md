# Mimir - what Dannan and Dagda already do (audit of 2026-12-08)

Asked by the maintainer, 2026-12-08: "membership should be handled by dannan
and dagda" and "Likely you need an audit of what dannan and dagda actually do
now, there's likely a lot of functionality you can drop". Read against Dannan
0.14.1 (develop's code is the tag's) and Dagda 0.8.2 (its latest tag). Nothing
was changed in the code; every removal waits on the maintainer's word.

It corrects the audits of 2026-12-07 in three places: Mimir already keeps no
membership roster of its own (it reads Dannan's `nodes().active()`), no
acceptor store of its own (Space builds Dannan's `agree::MemoryStore`), and no
direct OpenSSL hashing (SHA-1 and SHA-256 are Dannan's). The duplication is in
the agreement wrapper and the node program, not in membership.

## Mimir can drop now, against Dannan 0.14.1 (about 500 to 560 lines)

| Mimir | Dannan 0.14.1 | Fit |
|---|---|---|
| `Agreements::operation_id()`, `cluster/agreements.cpp:222-233` | `Agreement::operation_id()`, `agree/operations.h:36` | Full |
| The applied list in `Record` (`cluster/register.h:48-65`, `register.cpp`) | `agree::AppliedWindow`, `operations.h:43-106` | Full; the horizon counts from the newest id noted, not the new one; a record format bump |
| `version_text`, `version_size` (`agreements.cpp:27-34`) | `version_of`, `ballot_of` | Full |
| Commit notice type 600 and `notify()` (`agreements.cpp:40-79, 309-328`) | `ServeOptions::on_committed`, `agree::Notice`, anti-entropy (`agreement.h:155-195`) | Full and better: notices are chained, gaps repaired. Dannan's inline ceiling is 16 KiB to Mimir's 64 KiB: larger records arrive without the value |
| Restart catch-up: type 601 `shard_names`, `Recovery` (`agreements.cpp:80-207`) | `Agreement::recover()` (`agreement.h:401-413`), `MemoryStore::caught_up()` | Full, and follows each slot's recorded set where Mimir's uses genesis only |
| `summary_of` (`register.cpp:119-122`) | `MemoryStore`'s default codec | Dead outside one test |
| The node program, `tools/mimir_node.cpp` (437 lines): settings reader, io threads, signals, drain, `--seconds`, `--version`, say lines, exit codes | `supervise::run_node_program` (`supervise/node_program.h:34-158`), documented for Mimir's `--init-state`, temporary state and SHUTDOWN | Nearly full; about 200 to 250 lines go |
| The cluster settings declared by hand (`mimir_node.cpp:110-119, 236-277`) | `config::add_node_settings`, `node_config` | Full, with renames: `cluster.listen` to `cluster.listen.address`, `cluster.port` to `cluster.listen.port`, `cluster.advertise` to `cluster.listen.advertise`. `cluster.genesis` and `cluster.shards` stay Mimir's |

Taking the program and the settings is a configuration break (the renames,
and the client listener's keys if it moves to Dannan's listener settings):
the README, the package's config and the manual page follow.

## Mimir lacks, and Dannan has

- `status::Readiness`: a "mimir" plane, ready when catch-up ends, drained on
  stop, adverted to peers so placement can see it. Today "caught up" is only
  a line on stdout.
- `listen::RateLimiter` and `listen::Limits`, for AUTH failures and
  connections per address.

## Mimir keeps

- Its own `change()`/`read()` wrapper: Dannan's `agree::Registers` slots by
  FNV-1a and its header sends a space with its own slots (Mimir's CRC16 hash
  tags) to `Agreement` directly. Two fixes owed in it: follow
  `Outcome::serving` (a set refusal) before replica sets ever move, and use
  `Changed::decline` in place of writing the current value back.
- The slot mapping (CRC16 onto contiguous shards), pub/sub's prefix cover on
  Dannan's notify channel, the never-started marker, `MIMIR NODES`' content.
- Not duplications but owed under IoC: `steady_clock::now()` in
  `cluster/fanout.cpp:86, 122`, `std::random_device` in Database.

## Dagda: Mimir never builds these

Mimir links no Dagda yet. Against the shape agreed with Dagda on 2026-11-20
(Dagda's `TODO/2026-11-20-dependants.md:44-80`, which Mimir's design no
longer matches):

- No acceptor log of its own (the design's node-local acceptor log): Dagda's
  `DurableStore`, planned for 0.11.0.
- No op log per shard, no "slice 4", no range form of retire: the agreed
  shape replaced them. The design's durability section and "What Mimir asks"
  table are stale.
- No snapshot store, chunk collector or manifest: checkpoints are Dagda
  Objects with Claims and a D6 register head keyed by node and shard; Dagda
  runs the collector.
- No repair, GC, drain or retire for anything stored in Dagda.
- No slot moves or resize of its own: Dannan's transfer, Dagda's data moves.

Dagda's leases and D6 registers do not serve locks: a lease may briefly have
two holders, and a register's expect is checked locally ("not a lock").
Agreement stays the only path for a command that must have one winner.

## Gaps to raise

1. **Dagda's DurableStore (0.11.0) has dropped the value-less form agreed for
   Mimir**, and bounds a value at 256 MiB where Mimir's go to 512 MB.
   Settled (the maintainer, 2026-12-08): Mimir caps values at 256 MiB, a
   documented difference from Valkey, and uses DurableStore holding values
   whole.
2. **Admitting a node to a running cluster.** Dannan's `Agreement::transfer()`
   already moves a slot between sets with both majorities fenced; nothing
   calls it when the roster changes. Following placement's live answer
   without transfer lets two disjoint majorities decide one key (two clients
   win one lock). Settled (the maintainer, 2026-12-08): Dannan's, as a thin
   policy that calls `transfer()` for each slot whose set changes, new
   acceptors caught up first. Dagda agreed it has no part in it.
3. Atomic commit across replica sets (`transact()`): Dannan 0.15.0, after
   its partition work, with node admission over `transfer()` (the
   maintainer to Dannan, 2026-12-08).
4. Dannan's notice ceiling: not a gap (Dannan, 2026-12-08). 16 KiB is only
   the default of `cluster.agree.notice_ceiling`; Mimir sets 65536 alike on
   every node when it takes Dannan's commit notices at the 0.15.0 repin.
5. `agree::Registers` taking a caller's slot function (an option defaulting
   to `slot_of`) would let Mimir drop its wrapper too. Dannan would take it
   only on the maintainer's word; until then Mimir calls `Agreement` with its
   own slot, as `registers.h` documents. Settled (the maintainer to Dannan,
   2026-12-08): Dannan 0.16.0; Mimir's wrapper goes then.
6. The cluster wire has no post-quantum hybrid (X25519 and AES-256-GCM, no
   RSA). Dannan 0.15.0 brings it (X25519MLKEM768, ML-DSA-65 certificates)
   as wire version 3 only, so the repin is a whole-cluster restart; the
   classical wire is accepted until then.

7. Clocks are required at 0.15.0 (Dannan, relayed by the coordinating
   session, 2026-12-08). `contract::steady_time_source()`,
   `system_wall_clock()` and every default that fell back to them are gone.
   - A constructor takes its clock after its last required parameter.
   - The options' clocks default to nullptr and throw `std::invalid_argument`
     when left so: ServerOptions, SessionOptions, SupervisorOptions,
     ResolverOptions, the HTTP server's, and fanout Hooks.
   - Membership is (self, dead_after, time, wall, known, ...); Readiness
     takes wall first.
   - Mimir's root builds SteadyTimeSource and SystemWallClock and hands them
     in. That also settles the `steady_clock::now()` owed in
     `cluster/fanout.cpp` under "Mimir keeps".

8. `Nodes::partition()` counts votes at 0.15.0 (Dannan 237b3f2, relayed by
   the coordinating session, 2026-12-08).
   - A member that drained, stopped cleanly, was stood down or passed
     `silent_vote_timeout` gives up its vote, so a clean stop of one peer
     reads whole, not minority.
   - `majority` keeps its meaning. The new fields are reading, voting,
     departed and draining. Dannan's guide is `docs/guide/membership.md`,
     "Votes" and "Partitions".
   - Mimir calls no `partition()` and reads no `majority` (checked
     2026-12-08). Its writes and strict reads rest on agreement's own
     majorities. The only partition in its tests is the simulator's network
     cut (`cluster_sim_test.cpp`), which is not Dannan's view. If a
     "minority side" signal is added (for READONLY-style refusals or
     Readiness), read `voting`, not a count of members.

The removals above wait for that repin (the maintainer, 2026-12-08: "With
Dannan 0.15.0"), so the settings and the root break once.
