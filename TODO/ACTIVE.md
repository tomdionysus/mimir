# Mimir - Active Work

Last updated: 2026-12-11. `COMPLETED.md` is the record, with gate counts. The
design is `TODO/2026-11-15-mimir-design.md`: the maintainer's rulings (1 to
45), the two classes of command, agreement in Dannan, durability, and the
order of the stages. The audits of 2026-12-07 (crypto, IoC, linking, and the
plan against its dependencies) are `TODO/2026-12-07-audits.md`.

## Resume here

- **Released:** 0.2.1 (2026-12-11, `main` at 6aeeec5), the recovery fix, on
  apt for arm64 and amd64, signed by the maintainer. live-c and live-b run it
  since 2026-12-11; live-a still runs 0.2.0.
- **First: 0.2.2, a write retried late is never applied twice**, alone, before
  0.3.0. Worktree `build/wt-0.2.2`, branch `feature/applied-once` on 0.2.1's
  tag, pushed to both remotes at 124c8d1. The design is
  `2026-12-10-repeated-write-design.md`.
  1. Done: the tests, seen failing without the fix; the fix; the whole suite,
     475 passed, 0 failed, 34 skipped (the differential, run apart); the
     changelog, README, overview, version and `LLMS.yaml` (it passes the 0.8.0
     checker). The suite's first run found the fix reading the steady clock
     inside the span LATENCY HISTOGRAM times; it now reads it in `propose()`.
  2. **In progress: the gate**, each step once, at 151a14b, one claim a step
     (`build/gate-0.2.2.sh`, in `/root/mimir-work/gate-0.2.2` on node-a,
     node-b and node-c; results in `build/gate-results-0.2.2/`).

     | Step | Where | Result |
     |---|---|---|
     | fuzz, four targets, 300 s each | node-c | 31.0 million runs, no crash |
     | check, again at 9ad1a50 | node-a | passed, 126 files |
     | clang | node-a | failed at 9ad1a50: a shadowed name in `command_applied_once_test.cpp`, an error in clang only; mended |
     | release suite | node-a | 475 passed, 34 skipped, no warnings |
     | differential against Valkey | node-a | reply by reply 0.2.1's on one node (238 differing) and on three (237: the random `SPOP s` agreed by chance) |

     **Running since 2026-12-11 11:42Z: check, clang, tidy at 124c8d1**, container
     `mimir-gate-b` on node-a, cores 2 and 3, under a claim: read
     `results-b.txt` and `logs/`, copy them to `build/gate-results-0.2.2/lane-b`,
     remove the container, release the claim. Then asan; tsan; client;
     client-asan; package. The commits since 151a14b change `tools/ci.sh` (an
     empty list of files fails the check, the count is printed), one name in
     a test, and `deb.yml`, so the results above stand. clang-tidy passes on
     an empty match too: read in its log how many files it ran on.
     Dannan 0.14.2 is on apt: the gate script, `deb.yml` and the CI draft name
     `libdannan0.14` at the -dev package's version, or the install fails.
  3. Then the squash onto develop, `LLMS.yaml`'s path to the coordinating
     session, the merge to main, the tag (messages drafted in
     `build/release-0.2.2/`), the packages staged, the merged branch deleted
     from both remotes after a check; the maintainer is asked for the amd64
     run.
- **0.2.3, straight after 0.2.2 and alone (decided by the coordinating session,
  2026-12-11):** a plain read on a node catching up answers empty for a key the
  cluster holds, a wrong answer. While it catches up, a read naming keys takes
  the path `CLIENT STRICT ON` already has (`Database::read_strictly`, a
  majority), and a read that cannot (SCAN, KEYS, DBSIZE, RANDOMKEY, an EXEC
  that only reads, a script declaring no key) is refused with LOADING. Tests
  first, seen failing. The limit on one key moves to 0.2.4.
- **After 0.2.4, with a test first:** in a cluster MIGRATE answers OK even
  when the agreement to remove a moved key failed (a clock refused, no
  majority), so the key is left on both sides and the client is not told.
  Read from the code, not reproduced; older than 0.2.2.
- **Waits on others or on cores:**
  - 0.2.3's branch is `feature/catch-up-reads`, off `feature/applied-once`,
    in `build/wt-0.2.3`: five tests written in `cluster_space_test.cpp`, not
    committed, not run; to be seen failing (2 cores) before any fix. One is
    for a second fault, read in the code and not reproduced: a strict `XREAD
    BLOCK` that finds nothing is answered at once with no bytes
    (`Database::read_strictly` ignores `call.blocked`).
  - **Installing 0.2.1 on the live nodes: approved by the maintainer
    (2026-12-11), two of three done.** Steps and tools: `build/live-install/`
    (`steps.md`; `upgrade_node.sh`, then `site_start_and_check.sh`).
    - Done, every check passed: live-c (voting since 11:32Z, pid 1636502) and
      live-b (11:45Z, pid 827714). 131 keys, equal on all three.
    - **Next: live-a**, once live-b's 10 minutes of logs from 11:46Z are clean.
      Its package is fetched and apt plans mimir alone. Right before: live-c
      and live-b must have a live connection to each other (`ss`, mimir-node,
      each other's address). They can set one up only through live-a, the one
      node reachable from outside; neither rehearsal covered that. Then
      `sh upgrade_node.sh live-a live-c=1636502 live-b=827714`, then
      `sh site_start_and_check.sh live-a`, then 10 minutes of logs.
    - Then tell the maintainer (the CMS is free again; which day the exports
      go), the site's session (it deploys nothing until told), and the
      coordinating session (one line per node and the end result).
    - Expect 53 s to catch up, not the rehearsal's 22 to 26 s.
    - live-b's router answers no address for the apt repository's name, so apt
      cannot fetch from it there. Its package was copied from live-c and its
      sha256 checked against the signed index. Told to the maintainer; no
      network setting was changed.
    - After a compaction, read each node's version, `mimir_catching_up` and
      whether its site runs, first.
    - The maintainer's answers: the site stopped on the node; no CMS edits or
      sign-ins until told the last node is done; the test keys
      `mimir-install:<node>` and no other write; exports before and after each
      node, **all deleted 7 days after the last node is done**, after which
      there is no backup until 0.3.0.
    - 0.2.1 goes in with the site stopped on the node, without waiting for
      0.2.3: the fault 0.2.1 mends can lose the only copy, and an empty read
      cannot while the site is stopped. The site caches what it reads with no
      expiry, so one empty read would stay on its pages.
    - Caught up is `INFO persistence` with exactly `mimir_catching_up:0`.
      0.2.0 has no such line, but logs "acceptors vote again".
    - A lock's NX is tested on the record a majority returned, so a node
      catching up cannot let in a second owner by its own state. Expiry is
      judged by the asking node's wall clock, which 0.2.1 does not guard, so
      the three clocks are measured first: 37.6 ms apart at most, errors
      included, at 03:17Z; 81.7 ms at 11:29Z, nearly all of it measuring
      error; the limit is 250 ms.
    - No way back by reflex: 0.2.0 votes after asking one node only.
  - GitHub CI on develop and main, which must pass (the maintainer, through
    the coordinating session; its order is `build/github-ci-order.md`).
    Drafted, not run: `build/github-ci/ci.yml`. Run its commands in a
    debian:trixie container on a claimed build server, then land it on
    develop, watch the first run and report. Change the comment in
    `tools/ci.sh` that says there is no hosted CI, and take the current major
    versions of the checkout and upload actions, in `deb.yml` too (v4 of both
    warn about Node.js 20).
  - amd64 packages of every release (the same; `build/intel-packages-order.md`):
    0.2.0 and 0.2.1 are on apt. The maintainer's agreement to run the
    workflow covered those two; 0.2.2's run is asked for again. README and
    docs/packaging.md were checked against that: right as they are.
- **No live node is restarted outside that install** (the coordinating
  session's hold, 2026-12-10). If one restarts by itself, tell it at once and
  compare that node's keys with the other two before any repair is written.
  A machine's reboot or upgrade restarts Mimir too: live-a's start at 11:25
  GMT on 2026-12-10 was a reboot by hand after an upgrade of its packages.
  Mimir logs no writes, so whether that restart lost one cannot be shown.
- **The hosted site's only live copy is in memory on live-a to live-c.** Its
  keys are exported read-only into `build/export/` (ignored by git, mode 600,
  never uploaded), approved by the maintainer, and again before any work on
  those nodes. Last taken 2026-12-11 11:45Z: 131 keys, equal on all three (six
  more than on 2026-12-10, one article with a file by their names). The reader, `build/export/read_store.py`, is
  copied to a temporary directory on the node, run there and removed.
- **0.3.0 is the durable store (the maintainer, 2026-12-10, through the
  question tool: "Hold 0.3.0 for the durable store").** Checkpoints are not
  released. The live nodes hold it in memory only: restarting all
  three loses every key, and so may losing two. Until then the site's
  protection is the export.
- **The durable store is Dagda's to build**, straight after its 0.8.3 fix;
  0.3.0 starts from Dagda 0.8.5 or later, since earlier ones can delete live
  data on a store first written by 0.5.0. No deployed Mimir has a Dagda store.
  It takes MemoryStore's place in `Space`. Dagda has taken Mimir's additions
  (2026-12-10): `fresh`, default false; a slot's names in pages, resumable,
  values within a byte bound; the small-value bound as an option. After a
  failed sync it refuses every keep and is not ready until reopened. Each
  keep costs one fsync for now, and a large keep holds up small ones, because
  Dannan serves one request at a time per space; Dagda has raised it there.
- **Next for Mimir, in order:**
  1. The value limit is Redis's, 512 MiB (Decisions), and it does not work
     today. Measured 2026-12-10 (COMPLETED.md): random values of 64 MiB and
     over are refused after about 20 s ("not committed within the
     deadline"); 8 MiB works; nothing between was tried. Dannan advises
     against one accept carrying the value (its cap is 256 MiB, a constant):
     put a large value into Dagda in immutable pieces, durable on a majority
     first, then commit a small record with its reference, length and digest;
     `SET k v GET` keeps a reference, so the old value is not collected while
     the reply can be asked for. The coordinating session agrees. Dagda
     answers (2026-12-10) that it fits: objects of `extent_size`, 16 MiB by
     default and the same on every node, written at `replicated` before the
     record commits, 32 of them for 512 MiB. What keeps a committed record's
     pieces from Dagda's collector is not settled; nothing is built on it
     until Dagda answers, after its 0.8.4 and DurableStore's merge. Until
     then values stay inline, and the record's format leaves room for a list
     of references. To do: a safe inline size, measured between 8 and 64
     MiB, and why 64 fails. No document promises 512 MiB until it works.
     **0.3.0 does not wait for it** (Decisions). For 0.3.0: a value over the
     safe limit is refused at once, before anything is proposed, with an
     error naming the limit; so is whatever grows one past it (APPEND,
     SETRANGE, and the rest); say what a large set or sorted set does. The
     limit comes from the measurement with a margin for a slow link between
     sites, and is documented as a temporary difference from Redis.
     Where the refusal goes (read 2026-12-10, nothing written): what is
     committed is the whole record, the value's DUMP and the replies of its
     remembered operations, so the check is on the encoded record, beside
     `note_applied` in `Database::speculate_keys`, which already refuses and
     leaves the record as it was; and an argument over the limit is refused
     before any round. Two errors: the value itself is too large (names the
     limit), or it fits and the remembered replies do not (try again later;
     `SET k v GET` and GETDEL keep large ones). A delete must always pass.
     **Found with it, read in the code and not run:** a key refuses writes
     once 1,024 operations are inside the 120 s horizon
     (`cluster::note_applied`), about 8.5 a second sustained, and no test or
     earlier document says so; and a record over 64 KiB is not carried by the
     commit notice, so other nodes' plain reads stay stale with no time
     limit. Dannan's `AppliedWindow` has the same two bounds, so adopting it
     does not lift the first; its notices may lift the second. 0.2.1's README
     names both as known limits. To do after 0.2.1's gate (the coordinating
     session, 2026-12-10): one test of each (drafted, not built or run:
     `build/limits/cluster_limits_tests.inc`), then the design, shown to
     Dannan before any code. Proposed: a node drops its own answered
     operations from the list when it next writes the key, since an answered
     operation is never proposed again. Not in 0.2.1.
     **0.2.4, after 0.2.3 and before 0.3.0** (the coordinating session): the
     limit of about 8.5 operations a second on one key. Measure it on 0.2.1's
     code with the drafted test, then send the design.
     **A clock defect left after 0.2.2** (read 2026-12-10, not run; README
     documents it as a limit): a node whose clock is ahead expires keys early
     for the whole cluster, so a timed lock can have two holders
     (`Database::speculate_keys`, `speculate_expiry`). 0.2.2 bounds it, since
     a node over 2 s off most of the cluster refuses writes. Dannan 0.15.0
     does not change it by itself.
     0.15.0 also asks of a store of one's own, so of whatever takes
     MemoryStore's place (Dannan, 2026-12-11; its CHANGELOG and
     `AcceptorStore::keep()`): keep `AcceptorState::set_version`, and give it
     once and durably to every state stored before 0.15.0, in one pass at the
     first open, before any answer; where `replaces` comes with a value, that
     value replaces, is not merged, and the mark is never stored; a merge
     write counts as replicated only where the state has the serving set's
     version. With `transact()`, call `txn_sweep()`; a value from a notice, a
     repair or `recover()` may be an intent (`agree::is_intent()`).
     Dannan asks whether 64 MiB ran with `agree.first_round` at 10 s: to be
     looked up in the limit measurements and answered.
     A node restored from an older copy of a Dagda store can lose
     acknowledged writes everywhere. The cure is an empty file
     `author-chain-broken` in each space's directory under `heads/` before its
     first start; Dagda 0.8.6 brings a guard. Into the operations part of the
     docs with 0.3.0. No live node is restored from a backup without asking
     the coordinating session.
     At the repin to 0.15.0: Mimir issues no hybrid stamp today, so a ceiling
     far ahead touches nothing. But 0.15.0's `issuing()` is false for a
     ceiling far ahead with a right wall clock (the coordinating session,
     from Dannan's clocks guide), and 0.2.2 refuses writes on it. So first
     ask Dannan which call says only whether the wall clocks agree, or for
     one, and do not build round it. Read each live node's ceiling with
     Dannan's new command before the repin: Dannan 0.9 to 0.11 raised it
     without a stamp. Test that a throw from `now()` inside `transact()`
     fails that one write as unavailable.
  2. `Space` and `Agreements` off `MemoryStore::each_held` and `set_ready`,
     against DurableStore's header, which Dagda has written and not merged
     (its branch `feature/durable-store`; it may still change). `max_value_bytes`
     is an option there, 16 MiB by default.
  3. `docs/compatibility.md`, against Valkey 8.1.1: written 2026-12-10 from
     the command table, the refusals and the rulings, not committed. Left:
     its size section once the limit is measured (README's
     Limits and `LLMS.yaml` point at it). Found on the way: `KEYS`, `SCAN`,
     `DBSIZE` and `RANDOMKEY` read the answering node's keyspace only
     (`generic.cpp`), so ruling 33, cluster-wide, is not met. The document
     says so; the work is not scheduled. README, `docs/overview.md` and `LLMS.yaml` are changed in the
     tree, not committed, and describe checkpoints: rewrite their persistence
     parts for the durable store, and name the stack the Tir stack (the
     maintainer, through Dannan's session, 2026-12-10).
  4. `LLMS.yaml` for 0.3.0. The first is committed for 0.2.1 (51b597b), made
     from the uncommitted draft in this tree, which still describes
     checkpoints. At 0.3.0, start from 0.2.1's and add DurableStore, Dagda
     and docs/compatibility.md. Schema check and path check:
     `build/llms/`. The format's own session has its path and answers.
  5. With DurableStore in: Dannan's agreement suite, the cluster suite and the
     persistence tests against it; the gate, sanitizers and fuzzing once;
     squash onto develop; release (the maintainer publishes the debs). Never
     install Dagda 0.8.3 on a build server's host until the coordinating
     session lifts its hold; nothing is built against the 0.8.3 tag.
  6. Export the site's keys again, upgrade live-a to live-c one at a time,
     prove a whole-cluster restart keeps the keys, tell the hosted site and
     the coordinating session.
- **Stopped: `feature/checkpoints`.** What it holds is in COMPLETED.md; the
  design is `TODO/2026-12-08-checkpoints.md`. Still of use:
  - `mimir/test/cluster_persistence_test.cpp`, in the tree, not committed:
    the whole-cluster restart tests carry over to DurableStore, where two
    nodes restarting beside a running third must come back by themselves.
    `OneNodeCatchesUpFromItsPeersAndReadsNoCheckpoint` once took 242 s on
    node-b, unexplained; watch it on cores of our own.
  - Two defects proven there on 2026-12-10 (node-a), both in the checkpoint
    restore only: two nodes restarted beside a running third never restore,
    even after the third restarts too; and a restored node votes before the
    others have merged. An untested fix is `stash@{0}` ("restore barrier and
    repeated probe"). Neither is in a release.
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
  The last release is 0.2.1.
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
- "Before any release, LLMS.yaml MUST be updated and rationalised" (the
  maintainer, 2026-12-10, through the coordinating session). No tag, patch
  releases included, until the whole file has been read against the release's
  code, documents and packages, corrected, cut of what repeats a document,
  and validated; the release report says so, and the coordinating session is
  sent its path before the tag. It names another project only when that
  project's repository is public. Documentation: no gate is rerun for it.

- "ALL commits that exist on github.com must be backed up on
  git.tomcully.com (forge). But also, they should clean out branches that are
  completely merged and removed from both git servers" (the maintainer,
  2026-12-10, through the coordinating session; its steps are its
  `build/branches-order.md`). Part of every merge: compare the two servers,
  push what the forge lacks, never forced; delete by name, on both, a branch
  whose tip is an ancestor of develop or main, its name and tip recorded
  first. Compared 2026-12-10: every branch and tag is at the same commit on
  both. A squashed branch is deleted too, once it is checked to have its
  squash commit's files ("Delete after a check", the maintainer, the same
  day). The deleted are in COMPLETED.md.

## Decisions

- **Installing 0.2.1 (the maintainer, 2026-12-11, through the question
  tool):** now, with the site stopped on each node, not after 0.2.3; the
  exports all deleted 7 days after the last node is done. Why now: 0.2.0's
  fault can lose the only copy.
- **live-b's package was installed from a checked copy (2026-12-11).** Why:
  its router does not resolve the repository's name, and the node's network
  settings are not Mimir's to change. The file is the one apt verified on
  live-c, its sha256 equal to the signed index's.
- **Dannan's library is pinned beside its -dev package everywhere
  (2026-12-11).** Why: apt takes the newest library, and the -dev package
  needs its own exact version.
- **0.2.2: a write tried without a known outcome is answered as unknown, even
  if a later try fails cleanly (2026-12-11).** The earlier try may have been
  applied, so "could not be agreed" would mislead the client.
- **0.2.2: a change of several keys is unknown only when every one of its
  records has dropped operations as new as it (2026-12-11).** It is noted in
  all of them or in none, so a record that dropped nothing and does not hold
  it shows it was never applied.

- **The plan went to `develop` in a commit of its own with 0.2.1
  (2026-12-11).** Why: `LLMS.yaml` points readers to it there.
- **`LLMS.yaml` went to `develop` ahead of 0.2.1, describing 0.2.0
  (2026-12-10).** Why: the maintainer, relayed: "push a live LLMS.yaml now to
  default branch on all repos, in one commit". The file describes the branch
  it is on, so 0.2.1's text waits for 0.2.1.
- **0.2.2's two replies (2026-12-10).** Unknown: `-CLUSTERDOWN whether this
  write was applied is not known`. A first try on a node whose clock is out of
  bounds: `-CLUSTERDOWN this node's clock does not agree with the cluster's;
  nothing was written`, with nothing proposed. Both keep `CLUSTERDOWN`, which
  a write that was not agreed already answers.
- **0.3.0 ships with the largest value measured as safe; Redis's 512 MiB
  follows in the next release (the coordinating session, 2026-12-10).** Why:
  Dagda's collector cannot yet see that a committed record refers to separate
  objects, so it could delete them. The maintainer's ruling on the limit
  stands; only its release is later. The coordinating session is telling the
  maintainer, who may change the order.
- **0.2.2 does not take Dannan's spans of dropped issue times (2026-12-10).**
  Why: they can refuse a write's first try; the count never does.
- **0.2.2 counts drops as well as keeping the bar (2026-12-10).** Why: a node
  cannot tell a bar left by a fast peer from its own clock standing in the
  past, and the count needs no clock.
- **0.2.2 keeps the wall clock for issue times (the coordinating session,
  2026-12-10).** Why: a hybrid stamp never goes back after a fast clock is
  corrected.
- **0.2.2 stores the bar as a reserved entry in the record's list of
  operations (the coordinating session, 2026-12-10).** Why: 0.2.1 refuses a record with an
  unknown flag, and the live nodes are upgraded one at a time.
- **0.2.1 is tagged without the repeated-write fix, which is 0.2.2 (the
  coordinating session, 2026-12-10).** Why: 0.2.0, on the live nodes, has the
  same code, so 0.2.1 makes nothing worse, and it fixes what an ordinary
  restart can trigger; the fix touches every write and would repeat the gate.
- **0.2.1 comes before 0.3.0 (the coordinating session, 2026-12-10)**, from
  the 0.2.0 tag, holding the recovery fix alone. Why: the defect is in the
  version the live nodes run, and 0.3.0 waits on Dagda.
- **A recovering node waits for both peers (2026-12-10).** With a second node
  down it does not vote. Why: the other choice is losing a committed write.
  `catch_up` already needs both, so no availability is given up.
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

- **0.3.0 waits for the durable store (the maintainer, 2026-12-10).** Asked
  whether 0.3.0 may ship checkpoints with an operator step that can lose
  about the last second of writes when two of three nodes lose their memory,
  the maintainer chose "Hold 0.3.0 for the durable store". This replaces
  "Ship 0.3.0 as the stopgap" of the same day.
- **The value limit is the same as Redis's (the maintainer, 2026-12-10:
  "What does Redis accept? It needs to be the same.").** That is 512 MiB,
  proto-max-bulk-len's default. It replaces the 256 MiB cap of 2026-12-08, and
  Dannan and Dagda are asked to carry it.
- **DurableStore's shape, as Mimir answered it (2026-12-10).** Over 4 MiB a
  value is split into chunks under one commit frame. Its bound was agreed at
  256 MiB, and is now asked to be 512 MiB. Mimir asked that a store with no
  files is not ready unless the host says the space is new. Why: a node
  upgraded from the memory store has voted before, and an empty store that
  votes at once could help commit two values for one name.

- **basemind stays at 0.26.0 (the coordinating session, 2026-12-10)**: 0.34.0
  has no build for this machine. Use its command line while the session's
  tools do not load.

- **The durable store is Dagda's, built next (the maintainer, 2026-12-10:
  "You need to implement the Dagda based store, not just silly checkpoints,
  ASAP"; then "Dagda builds it next").**
  Dagda builds `DurableStore` to its agreed design ahead of its other work;
  Mimir neither writes it nor keeps a store of its own (the stack's rule 3).
  Why: ruling 43 puts persistence in Dagda, and checkpoints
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
  "It needs done, now"; then "Checkpoints now").** Superseded on
  2026-12-10: checkpoints are not released. Mimir 0.3.0 links Dagda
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
  - **Admitting a node is Dannan's, as a thin policy**: Dannan's placement
    calls `Agreement::transfer()` for each slot whose set changes, new
    acceptors caught up first; proposers keep a slot's recorded set until
    then. Not the larger staged item 6. Mimir only follows the set.
- **Dannan 0.15.0 is a whole-cluster restart** (the coordinating session,
  2026-12-08): wire version 3 only (X25519MLKEM768 through the Suite,
  ML-DSA-65 node keys and certificates, no classical path), refusing
  version 2 both ways. Mimir's repin restarts every node of a cluster
  together with new ML-DSA-65 certificates; 0.2.0 stays on 0.14.1 until then.
- **0.3.0 is built on Dannan 0.14.x, and the live nodes run it before any
  move to 0.15.0 (2026-12-10).** Why: 0.2.x keeps every key in memory and is
  upgraded one node at a time; a version on 0.15.0 restarts all three
  together, which would lose every key not already in the durable store. So
  DurableStore is needed in a Dagda release that links Dannan 0.14.x.
  Agreed by the coordinating session the same day: it comes in its own Dagda
  release on 0.14.x, right after 0.8.4.
- **The update's gate** (the coordinating session, 2026-12-07): one cold
  release build and suite on a build server, no sanitizers; the mimir.service
  deployment left as it is. Why: the mission is the repin only.
- **Linking**: dependencies by `find_package` against the apt -dev debs;
  never FetchContent or copied sources, and no CI clones. Sanitizer builds
  use sanitized debs only (Dannan's in the release after 0.15.0, Dagda's in
  0.9.0); until then they build the siblings from a local source tree.
- **Hosted CI on develop and main, and amd64 packages (the maintainer,
  2026-12-10, through the coordinating session).** Replaces "No hosted CI;
  arm64 only". Gates still run on the build servers.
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
  Its shape is agreed (2026-12-10; Dannan's
  `TODO/2026-11-29-atomic-commit.md`), nothing tested yet. No Mimir name or
  value can be taken for Dannan's record or intent, and every set holds the
  proposer. What Mimir does with it:
  - One transaction's names and new values are at most 256 MiB together.
  - `on_committed` tells of every resolve, name by name. An intent's notice
    is for its version only, never the key's value.
  - Mimir's operation ids in the values settle a retry after `unknown`.
  - A strict read of several keys reads them twice, the second round after
    all of the first has answered; if no `changed_at` moved and no intent
    was met, the values are of one moment, else `transact()` (ruling 45).
  - Walks over held registers skip Dannan's reserved names.
- Recovery in Dannan 0.15.0: `recover()` waits 11 s itself and reads the
  union of names, so at that repin Mimir drops its own recovery for it. It
  gives what Mimir asked for: `ready()` stays false until `caught_up()`,
  every register is handed to `on_register` first, and a slot nobody answers
  for is asked again until the caller's deadline. 0.2.1's own wait, 12 s, is
  past its longest call, 10 s (read in the code). A process paused for
  longer can still count an old promise on waking: on 0.14.1 an answer is
  not checked against the deadline, and the steady clock stops in a suspend.
  0.2.1's README warns of it; 0.15.0 checks each answer, a suspend stays a
  limit. Dannan's gap with moved replica sets does not touch Mimir, which
  never calls `transfer()`; Dannan has closed it.
  Dannan, 2026-12-10: `recover()` is fixed and pushed (975ce49 on its
  `feature/crypto-ports`), 60 of 60 in the affected tests on arm64, its full
  gate not run and 0.15.0 not tagged. At the repin: give `recover()` a
  deadline well past `agree::recovery_wait` (11 s), since one within the wait
  is refused at once; a cluster of one does not wait; an empty slot is caught
  up too. Whether the clock should count a suspend (CLOCK_BOOTTIME) is still
  open with Dannan.
  Check then too (the coordinating session): the deadline Mimir passes where
  `tools/mimir_node.cpp` starts the recovery, any start timeout in the systemd
  unit, and the install document, whose next node restarts only once this one
  votes (0.2.1 already waits 12 s, 0.2.0 not at all). The answer to
  `agree.names` changes on the wire, one more reason all nodes move together.
- At the 0.15.0 repin, `Changed::repeatable` (Dannan, 2026-12-11): there a
  decline over a value that may hold this change's earlier accept is told
  unknown, unless the change is repeatable. Mimir sets it on every change
  (`cluster/agreements.cpp`), rightly while each run looks for its own id and
  the count of drops first and answers "unknown" as a result, never as a
  decline. If `AppliedWindow` is taken and `too_old` becomes a decline, stop
  setting it there. Its spans stay not taken (the repeated-write design):
  they refuse first tries too. Dannan weighs Mimir's count for 0.16.0.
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
