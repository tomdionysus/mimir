# Mimir - Active Work

Last updated: 2026-12-10. `COMPLETED.md` is the record, with gate counts. The
design is `TODO/2026-11-15-mimir-design.md`: the maintainer's rulings (1 to
44), the two classes of command, agreement in Dannan, durability, and the
order of the stages. The audits of 2026-12-07 (crypto, IoC, linking, and the
plan against its dependencies) are `TODO/2026-12-07-audits.md`.

## Resume here

- **Released and running (2026-12-08):** 0.2.0 is tagged, published by the
  maintainer, and runs on live-a, live-b and live-c (COMPLETED.md).
- **The hosted site's only copy is on the live nodes (2026-12-10).** Its DNS
  has moved; tomcully.com's store is in memory on live-a to live-c, and the
  last copy on disk is the site's own dump of 2026-12-08. The site's session
  is asked to restart no more than one node at a time. A read-only export of
  the site's keys (SCAN and a read of each, into a file under `build/`, never
  uploaded) is approved by the maintainer, now and again just before the
  upgrade. Taken 2026-12-10 from live-a, read-only (SCAN, TYPE, PTTL,
  DUMP and a read by type, run on the node against loopback 6390): 125
  keys, 73 strings, 34 sets, 18 sorted sets, in `build/export/` (ignored by
  git, mode 600) with its reader `build/export/read_store.py`.
- **Next: Dagda's DurableStore, built by Dagda straight after 0.8.3 (the
  maintainer, 2026-12-10; order confirmed by the coordinating session).** It
  takes MemoryStore's place in `Space`, and checkpoints go. Dagda has
  taken Mimir's additions (2026-12-10): `fresh`, default false; a slot's
  names in pages, resumable, values within a byte bound; the small-value
  bound as an option. After a failed sync it refuses every keep and is not
  ready until reopened. Each keep costs one fsync for now, and a large keep
  holds up small ones, because Dannan serves one request at a time per
  space; Dagda has raised it there. Work for Mimir then: `Space` and
  `Agreements` off `MemoryStore::each_held`/`set_ready`, and Dannan's
  agreement suite and Mimir's cluster suite run against the new store.
- **In progress: checkpoints, 0.3.0, the stopgap (the maintainer, 2026-12-08,
  "Checkpoints now"; kept on 2026-12-10 until DurableStore lands).** On
  `feature/checkpoints` at a21b02b; the design is
  `TODO/2026-12-08-checkpoints.md`. Develop on Dagda 0.8.2. The final gate
  waits for Dagda's next debs: 0.8.3's package build failed the test of its
  own fix (convergence after a long split), cause unknown, and the fixed
  version may be 0.8.4. Nothing is built against the 0.8.3 tag; the
  coordinating session says when debs are staged (2026-12-10). Done: the codec, the
  Checkpointer and its Dagda adapter, the root and package (custody sealed
  by postinst), and the restore path (40 tests on node-a and a one-node
  restart smoke). Next, in order:
  1. Design tests 1 and 3 to 8 are written and run
     (`mimir/test/cluster_persistence_test.cpp`; Dagda 0.8.2, Dannan 0.14.1,
     2026-12-10): nine of ten pass, over two runs (logs
     `/root/mimir-work/dev/persist-1.log` on node-b, `persist-2.log` on
     node-a). Not committed: `TwoNodesCatchUpFromTheOneStillReady` fails, and
     is to be rewritten for 1d. To explain: on node-b
     `OneNodeCatchesUpFromItsPeersAndReadsNoCheckpoint` took 242 s, and
     `TheNewestOfEachNameWins...`, 3.4 s on node-a, was unfinished after some
     45 s; contention with another job on the same cores is possible, not shown.
     The next full run on cores of our own says which.
  1a. The value cap (the coordinating session, 2026-12-10: settle it in
     0.3.0). The code accepts 512 MiB (`mimir/cluster/register.cpp`), the
     ruling is 256 MiB. Dannan, from reading and not from a run: at the
     default `SessionLimits` an accept over 120 MiB is never sent, and the
     change answers "not committed within the deadline". Dannan advises
     about 8 MiB at most. Both `ClusterValueSize` tests pass (121 MiB, and
     16 values of 10 MiB in one shard), but they prove nothing about this:
     Dannan's simulated network does not apply the session limits. Next: a
     real three-node cluster on loopback in the dev container, made as
     `tools/differential.sh` makes its own, writing values of 8, 64, 100 and
     121 MiB with `valkey-cli -x`, then restarting one node over a shard past
     120 MiB. Then the cap is the maintainer's to change (AskUserQuestion):
     recommend lowering it, with a clear refusal. It bounds the encoded
     record, not the argument (`SET k v GET` keeps the old value as its
     reply). Put Dagda's 16 MiB largest object to the maintainer with it:
     a shard above that is not checkpointed in 0.3.0. The largest of the
     125 exported entries is under 34 KB.
  1b. `LLMS.yaml` in the repository root, committed with 0.3.0 (Standing
     orders), following the coordinating session's
     `build/llms-yaml-order.md`: linked from README.md, checked against the
     released schema on the Mac only, never in CMake, the suite or the
     package; then three short answers to the format's own session. It must be
     detailed (the maintainer, 2026-12-10), and the coordinating session
     reads it before the tag. Drafted 2026-12-10; before it is committed,
     check its persistence claims against the tests and add the value cap
     once ruled. It refers and does not contain (the maintainer,
     2026-12-10): one entry per contract, a conformance note of a sentence.
     Gap found: no document lists command by command what is covered,
     changed and refused against Valkey 8.1.1. Write
     `docs/compatibility.md` from the command table and the rulings, and
     point the manifest and the README's Limits at it.
  1c. README Limits and `docs/overview.md` are reworded in the tree, not
     committed: Limits is to follow 1d to 1g (the operator step for two lost
     nodes; a shard over 16 MiB is skipped and counted, the rest kept).
  1d. **Two of three nodes losing their memory while the third runs leaves
     the cluster stuck** (proven: not caught up after 60 s). By reading
     (2026-12-10), restarting the third does not free the other two either:
     once `Agreements::recover` has seen a ready peer, its `retry` goes back
     to `recover_shard` and never to `probe`. Fix: with a restore given,
     `retry` probes again. Dannan's answer (from reading, not tested): a
     merge beside the running third node is unsafe, so the operator stops it
     cleanly and starts it again, and all three restore. Test first: rewrite
     `TwoNodesCatchUpFromTheOneStillReady` so that the two wait, then the
     third restarts and every key it held is on all three. Document the step.
     For the maintainer: a write committed on the two lost nodes alone, after
     their last checkpoints, is lost though it was acknowledged.
  1e. **A clean stop takes no final checkpoint** (found by reading). Design,
     Dannan's order (2026-12-10, from reading 0.14.1, the same in 0.15.0):
     - `Space::close(done)`: in `Space::Marked`, under one mutex, keeps are
       refused from now on (`Kept{}`, `need_whole` empty, posted, never
       inline), `ready()` is false and `caught_up()` goes no further; `done`
       is posted once every keep already admitted has ended. The inner store
       stays ready, so the `shard_names` answer still says ready and no other
       node restores before this one's last checkpoint: keep it so.
     - `Checkpointer::finish(done)`: after any turn in flight, one last turn,
       then closed; `done` gets a `CheckpointsWritten`.
     - `tools/mimir_node.cpp` and the persistence fixture's `down()`: the
       restorer stopped, the space closed, the last turn, within a bound;
       then Dagda, then Dannan. A failed or late last turn is logged as an
       error: this stop was not clean.
     The last node of a whole-cluster stop cannot keep its checkpoint on a
     majority; no committed write depends on it, the others having kept
     theirs after they stopped voting.
  1g. **A restored node votes before the others have merged** (found by
     reading 2026-12-10, not yet proven): `finish_recovery` calls
     `set_ready()` as soon as its own restore ends, against Dannan's
     condition. A node that has not yet asked then sees it ready, tries to
     catch up from it alone, and is stuck as in 1d. Fix: a node whose merge is
     kept answers `restored` instead of `not_ready`, and votes once every
     other member answers `restored` or any answers ready (a ready one saw
     all of them restored). `restored` counts as not ready for the choice to
     restore. A silent member is waited for. Test first: node 2's checkpoint
     reads held back, and nodes 0 and 1 must not become ready. Tell Dannan
     the rule and ask for a check of it.
  Next, in order: 1g and 1d together (one change to `agreements.cpp`), then
  1e, all tests first in `mimir/test/cluster_persistence_test.cpp` (needs two
  cores; the warm tree is on node-a), then 1a's probe.
  2. Measure memory under the 1 GiB cap; tell the maintainer of Dagda's
     16 MiB largest object, the bound on one shard's checkpoint (told
     2026-12-09).
  3. On Dagda 0.8.3: the gate, sanitizers and fuzzing once, squash onto
     develop, release 0.3.0 (the maintainer publishes the debs). Never
     install 0.8.3 on a build server's host until the coordinating session
     lifts its hold (Lugh's and Ilmarinen's builds need 0.8.2 there); unpack
     its debs under `/root/mimir-work` or inside the throwaway container.
  4. Export the site's keys again, then upgrade live-a to live-c one at a
     time; prove a whole-cluster restart keeps the keys; tell the hosted site
     and the coordinating session.
- Settled (the coordinating session, 2026-12-08): another session's
  install moved dannan-tools on all three nodes from 0.12.4 to 0.14.1. Mimir
  does nothing about it; the coordinating session takes it up with that
  session. The coordinating session has accepted the install.
- **Multi-key writes (the maintainer, 2026-12-08, "Both"):** a hosted site's
  sign-in, a MULTI writing two keys, met ruling 35's refusal on the cluster.
  The site moves to single-key writes now, and Dannan resumes atomic commit
  (its item 26) so Mimir can lift the limit. Both sessions have been told.
  The maintainer then confirmed directly to Dannan: atomic commit across
  replica sets and node admission over `transfer()` both land in Dannan
  0.15.0, atomic commit after the partition work; the Registers slot
  function is in 0.16.0. Dannan is still paused on the coordinating
  session's order. Its API shape for atomic commit comes to Mimir before it
  is built. Mimir takes `transact()` at the 0.15.0 repin, with the audit's
  removals. The site's session is to be told then: it runs with a setting
  that sends a batch as single-key writes in order, with no MULTI or
  scripts, and removes it when Mimir takes atomic commit.
- The dependency audit is done (`TODO/2026-12-08-dependency-audit.md`); its
  removals wait for Dannan 0.15.0 (Decisions).
- **Stopped otherwise** (the maintainer, 2026-12-07: "Sync, update your
  dependencies, then stop"): nothing under "Stopped work" starts without the
  maintainer's word; persistence is the one exception. `develop` builds on
  Dannan 0.14.1 from its debs and Boost 1.92.0; `feature/checkpoints`
  also links Dagda 0.8.2.
  The last release is 0.2.0.
- Settled (the coordinating session, 2026-12-07): the registrar's nodes are
  three clusters of one, none naming node-d, so nothing was retired; "not
  one cluster" is recorded by the coordinating session as a later finding.

## Standing orders

- Every project keeps an `LLMS.yaml` in its repository root, written from
  its own session's knowledge and committed with its next release (the
  maintainer, through the coordinating session, 2026-12-10). A schema
  improvement found on the way goes to the format's own session with what it
  is, a real example and who would use it; until the maintainer has reviewed
  it, such a field begins with `x-`. No work waits for the answer.

## Decisions

- **An oversized shard is skipped, not fatal (2026-12-10).** A shard whose
  checkpoint is past Dagda's largest object is left out of the turn, logged
  once and counted in INFO (`mimir_checkpoint_too_large_shards`), and tried
  again when it next changes. Why: refusing the turn stopped every other
  shard's checkpoints for good. The size is compared before the write, so any
  other refusal still fails the turn.
- **The restore rule stays: every member not ready (Dannan, 2026-12-10).**
  With a majority lost and one node still ready, the operator restarts that
  node too. Why: the lost promises cannot be rebuilt while a proposer from
  before may still be running, so a merge beside a running node could undo a
  committed write. A merge without the restart would need nodes to stand
  down in a running process, which Dannan lacks; not asked for.

- **DurableStore's shape, as Mimir answered it (2026-12-10).** Values to
  256 MiB, over 4 MiB split into chunks under one commit frame: agreed, as
  it keeps the ruling. Mimir asked that a store with no files is not ready
  unless the host says the space is new. Why: a node upgraded from the
  memory store has voted before, and an empty store that votes at once could
  help commit two values for one name.

- **basemind stays at 0.26.0 (the coordinating session, 2026-12-10)**: 0.34.0
  has no build for this machine. Use its command line while the session's
  tools do not load.

- **The durable store is Dagda's, built next (the maintainer, 2026-12-10:
  "You need to implement the Dagda based store, not just silly checkpoints,
  ASAP"; then "Dagda builds it next" and "Ship 0.3.0 as the stopgap").**
  Dagda builds `DurableStore` to its agreed design ahead of its other work;
  Mimir neither writes it nor keeps a store of its own (the stack's rule 3),
  and ships checkpoints in 0.3.0 meanwhile because the site's only copy is
  in memory now. Why: ruling 43 puts persistence in Dagda, and checkpoints
  lose the last second's writes.

- **Key custody is sealed by the package (the maintainer, 2026-12-08:
  "postinst seals it").** Dagda refuses a node without Dannan key custody.
  The postinst makes a random 32-byte root, if none is sealed yet, and
  seals it with `systemd-creds encrypt` (the host key, or the TPM where
  there is one) into `/etc/credstore.encrypted/mimir-custody`, never on
  disk in clear. The unit loads it with `LoadCredentialEncrypted`, and
  mimir-node adopts it (`KeyCustody::adopt`) on the first start that finds
  no custody. Why: the live nodes upgrade with the package alone, with no
  hand step, and the root is never kept in clear.

- **Mimir's checkpoints live in its own Dagda domain, under
  `/var/lib/mimir/data` (2026-12-08).** The domain "mimir" takes its id and
  storage key from the cluster key under `mimir/domain/v1` and
  `mimir/storage/v1`, as Lugh's does, not Dagda's shared domain v1 key; the
  pool is `/var/lib/mimir/data` because Dagda's own state is
  `<cluster.state>/dagda`. Why: a hosted system's data is readable only
  with its own key, and the two directories must not collide.

- **A shard is marked on every keep, and the sweep is dropped
  (2026-12-08).** Space serves the agreement a store that marks a shard
  changed whenever the acceptor keeps anything in it, so every accept this
  node makes is checkpointed, whoever proposed it. Why: the design's
  marking on commits and notices missed accepts whose notice was lost and
  needed a minute's sweep to find them; marking at the keep misses nothing
  and costs one set insert.

- **The Checkpointer writes through a port (2026-12-08).** `CheckpointStore`
  stands between the Checkpointer and Dagda, with a Dagda adapter and a
  test fake, rather than the Checkpointer taking Dagda's `Context`. Why: the
  IoC rule (ports for everything outside the process), and the
  Checkpointer's tests then need no Dagda cluster.

- **Restore needs every member (Dannan's answer, 2026-12-08).** A node
  restores from checkpoints only when every genesis member answers not
  ready. With a silent member that kept its state, a restored cluster could
  later lose a newer write to that member's older one. A silent member
  therefore blocks the restore until the operator retires it and wipes
  it. Writes acknowledged after a shard's newest checkpoint are lost, the
  interim's recovery point.

- **Persistence now, by checkpoints to Dagda (the maintainer, 2026-12-08:
  "It needs done, now"; then "Checkpoints now").** Mimir 0.3.0 links Dagda
  0.8.2. Each node checkpoints its shards to Dagda Objects at `replicated`,
  with the head in a Dagda register, within about a second of a change.
  After a whole-cluster loss it restores the newest checkpoints, losing at
  most the last second. DurableStore replaces it, as ruling 43's stage 5
  (brought forward on 2026-12-10, above). Why: 0.2.0 loses everything when
  two nodes go down together. The development stop is lifted
  for this work only.

The maintainer's standing orders, relayed by the coordinating session on
2026-12-07, binding on every later session:

- **Stop after the dependency update.** Why: the maintainer's word; Mimir
  does not continue normal development.
- **P0: all cryptography moves to post-quantum algorithms behind IoC ports**,
  so RSA or ECC and PQ implementations swap without the rest of the system
  knowing. The existing RSA and ECC code stays; no RSA in anything run or
  served. Mimir's P0 work comes with Dannan 0.15.0 (its Suite) and is not
  started before. The inventory is in the audits.
- **IoC by plain code** is an absolute rule: constructor injection of
  interfaces or functions, one composition root wiring by hand, ports with
  fakes for everything outside the process, and an IoC check test. Mimir's
  own allowance of the io context as a process global yields to it when work
  resumes.
- **Membership is Dannan's and Dagda's** (the maintainer, 2026-12-08:
  "membership should be handled by dannan and dagda"). Mimir builds no
  membership of its own: nodes joining and leaving, which nodes hold a slot,
  and moving slots between replica sets are Dannan's roster, placement and
  `transfer()`, with what persists in Dagda. Mimir only follows the replica
  set Dannan names for a slot. A node joins a Mimir cluster when Dannan's
  placement by transfer lands (unscheduled in Dannan); until then a cluster
  is its founding nodes. Why: the stack's rule 3, one owner for each piece.
- **The audit's rulings** (the maintainer, 2026-12-08, on
  `TODO/2026-12-08-dependency-audit.md`):
  - Mimir drops what Dannan already provides (operation ids, the applied
    list, commit notices, restart catch-up, the node program and settings)
    **with the move to Dannan 0.15.0**, when the root changes anyway. Why:
    one break of the settings and the root, not two.
  - **Values are capped at 256 MiB** (proto-max-bulk-len), a documented
    difference from Valkey's 512 MB, so Dagda's DurableStore holds values
    whole and no value-less form is asked of it. Applied with stage 5's
    work, or sooner if the code is touched.
  - **Admitting a node is Dannan's, as a thin policy**: Dannan's placement
    calls `Agreement::transfer()` for each slot whose set changes, new
    acceptors caught up first; proposers keep a slot's recorded set until
    then. Not the larger staged item 6. Mimir only follows the set.
- **Dannan 0.15.0 is a whole-cluster restart** (the coordinating session,
  2026-12-08): wire version 3 only (X25519MLKEM768 through the Suite,
  ML-DSA-65 node keys and certificates, no classical path), refusing
  version 2 both ways. Mimir's repin restarts every node of a cluster
  together with new ML-DSA-65 certificates; 0.2.0 stays on 0.14.1 until then.
- **The update's gate** (the coordinating session, 2026-12-07): one cold
  release build and suite on a build server, no sanitizers; the mimir.service
  deployment left as it is. Why: the mission is the repin only.
- **Linking**: dependencies by `find_package` against the apt -dev debs;
  never FetchContent or copied sources, and no CI clones. Sanitizer builds
  use sanitized debs only (Dannan's in the release after 0.15.0, Dagda's in
  0.9.0); until then they build the siblings from a local source tree.
- **No hosted CI; arm64 only.** Gates run on the build servers.
- **Forge mirror**: push to forge after each push to origin, branch by
  branch; never `--mirror`, `--all`, force, or refs/remotes.
- **Tags**: a minor or patch release is tagged as soon as its full gate
  passes; a major bump is the maintainer's. Debs are staged to the stack's
  apt incoming directory and the coordinating session told.
- **No dates or estimates** in plans or messages.
- **Fix root causes**, never mask them.
- **Cluster priority**: Dannan, Ilmarinen, Dagda, Manannan, Lir, Lugh, then
  the rest. Tir ML holds one core per build server.

## The plan against its dependencies (2026-12-07)

The full table is in the audits; the corrections it makes:

- Dannan 0.13.0 already gives the register layer (`agree::Registers`,
  `agree/operations.h`, `on_committed`, `Agreement::recover()`): Mimir's own
  operation ids, applied list, notice type 600 and catch-up are now
  workarounds, to move onto Dannan's when work resumes.
- Already in Dannan, not waited on: `listen::RateLimiter` (AUTH
  throttling), status readiness checks, `SimNodes::prepare`, the shared
  node settings, `run_node_program`, the HTTP core and the DNS client.
- Atomic commit across replica sets (`transact()`, Dannan item 26): in
  Dannan 0.15.0, after its crypto steps. Every multi-key write, the flushes
  and AthenaSIP's multi-key scripts wait on it (ruling 35).
- Dannan 0.15.0 also brings the Suite (the root builds
  `crypto::openssl::StandardSuite` and hands it to the node), custody v2
  (Mimir uses a cluster key file, no custody), HKDF-SHA384 for `derive()`
  (Mimir derives no node-local key: nothing to re-seal), and the end of
  `contract::steady_time_source()` overloads (Mimir's root then hands its
  clock to Database, the listeners and the connector).
- Unscheduled in Dannan: placement by transfer with replica sets whole and a
  slot count that changes (its third minor), and the peer-witnessed
  high-water mark (stage 4).
- Stage 5 waits on Dagda's DurableStore (brought forward 2026-12-10), whose design has dropped
  the value-less form agreed for Mimir (corrected 2026-12-08: D6 registers
  serve only the checkpoint heads; `TODO/2026-12-08-dependency-audit.md`).
- Lugh: principal events and status after its P8.1, unscheduled. The
  number tile with a sparkline and the monospace editor are owed by Lugh in
  @lugh/admin-ui, unscheduled; Mimir does not build its own.

## Stopped work (resumes only on the maintainer's word)

- **Stage 3 left**: routing (ruling 38, Routes::call, never MOVED);
  following the replica set Dannan's placement names for a slot (no
  membership of Mimir's own: see Decisions, 2026-12-08);
  change_deltas on a local base; cluster-wide keyspace commands (ruling 33);
  smaller gaps (a read-only script declaring its key counts as a write for
  WATCH; per-channel pub/sub interest; ACL SETUSER and DELUSER inside MULTI
  refused in a cluster; flushes, SWAPDB and SORT ... STORE name this node's
  view until the atomic commit); the registrar as one cluster.
- **Owed from stage 2**: MEMORY STATS; acllog-max-len fixed at 128; ACL
  DRYRUN's subcommand arity; INFO's latencystats section; the script time
  limits bind nothing until scripts can be interrupted.
- **The move onto Dannan's shared pieces**: the settings rule's flag names
  (`--listen-host`, `--listen-port`), `add_node_settings` and its
  `cluster.listen.*` names, `run_node_program`, RateLimiter, readiness
  checks, SimNodes' `prepare`, the register layer.
- **P0 and IoC** (after Dannan 0.15.0): the Suite's Hash and Entropy ports
  in place of `identity::sha256`, `sha1` and `random_bytes`; the clock,
  timers and random source handed in from the root; the root split from
  the settings reader; an IoC check test. The audits list each site.
- **Later stages**: 4, the merge class and the heal rule (the maintainer's
  `decided` for a merging write, asked when it starts); 5, persistence on
  Dagda's registers (ruling 43); 6, eviction, then the Lugh plugin.
- The dashboard, on Dannan's HTTP core and @lugh/admin-ui.
- AthenaSIP's redis:// driver: `lease` and `counter_add` run today; the
  call index and the presence scripts wait on the atomic commit
  (`Differential.AthenaSipScripts`).
- Until replica sets ship, Dannan's operator rule holds: never retire a
  genesis member while slots are still on genesis.

## What stage 3 rests on

Settled with Dannan (the record is in `COMPLETED.md`, "The Dannan 0.9.0
reviews"): agreement per slot (Valkey's CRC16 slot mapped onto the shard
count in contiguous ranges); a key's register named by database and key,
holding the DUMP payload, the absolute expiry, recent operation ids with
their replies, and a serial; every change repeatable by its operation id;
the store in memory, not ready after a restart until caught up; writes run
speculatively on a scratch keyspace with a fixed clock and seeded random
source; each node's keyspace is its committed view (ruling 32), reached by
commit notices; replicas are the genesis set until placement moves slots.

## How work is done

- No builds or test runs on the Mac. Builds run on the build servers under
  a claim: `claims_list`, `claim_take` with the cores the `-j` needs, `nice
  19`, `claim_release` the moment it ends; when none are free, `claim-board
  wait --any` in the background, never polling. No preferred server. node-d
  has 3 GB: `-j1`, no sanitizer builds there.
- Each run is a throwaway `debian:trixie` container on a build server,
  pinned to the claimed cores (`--cpuset-cpus`), with the stack's debs from
  its apt repository; a mode 777 mount; `--cap-add SYS_PTRACE --security-opt
  seccomp=unconfined` for the sanitizers.
- `tools/ci.sh` steps: check, release, clang, asan, tsan, coverage, client,
  client-asan, fuzz, package, tidy. `tools/differential.sh <build dir>` runs
  the differential against Valkey 8.1.1.
- Remote jobs run detached on the build server (`nohup` or `systemd-run`)
  with a log file there, so a closed session never ends them; the plan
  names the log.
- Sanitizers once per completed feature, before its squash. A gate runs
  once; a result that changes between runs is a defect to investigate.
- Features on `feature/<name>` off develop, squashed onto develop; documents
  and small fixes straight to develop. Check the tree's format
  (`clang-format-19 --dry-run -Werror`) before committing.
- A test node on a build server is stopped by its own PID, never `pkill`.
- ACL's table (`mimir/command/acl_table.inc`) is generated from Valkey
  8.1.1's COMMAND INFO by `build/acl-gen.py` (not in git).
- A release: docs rationalised, the debs built, the full gate once on the
  cluster, develop merged to main, tagged x.y.z, both pushed, the badge
  kept. Before a repin, read the dependency's changelog and "Adopting"
  notes and record what changed.

## Running: the claim board's registrar

- mimir.service on three build servers (node-a, node-b, node-c; node-d left
  the cluster on 2026-11-24), port 6390, each an independent cluster of one
  (no `cluster` section, its state in the unit's private /tmp), from the
  mimir 0.1.0 package with libdannan0.10 0.10.1. Users: `default off`,
  `registrar` (writes `node:*`), `reader` (reads); neither is granted MIMIR
  NODES or DBSIZE. Plaintext AUTH on the build servers' LAN. Passwords:
  `~/.claude/mimir-registrar.yaml`, never in the repository. Spec:
  `../stack-coordinator/TODO/2026-11-16-claim-board-registrar.md`.
- Do not touch mimir.service (the coordinating session, 2026-12-07). The
  deployment's own `/etc/mimir/config.yaml` and `secrets.yaml` are kept over
  the package's; never purge (the purge deletes `/etc/mimir`, the users with
  it). `build/registrar-check.sh` and `build/registrar-upgrade.sh` (not in
  git) check and upgrade it.
