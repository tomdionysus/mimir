# Mimir - Active Work

Last updated: 2026-12-08. `COMPLETED.md` is the record, with gate counts. The
design is `TODO/2026-11-15-mimir-design.md`: the maintainer's rulings (1 to
44), the two classes of command, agreement in Dannan, durability, and the
order of the stages. The audits of 2026-12-07 (crypto, IoC, linking, and the
plan against its dependencies) are `TODO/2026-12-07-audits.md`.

## Resume here

- **Released and running (2026-12-08):** 0.2.0 is tagged, published by the
  maintainer, and runs on live-a, live-b and live-c (COMPLETED.md).
- **In progress: persistence, 0.3.0 (the maintainer, 2026-12-08, "It needs
  done, now", then "Checkpoints now").** On `feature/checkpoints`; the
  design is `TODO/2026-12-08-checkpoints.md` (committed, with Dagda's
  answer). Next, in order:
  1. Done: the codec (`mimir/cluster/checkpoint.h/.cpp`, 10 tests, the
     fuzz target `checkpoint_decode`), 206aa6d.
  2. The Checkpointer and the root. Done: Space marks a shard on every
     keep, the port `CheckpointStore`, `Checkpointer` (8 tests), the head
     and key codec, the Dagda adapter (85599da, 25 tests on node-a), then
     the root and package (this commit, 37 checkpoint, adapter and server
     tests pass on node-a): `persist.data`, `persist.limit` (1 GiB),
     `persist.interval`, `persist.credential`; custody adopted from the
     credential; Mimir's own Dagda domain (`store_domain.*`); `dagda::Node`
     with `OpenLater`, `open_store()` after start, stopped before Dannan;
     memory and admission set explicitly; INFO's Persistence lines. A
     single node smoke test in the dev image adopted custody, opened Dagda
     and wrote 257 checkpoints with no failure. The package: postinst seals
     `mimir-custody`, the unit loads it, `config.yaml` sets `persist.data
     /var/lib/mimir/data`, the man page documents it. Still to do here:
     measure memory under the 1 GiB cap before the install; tell the
     maintainer of Dagda's 16 MiB largest object, the bound on one shard's
     checkpoint.
  3. The restore path, as Dannan answered: only when every genesis member
     answers not ready (none silent), merged per name, one floor, whole
     values by `keep()`, then `set_ready()`. Done (40 tests on node-a, and
     a one-node restart smoke that read every value back): the port's `converge()` and `read_shard()`, with their
     Dagda adapter (fresh `caught_up` with a majority of peers compared,
     then `list_at` at that head); `merge_checkpoints` and `Restorer`
     (`mimir/cluster/restorer.*`, retries every second, never gives up);
     `Agreements::recover(done, restore)` probing every genesis member with
     `shard_names` first; the root wiring (peers = genesis/2, stopped before
     the Checkpointer); shared fakes in `mimir/test/checkpoint_fakes.h`.
     `recover()`'s probe of the other members is tested only by step 4's
     design tests.
  4. Design tests 1 and 3 to 8 on SimStore; the gate; sanitizers once;
     squash; release 0.3.0 (the maintainer publishes the debs); upgrade
     live-a to live-c one at a time; prove a whole-cluster restart keeps
     the 122 keys; tell the hosted site and the coordinating session.
  - The estimate given the maintainer: evening of 2026-12-09 at the
    earliest, more likely 2026-12-10, on Dannan's answer, Dagda's memory
    under the 1 GiB cap and free cores.
  - Nothing is lost yet: the hosted site's system of record is still its
    own Redis, and it moves to the nodes only once Mimir persists.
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

## Decisions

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
  most the last second. DurableStore (Dagda 0.11.0) makes it lossless later,
  as ruling 43's stage 5. Why: 0.2.0 loses everything when two nodes go down
  together, and DurableStore is weeks away. The development stop is lifted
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
- Stage 5 waits on Dagda's DurableStore (0.11.0), whose design has dropped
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
