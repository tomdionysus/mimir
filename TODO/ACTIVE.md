# Mimir - Active Work

Last updated: 2026-12-10. `COMPLETED.md` is the record, with gate counts. The
design is `TODO/2026-11-15-mimir-design.md`: the maintainer's rulings (1 to
45), the two classes of command, agreement in Dannan, durability, and the
order of the stages. The audits of 2026-12-07 (crypto, IoC, linking, and the
plan against its dependencies) are `TODO/2026-12-07-audits.md`.

## Resume here

- **Released and running (2026-12-08):** 0.2.0 is tagged, published by the
  maintainer, and runs on live-a, live-b and live-c (COMPLETED.md).
- **First: 0.2.1, a recovery defect in 0.2.0 (2026-12-10; the coordinating
  session puts it ahead of 0.3.0 and the 512 MiB work).** Proven
  (COMPLETED.md): `Agreements::gather_names` asks one peer for a shard's
  names, so a write that stands on the restarting node and one peer is
  forgotten when the other peer is asked, and the node then votes: a lost
  write, a lock given twice. 0.2.0 keeps its acceptors in memory, so every
  restart takes this path. Written and
  committed in the worktree `build/wt-0.2.1`, branch `feature/recovery-0.2.1`
  from the 0.2.0 tag:
  1. Done: the tests (f8ead7b, `cluster_recovery_test.cpp`), all three seen
     to fail on 0.2.0's own code (COMPLETED.md).
  2. Done: the fix (73550b4; how it works is in COMPLETED.md), its README and
     overview text, and `mimir_catching_up` in `INFO persistence`. No test
     shows the late accept itself reaching a peer; the test is of the name
     being read above its promise, which refuses that accept.
  3. Done: the whole release suite with the fix, run once on node-a at
     73550b4: 448 passed, 34 skipped (the differential's, run apart), 0.2.0's
     444 and the four new tests. The branch is pushed to both remotes.
  4. The gate, once, at e280e6e. Passed on node-a, 2026-12-10: check;
     release, 448 passed and 34 skipped; the differential, 238 differing
     replies on one node and on three, the same reply by reply as 0.2.0's run
     but for the known random `SPOP s` (its script prints FAILED for 34 cases
     and exits 0: the comparison is the gate, not the exit code). Passed on
     node-c the same day, 448 passed and 34 skipped each: clang, no warnings;
     ASan, no reports, 56 minutes; TSan, no reports, 31 minutes; fuzzing,
     three targets for 300 s each, 27.9 million runs, no crash. Left, each
     under its own claim: the client tests (waiting in the queue for two
     cores), then the same with every node under ASan. `build/gate-0.2.1.sh` runs
     the steps and clones from the remote; it and Dannan's tar are in that
     directory on node-a, node-b and node-c.
     Done after it, documents only, so no gate is run again: `LLMS.yaml` at
     the format's 0.7.0 (807dd2e), which passes the format's own checker
     (`build/llms/checker-0.7.0`). Read against
     the release's README on 2026-12-10, and the overview's stale line that
     development is paused dropped (2839cdb).
     Dannan's and Dagda's files still answered 404 that evening: look once
     more at the tag and add `manifest` for them if they are there. The
     documents' two gaps (clocks, amd64) are closed: README "Clocks" and
     `LLMS.yaml` say what the code does, read and not tested. The tip
     (d9bf119, with develop merged in) differs from the gated e280e6e only in
     documents and the amd64 workflow, so no gate is rerun.
     `develop` has had an `LLMS.yaml` of its own since 2026-12-10 (bde075a),
     true of 0.2.0: arm64 only, the restart defect named. The squash must
     bring 0.2.1's over it, and one "Project map" in the README. The lock promise is
     now conditional on the clocks agreeing. The amd64 libdannan0.14 and
     libdannan-dev 0.14.1 are on the apt site (the coordinating session,
     2026-12-10), so nothing there holds the tag.
     `CHANGELOG.md` is new, with 0.2.1's fix and its known limits; give the
     tag's message the same.
     Then, once the client tests pass too, tag it as it is (the
     coordinating session, 2026-12-10, told of the repeated write below):
     squash, tag, build the package from the tag, stage the debs, sha256s to the coordinating session. Nothing of 0.3.0 in
     it; Dannan 0.14.1.
  5. Installing is the maintainer's decision, asked when it is ready. One
     node at a time: the three exports compared equal, one restart, its
     recovery waited for, the exports compared again. Rehearsed first on a
     throwaway cluster with writes running.
  6. After it is staged: GitHub CI on develop and main, which must pass (the
     maintainer, through the coordinating session, 2026-12-10). The
     only workflow today is the amd64 package build, started by hand. The order is the coordinating
     session's `build/github-ci-order.md`. Drafted, not run:
     `build/github-ci/ci.yml`. Run its commands in a debian:trixie container
     on a claimed build server before pushing it, and change the comment in
     `tools/ci.sh` that says there is no hosted CI.
     Model it on Lugh's `.github/workflows/ci.yml`, which passes on its main
     and develop (2026-12-10), with the current major versions of the checkout
     and setup actions (Lugh's warn about Node.js 20). arm64 only at first: an
     x86-64 job waits for the amd64 packages Mimir builds against to be on
     apt, which the coordinating session will announce.
- **Intel packages (the maintainer, 2026-12-10, through the coordinating
  session): amd64 packages of every version on apt and of each new release,**
  built on GitHub's runners. The order is the coordinating session's
  `build/intel-packages-order.md`. Mimir's are 0.2.0, then 0.2.1 after its
  tag; it uses no build server cores. `.github/workflows/deb.yml` on develop
  (db110d5), started by hand with a version, runs `tools/ci.sh package` on
  that tag. The maintainer agreed in the session (2026-12-10) to run it for
  both, the packages staying on the public repository as the run's download
  for 7 days. 0.2.0 is built and staged for the maintainer to publish.
  The same for 0.2.1 straight after its tag. Once they
  are on apt, README's badge and install text and docs/packaging.md say
  amd64 as well.
- **No live node is restarted, not even one,** until the coordinating session
  lifts its hold (2026-12-10). If one restarts by itself, tell it at once and
  compare that node's keys with the other two before any repair is written.
  A machine's reboot or upgrade restarts Mimir too: live-a's start at 11:25
  GMT on 2026-12-10 was a reboot by hand after an upgrade of its packages.
  Mimir logs no writes, so whether that restart lost one cannot be shown.
- **The hosted site's only live copy is in memory on live-a to live-c.** Its
  keys are exported read-only into `build/export/` (ignored by git, mode 600,
  never uploaded), approved by the maintainer, and again before any work on
  those nodes. Last taken 2026-12-10 18:34Z from all three: 125 keys on each
  (73 strings, 34 sets, 18 sorted sets), every value equal on all three and
  equal to the 15:58Z export. The reader, `build/export/read_store.py`, is
  copied to a temporary directory on the node, run there and removed.
- **0.3.0 is the durable store (the maintainer, 2026-12-10, through the
  question tool: "Hold 0.3.0 for the durable store").** Checkpoints are not
  released. The live nodes stay on 0.2.0, in memory only: restarting all
  three loses every key, and so may losing two. Until then the site's
  protection is the export, and no restart at all until 0.2.1.
- **The durable store is Dagda's to build**, straight after its 0.8.3 fix.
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
     **A write applied twice with the clocks together** (read 2026-12-10, not
     run; in 0.2.0 too, the same code). Nothing refuses a try of an operation
     older than the record's 120 s: if its first try was accepted but not
     heard, its node was then suspended or frozen for over 120 s, and another
     node wrote the key meanwhile and so dropped its id, the next try finds no
     id and applies it again. The 15 s limit is checked between attempts only
     (`Database::decided`, `decided_keys`); within one, Dannan's `Run::begin`
     checks the steady clock, which a suspend does not advance, so the window
     there is the rest of the attempt. For a frozen process it is only the gap
     between a check and the sends. A retry does carry its first issue time.
     README and CHANGELOG state the limit. **The fix is 0.2.2, alone, the
     next work after 0.2.1 and before 0.3.0.** Dannan's
     answer (2026-12-10): 0.15.0 will check the deadline before every accept,
     on the steady clock, which does not count a suspend, so Mimir keeps its
     own wall clock check; its window will take wall time, as Mimir's does.
     **The design is agreed (the coordinating session, 2026-12-10), wall clock
     included: `2026-12-10-repeated-write-design.md`.** Its rule 4 now also
     keeps a count of drops, so that a bar left far ahead by a fast node blocks
     no key (agreed). Nothing removes a record in 0.2.x, so the count never
     starts over; all seven places that build the next record must carry it. Now: the tests,
     in their own worktree (`build/wt-0.2.2`, `feature/applied-once`), without
     cores until 0.2.1 is staged.
     - Written, not built or run (1f55714 and af2f2b6, local, not pushed):
       `mimir/test/command_applied_once_test.cpp`, 19 tests over two databases
       and one store of records as bytes, covering the design's 1 to 8 but for
       the restart; and the restart, in `cluster_recovery_test.cpp`. The
       port's `clock_in_bounds()` (true by default) is there, and nothing asks
       it yet.
     - Left to write, with the fix: in `cluster_space_test.cpp`, that the real
       `clock_in_bounds()` follows Dannan's judgement.
     - Then run once on 0.2.1's code and note which fail. Those that should
       pass there: an operation still held answers late; the bar far ahead
       blocks no new write; a try newer than what was dropped; the long
       blocking pop; a script's record without a bar. The second and third are
       seen failing against a build that asks the bar alone.
     - Then the fix. `Database` asks its monotonic clock
       (`DatabaseSettings::time`) for the rule's 15 s as well as the wall
       clock. A blocking pop's times and lowest count start when it is served,
       not when it began to wait. The bar's entry may live in fields of
       `cluster::Record` in memory: the tests look only at the stored bytes.
     The changelog says that a node over 2 s off
     refuses writes, and the install notes to check the clocks first.
     **0.2.3, after 0.2.2 and before 0.3.0** (the coordinating session): the
     limit of about 8.5 operations a second on one key. Measure it on 0.2.1's
     code with the drafted test, then send the design.
     **Two clock defects; (a) is fixed in 0.2.2, (b) only if the design does it
     at no extra cost** (read 2026-12-10, not
     run; 0.2.1's README documents them as limits, which is not the fix):
     (a) a retried write can be applied twice when clocks are more than about
     105 s apart: `cluster::note_applied` drops remembered operations by the
     newer write's issue time, taken from another node's wall clock; (b) a
     node whose clock is ahead expires keys early for the whole cluster, so a
     timed lock can have two holders: `Database::speculate_keys` and
     `speculate_expiry` judge expiry by the proposer's wall clock. First a
     test of each on the simulated network with clocks apart, seen failing;
     then a design to the coordinating session. Dannan 0.15.0 (read on its
     branch) changes neither by itself: `AppliedWindow` drops by the same
     caller-given time. `transact()` takes the hybrid clock, which gives no
     stamp on a node more than 2 s off most of the cluster; taking issue
     times and expiry from that stamp would bound both. 0.14.1 has that
     clock too, so a fix need not wait for 0.15.0.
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
