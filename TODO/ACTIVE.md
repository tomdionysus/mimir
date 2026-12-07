# Mimir - Active Work

Last updated: 2026-12-07. `COMPLETED.md` is the record, with gate counts. The
design is `TODO/2026-11-15-mimir-design.md`: the maintainer's rulings (1 to
44), the two classes of command, agreement in Dannan, durability, and the
order of the stages. The audits of 2026-12-07 (crypto, IoC, linking, and the
plan against its dependencies) are `TODO/2026-12-07-audits.md`.

## Resume here

- **Development stops after the dependency update** (the maintainer,
  2026-12-07, relayed by the stack's coordinating session: "Sync, update
  your dependencies, then stop"). The 0.2.0 plan (flag renames, the move to
  `run_node_program`, a release) is cancelled; nothing below "Stopped work"
  is started without the maintainer's word.
- In progress, in order:
  1. Done: this plan cut to the current state; the forge remote set up and
     pushed (develop and main, tags 0.1.0 and 0.1.1).
  2. Done: NEED and OWE, and the audits, sent to the coordinating session.
  3. The repin, on `feature/dannan-0.14.1`: Dannan 0.14.1 from the apt
     debs by `find_package`, its version an overridable cache variable;
     Boost 1.92.0 as Dannan's config finds it; FetchContent, the CI clone of
     Dannan and the hosted CI workflows removed; debian/control on
     libdannan-dev 0.14.1. Build and the suite once on a build server, fix
     only what the repin breaks, by its cause; squash onto develop, push
     origin then forge. No release unless the repin needs one, and then
     only after asking the coordinating session. Dagda is not linked yet,
     so it is not repinned.
  4. Tell the coordinating session it is done, then stop.
- Open: whether node-d's place in the registrar is retired anywhere. Read
  2026-12-07: each registrar node is its own cluster of one, so no roster
  names node-d (see "Running"). Retire nothing until the coordinating
  session answers.

## Decisions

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
- Dagda 0.8.0 serves contract 8, `registers()` since 3: what stage 5
  needs is there.
- Lugh: principal events and status after its P8.1, unscheduled. The
  number tile with a sparkline and the monospace editor are owed by Lugh in
  @lugh/admin-ui, unscheduled; Mimir does not build its own.

## Stopped work (resumes only on the maintainer's word)

- **Stage 3 left**: routing (ruling 38, Routes::call, never MOVED);
  membership (slots moved by transfer, replicas from the slot's record);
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
