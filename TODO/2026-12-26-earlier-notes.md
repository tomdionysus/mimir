# Mimir - Earlier working notes (2026-12-07 to 2026-12-25)

Moved word for word out of `ACTIVE.md`'s "Resume here" on 2026-12-26. This is a
record, not a plan: much of it is done, superseded or ruled otherwise since.
What is still to do is in `ACTIVE.md`; what was decided is under its Decisions;
gate counts are in `COMPLETED.md`. "Above" and "below" in it mean `ACTIVE.md`
as it stood that day.

- **History rewritten 2026-12-14 (COMPLETED):** commit hashes in TODO and
  docs before that date name the old history; the map is
  build/rewrite/mimir.git/filter-repo/commit-map (old new per line).
- **Resumed 2026-12-22:** the maintainer lifted the 2026-12-15 stop for
  every project ("resume all"; "Everything, stop lifted"), relayed by the
  coordinating session, who set the order below.
- **Landed 2026-12-22: forget_finished** (30bf235) and its tests, fix and
  mimir-max-applied (1ec98a1), both in COMPLETED. AppliedWindow
  waits for Dannan 0.17.0's count of drops (Decisions).
- **Dagda's versions moved 2026-12-22** (the maintainer's choices, relayed by
  the coordinating session): 0.9.0 is DurableStore alone, on Dannan 0.15.0,
  and is one-way (wrap/2 has no wrap/1 path and Dannan 0.15.0 moves custody
  to v2: a 0.8.x node cannot read what 0.9.0 wraps, so the move stops the
  whole cluster and cannot be undone); the v20 layout and the P0 collection
  fix (claims naming their space) are 0.10.0, a second one-way move. 0.3.0's
  upgrading notes must say so. Mimir 0.3.0 ships on Dagda 0.10.0, which
  follows Dannan 0.16.0's tag and carries DurableStore (the coordinating
  session, 2026-12-23, Decisions); until then Mimir builds against Dagda
  develop 087326d6f, for stores that are thrown away (item 6).
- **Versions:** the last release is 0.2.2 (0.2.3 was dropped, below; a stale
  local tag 0.2.3 remains in this clone, and main and the CMake version still
  read 0.2.3). Current work is feature/durable-store at 81d8a55 (6b, 6c
  and INFO's store figures committed), toward
  0.3.0; it builds only against Dannan develop, pinned at efd28c4f
  (MIMIR_DANNAN_COMMIT; tools/ci.sh refuses another) until 0.16.0.
- **In progress 2026-12-23: the write-path rethink, first** (the
  maintainer: "No, if it's that shit you need to rethink your
  architecture."), ahead of 6a to 6c. Design first, then code (Decisions).
  - Gate (Decisions): ephemeral equals or beats Valkey 8's defaults on the
    same hardware and client settings; durable is compared with Valkey's
    appendfsync always, slower only by the flush.
  - Measured (build/gate-results/2026-12-23-physics and -prof1/SUMMARY.md):
    eth0 round trip 0.2 to 0.3 ms idle, 0.25 to 0.66 ms average under
    others' load, wifi 1.3 ms at best (cluster traffic goes on eth0); a
    synchronous 4 KiB flush 0.7 to 1.9 ms. A lone node, no peers: 5,726/s
    many keys, 9,815/s one key, against Valkey's 69,711 and 80,451
    (everysec 64,185 and 61,463; always 27,663 and 20,762). CPU a write:
    130 to 267 us against Valkey's 14; malloc/free/memcpy 25 to 43% of
    samples, Dannan 12%, Mimir 10 to 11%. The code trace is
    build/prof/trace-2026-12-23.md.
  - The design is build/designs/write-path-rethink.md, revision 2
    (untracked scratch). Three parts: (1) the merge class (stage 4)
    brought forward as the Redis-speed path, as rulings 2, 7 and 24
    already say (a merging write at `ephemeral` is applied in memory,
    answered at once, sent to peers in batches); (2) agreement commands
    still take their majority round (ruling 23), but the round carries
    the operation, not the value, and one round carries every key's write
    of the tick (the ask to Dannan, section 6); (3) one keyspace thread,
    no node-wide lock. CPU targets a write: merging 14 us or less,
    agreement 25 us at the proposer and 10 us at each acceptor.
  - The maintainer's answers, 2026-12-23 (Decisions): no code until the
    reviews and the three-node run are in ("Wait for reviews"); agreement
    commands are gated at one round trip each; INCR stays agreement by
    default; all of the redesign is 0.3.0.
  - Reviews: both read revision 2 on 2026-12-23. Dannan's found a hole
    (an acceptor holds accepted, not chosen, state, so a keyspace that is
    the acceptor's store lets a local read see a write that never
    commits) and set conditions; the coordinating session withdrew its
    "done" until the read rule is settled. Revision 3 answers them: a
    read returns committed state always (accepted effects kept beside the
    key at an acceptor, folded at commit; the proposer keeps the
    committed string, or the inverse for a collection, whose read waits
    for the round in flight); the round carries the command's effects,
    not the command, so acceptors need no clock, random source or Lua; a
    batch is transport only (per-name answers, per-set majorities, chains
    for one key); a command over several keys is a Dannan transaction
    (about three round trips), two for a guarded EXEC, one for keys in one
    slot if Dannan gives a multi-name accept; Dannan's part of the CPU
    budget is 5 us at the proposer and 3 us a name at an acceptor; a
    chained summary; the largest merge-run value is the inline limit. The
    request to Dannan is rewritten against change_deltas. Dannan proposes
    its 0.17.0 for it (the maintainer's to place); its design follows
    0.16.0's open items. Both sessions have revision 3.
  - Dannan's provisional answers to revision 3 (in the design, 4.2.2 and
    6): the adopter, the chained summary and txn_begin with delta intents
    are acceptable; done-means-done and guards for deltas noted as
    needed; the one-slot multi-name accept needs its own proof.
  - Ruled 2026-12-23, relayed by the coordinating session and by Dannan
    (Decisions): the batched round (a) to (d) and the one-slot accept
    (6f) are both Dannan 0.17.0; design 8.7 is accepted (about three
    round trips across slots, two for a guarded EXEC, one where the keys
    share a hash tag; the coordinating session tells AthenaSIP); the
    inline limit is 1 MiB, with larger values in Dagda by reference,
    shipping in 0.3.0. So large values are 0.3.0's work again: the
    design is build/designs/large-objects-proposal.md, to be brought up
    to date against the 1 MiB limit and Dagda 0.10.0. The upload
    lifecycle is in Dagda 0.10.0 (the maintainer, 2026-12-23, relayed by
    the coordinating session; Decisions). Dagda designs it after its
    advert cap, one design with its other hosts' asks, to the maintainer
    before code; nothing is designed there yet. Its first thought: a
    value of one piece (to 16 MiB) is one replicated object and one
    commit naming it, no lease; the lease and piece list only past one
    piece. Mimir sent it each command's needs (2026-12-23) and owes it
    the proposal brought up to 1 MiB when it asks. Not designed, named
    to Dagda and the coordinating session: a collection whose whole
    record passes 1 MiB (its rounds carry effects and stay small; the
    kept value, an adoption and a recovery do not). Mimir brings a
    shape to Dagda's joint design, not separately (the coordinating
    session). Dagda recorded Mimir's needs in its tree
    (TODO/2026-12-23-large-objects.md, its build/wt-develop) and designs
    to: Mimir answers which objects its space names, paged, at a root
    (Mimir's condition, sent: the union over a majority of each slot's
    set, accepted values counted; an object not yet on a majority is
    collected only by the node holding its reference); a grace Mimir
    sets until the key's commit; for `ephemeral`, an object readable
    locally at once and replicated after. Dagda took both corrections
    and reads for the design now; it wants the collection shape as soon
    as 6c allows, and sends the design to the maintainer with that
    section open and Mimir's if it is late. Its question, answered
    2026-12-23: a Mimir node gives its page from its own acceptor store
    with no round (names loaded, then values a page of names at a time,
    references read out of each record, accepted and committed alike);
    it resumes from a name (or name and index, if one key can name more
    than a page holds); the bound is Dagda's to set; a store that is
    not ready answers 503 and counts as silent; the stamp is taken
    before the pass's first load and nothing made after the oldest
    page's stamp is collected; a slot holding a record that does not
    decode is flagged and counts as silent. Valkey's SET rate at 1 to
    16 MiB was measured and sent 2026-12-25 (COMPLETED). The collection shape was sent 2026-12-23
    (build/designs/collections-past-1mib.md, a proposal, nothing
    built): the structure never enters Dagda; a collection past a
    threshold is split over registers in its key's slot (a small root
    under the key's name, parts of 64 to 256 KiB under reserved names),
    a write is one accept of root and part carrying the effect (Dannan
    0.17.0's one-slot accept), a command past a round's size writes
    parts under a new generation and then names it, and only a single
    element past a limit goes to Dagda by reference, as a string does.
    Asked of Dagda: nothing new in the lifecycle; owners counted in
    bulk for COPY; the store's ranged load; a fold rule in proportion
    to the value. It goes to the maintainer inside Dagda's design as an
    open decision (how "a larger value lives in Dagda by reference" is
    read for a collection), Mimir's recommendation marked as such.
    The coordinating session was also told of the 6c finding
    (it agrees with the fix) and of 6b's consequences for installs and
    deploys.
  - The coordinating session's review of revision 3: accepted
    (2026-12-23), once section 8 records the three answers (done, in
    the design). Dannan's answers stay provisional until its design.
  - Also answered 2026-12-23 (Decisions): a node cut off from every peer
    replica keeps answering `ephemeral` writes, with the exposure in INFO
    and an optional bound that refuses; and Dannan's session reviews the
    design now, as the maintainer's exception to its 0.16.0-only order,
    passed on through the coordinating session.
  - Next, in order: (1) step 2, build/prof/prof3-native.sh (see
    item 1a) on three build
    servers claimed whole, in the window the coordinating session
    reserves by board note (start within minutes, about 25 min, release
    at once); (2) the reviewers' word on revision 3; (3) the design back
    to the maintainer
    for approval with both; (4) code in the design's section 7 order,
    each change with a measured before and after in CPU per write on one
    claimed node. Meanwhile 6a to 6c go on: 0.3.0 needs them either way.
- **Landed 2026-12-24: 6b, custody** (feature/durable-store b1ebe79,
  pushed; COMPLETED has the gate counts). --init-state makes custody
  from cluster.custody.*; a node with cluster.state and no custody
  refuses to start, naming --init-state; one without cluster.state
  keeps MemoryStore. Not yet checked: that tools/ci.sh package still
  passes with the new postinst (it checks owners and modes, not that
  the service starts); it runs at the release, with lintian.
  tools/deploy (the build cluster's registrar) keeps no state and
  needs nothing.
- **In hand: 6c, the durable store in the node,** on
  feature/durable-store, built on node-c's d16 (the only server with
  the Dannan and Dagda installs; dev16-client.sh, dev16-run.sh and
  dev16-diff.sh are there). The code landed (3946b62, c015d5f;
  COMPLETED). Left:
  - Found 2026-12-24: while a node whose store is whole fills its
    view, `mimir_catching_up` says 0 (it follows voting()) though SCAN
    and DBSIZE answer LOADING; only the log and the `caught_up` event
    say when it ends. `mimir_view_whole` is the field for it, in the
    same step.
  - **SAVE and friends on a durable node (ruled 2026-12-24, see
    Decisions):** written into the INFO step, one gate for both, except
    LASTSAVE, which waits on Dagda ("Resume here" 2).
  - To check at the repin: the top CMakeLists.txt says the pinned
    Dagda "does not yet keep 0.16.0's slot floors across a restart";
    the comment is corrected with the pin (its store does write and
    read a floor).
  The clock ceiling: Dannan confirmed the hole on its develop
  (NodeCeiling::load() returns the sealed counter whenever counters
  exist and never reads the plain file) and will mend it there, load()
  taking the larger of the two, red test first; it recommends 0.16.0 to
  the coordinating session for the maintainer's yes and will say the
  version. Until that version is the pin, --init-state's carry and its
  test stay; when it is, the carry comes out of mimir-node (stack rule
  3) and the test stays as it is. **Landed on Dannan develop
  2026-12-23 at 43958c3e** (load() and `dannan-custody ceiling` take
  the larger): the carry comes out at the repin, whose pin must hold
  43958c3e or later (the shared prefix is at 5ad4c7ea, before it;
  Dagda rebuilds its prefix after each Dannan landing). Before
  0.16.0's tag Dannan still has one gate of four landings.
  **Dagda's prefix notice, 2026-12-24:** its
  feature/dannan-0160 at c32134309 is installed read-only on the
  build servers at /root/dagda-0160/dagda-prefix/usr beside the
  Dannan prefix (two mended cases green, its whole suite not yet
  run on it; untagged, version string 0.8.6). It is built on Dannan
  5ad4c7ea, which does not contain 43958c3e (checked by ancestry in
  Dannan's tree), so Mimir does NOT repin to it: the repin waits
  for a prefix on a Dannan that holds 43958c3e, or for 0.16.0's
  tag. Told to Dagda, which answered: no rebuild is planned before
  Dannan 0.16.0's tag unless an integration fault forces one (then
  on a develop holding 43958c3e, with the commit told). So Mimir
  repins once, at the tag, and keeps its carry and efd28c4f until
  then.
  **Dannan's notice, 2026-12-24:** four landings are
  on its develop at b7c66b27 (the timers with the relayed open, the
  wire version tests, the sweep's mend, and its LLMS with the
  catch_up() contract line: the store must not be voting), gated as
  one tree, 2832 of 2832; 0.16.0 is not tagged. Still to land
  before the tag, each told as it lands: the kit's <service>:admin
  scope rule, the Codec chain call (narrow shape; MemoryStore asks
  chain and still applies; the hold stands), the kit's password
  sign-on. For Mimir: the catch_up() line agrees with 6c's fill (a
  node whose store votes fills by Agreement::read, never by
  catch_up); nothing here changes what is staged.
  **Landed after it, 57a7fb25:** the kit's scope rule
  (`<service>:admin` passes every route of that service's Api;
  step-up is still asked; Verifier, Verdict and Principal
  unchanged), gated 2835 of 2835. Mimir writes no scope inclusion
  of its own (as planned); its admin routes name their scopes and
  the kit lets `mimir:admin` through. The Codec chain call landed
  2026-12-24 on Dannan's develop, f2bcce7c (untagged; its gate 2846
  of 2846): MemoryStore::Codec::chain(summary, length, delta)
  answers the summary and length a delta leaves, or nothing; keep()'s
  contract lets a store keep a delta beside its base on that answer;
  MemoryStore still applies and counts a disagreement
  (chain_faults()); a codec with chain and the default summary is
  refused at construction. Dannan's hold stands: no durable store
  keeps on chain alone until 0.17.0's batched round or the owner's
  two-part argument, so nothing changes in 0.3.0 (it applies at every
  keep). Mimir meets the constructor's new optional arguments at the
  repin (Dannan's docs/guide/transactions.md, "A delta kept without
  the value", and upgrading.md). The password sign-on is next.
  6c's finding, fill, root and restart tests are landed (COMPLETED).
  What it leaves: a restart costs a strict read of every key (design
  section 9), so Dannan was asked whether a decided mark can be kept
  with the state (it answers after its 0.16.0 gate), what a read of many
  names does when their values pass what a round carries, and whether an
  identity change over an absent name leaves state at the acceptors.
  max_value_bytes follows the 1 MiB inline limit, set with the
  large-value work; Dagda's default (16 MiB) until then.
  Dagda, 2026-12-23: Dannan 0.16.0's AcceptorStore gains load_page,
  which DurableStore does not yet override, so a page costs the whole
  slot until Dagda 0.10.0 (the ranged load is its scope there). Its
  0.16.0 repin branch is feature/dannan-0160, green at 6c77b6dac
  (told 2026-12-25: 1,727 passed, 3 skipped, 0 failed) on Dannan develop
  2cede831, with Dagda's develop d39125acb merged; a branch commit, not a
  release, and it merges to Dagda's develop only after Dannan tags 0.16.0.
  It lacks 88cefefc3 and 5f0d17deb, which come with Dagda's 0.9.0 stack.
  Build ours with -Werror=return-type: Schedule and Time::after now return
  contract::Cancel, and a fake that returns nothing must not compile. For Mimir's repin on the branch (Decisions, build
  ahead): DurableStore there runs on Dannan's defaults, so it keeps no
  stamp floor and a guarded transaction on its slots is refused
  (matters to the guarded EXEC and transact() work, not to 6b or 6c),
  load_page costs the whole slot and value() answers whole. Dagda's
  message types became names (NodeOptions::exchange.types, wire 4);
  Mimir links only DurableStore and StorageKey, so that does not touch
  it. Repin after 6b and 6c, to that pair (2cede831 and 6c77b6dac) or
  later; Dagda's suite there is green, as this waited for. A Dannan
  develop prefix for an older pair (5ad4c7ea, e4aaea8bd) is on every build server, read-only, at
  /root/dagda-0160/prefix (the coordinating session, 2026-12-23), so
  the repin build is not tied to one server.
  DurableStore in Dagda 0.10.0, as Dagda intends it (told 2026-12-23,
  not built; all of it reaches Mimir through Dannan's AcceptorStore):
  a ranged fetch of a value with no deltas outstanding, whole
  otherwise; load_page and load_prefix as a walk of names in memory;
  the stamp and forget floors in the slot record (v20), so guarded
  transactions are taken; keep() noting progress frame by frame.
  Mimir's answer: it fits; parts of one collection will share a name
  prefix so one prefix read lists them; asked for a fold rule in
  proportion to the value and a much higher link bound, since a part
  nearly always has deltas outstanding and is read rarely (Dagda
  agrees and proposes it to the maintainer through the coordinating
  session: fold when the deltas pass the value's length, with a
  floor; a change of default for every owner).
  **Found 2026-12-23 (Dagda, from its code): a delta keep reads the
  base whole, applies the delta and summarises the whole result, for
  every value over 4 KiB.** So on a durable node an accept of a delta
  costs a disk read and a hash of the value. The fix is in two layers,
  agreed with Dagda and ruled into Dannan 0.16.0, design first
  (Decisions, 2026-12-23), told to
  the coordinating session (the capability principle): Dannan's Codec
  gains an optional chain(summary, length, delta) giving the new
  summary and length or nothing, whose answer must be exactly what
  apply and summary would give for any value with that summary; a
  store with it keeps the delta with no read, and falls back to
  reading when it answers nothing. Dagda builds its half in 0.10.0
  once Dannan's Codec has it. Mimir's part: its deltas are settled
  effects against the base the summary names, the summary chained,
  the delta carrying the resulting length; a property test (chain
  equals summary and length of apply) and a fuzz target on the
  delta's decoder. Until both land, the redesign's acceptor budget
  (design 6, point c) does not hold on a durable node and a
  collection part costs a read and a hash per write. Dannan recorded
  the call for its 0.17.0 design (no answers before it designs it),
  with a condition passed on to Dagda: a keep answered durable on the
  chained call alone makes the Codec's contract part of safety, so
  the design must say what a store does when a later read finds a
  delta that does not apply. The coordinating session asks Dannan
  whether the call can be 0.16.0's instead (Dagda 0.10.0 builds on
  it), takes Dagda's fold rule to the maintainer with numbers, and
  says not to design around the cost as permanent.
  **Waits name no server once the repin is done (the coordinating
  session, 2026-12-23: never prefer a node).** 6b's run and 6c's
  green stay on node-c for a stated reason, told to it: Mimir's
  prefixes at its current pins (Dannan efd28c4f, Dagda 087326d6f) and
  the build tree against them exist only there, and a cold build of a
  pin about to be left would be wasted. After the repin Mimir builds
  against the shared prefix and waits on any machine. The coordinating
  session accepted the reason then. **Ended 2026-12-24:** it was never the
  maintainer's exception (their 2026-11-23 ruling: take any free server,
  build cold), so the pins, the source and the build tree are now copied to
  /root/mimir-work/adm on all four servers and every wait names any machine.
  All four have Docker and the build's packages at the same versions, so
  Mimir's builds go native from the next one (Mimir's choice, agreed by the
  coordinating session, 2026-12-24: one step fewer). Dagda's branch will be a shared
  read-only prefix on every build server, /root/dagda-0160/dagda-prefix/usr
  (Release, against /root/dagda-0160/prefix/usr, with a COMMIT file);
  Dagda says when it is there and each time it is rebuilt. Link both,
  write under neither, never build Dagda cold for the repin.
  Dagda's large-object design began 2026-12-23; Mimir and one other
  host see the draft before the coordinating session. Read from its
  code and to be mended in the design: no read finds a queued
  ephemeral object (Mimir added: a remote fetch must be answered
  from the queue too, and "no replica has it" told apart from "not
  reachable"); one seal over a whole object, so a ranged read opens
  all of it (segment seals can ride v20's rewrite; Mimir wants them,
  64 KiB to 1 MiB); no stat, ranged read, hold or manifest yet.
  Shape B goes in as Mimir's recommendation and an open decision.
  **Draft 1 read and answered 2026-12-23**
  (../dagda/build/wt-develop/TODO/2026-12-23-large-objects-design.md;
  it replaces the lease of build/designs/large-objects-proposal.md,
  marked superseded there, with a hold, a manifest, a ranged read and
  stat, a streamed writer and segment seals). Mimir's answers:
  (1) "nowhere" only on every member's and every named node's
  "absent" is the rule, and Dagda takes no bound; the answer comes
  inside the read's deadline as "unresolved" with each node's state; a
  named node no longer a member counts as absent; a key whose only
  copy was on a dead, unretired node answers an error on read until
  the node is back or retired, which the maintainer should see said.
  (2) Every command can keep hold, write, retain, commit, drop, since
  Mimir has a command's effects before its accept. Conditions: the dot
  is Mimir's to mint before the commit and rides in the effects; at
  ephemeral the queue keeps the bytes until the retain has finished on
  the holders and the queued retain counts at once on the accepting
  node; a retain may go to a node holding the id only queued (COPY);
  asked whether the put can carry the claim, to save a round trip.
  (3) Confirmed: Mimir computes no Dagda id (the checkpoint store only
  hands back ids from write evidence).
  Corrections sent: the design must say it replaces the 2026-12-15
  lease and with it rulings 1 and 3 on that proposal (the maintainer's
  to see); a decline comes after the retain, so "freed at once" needs
  a claim that stays provisional under its hold, or a stated audit
  lag; the 64 MiB ephemeral queue must give backpressure and fall to
  the node's own disk, never refuse; whether assemble flattens.
  **Owed by Mimir, named in that answer:** how a node knows a claim's
  dot is settled (the reader port: the author settles its own dots
  and publishes a floor per origin; a dead origin's wait on Dannan's
  per-slot stamp floor), until when Mimir's reader says "cannot say"
  and nothing of its space is freed; and whether, at ephemeral, a
  large value's reference stays out of the merge run until the object
  is on a second holder (it needs the ephemeral ticket to complete on
  the executor; asked).
  Dagda's repin branch (2026-12-23): its suite against Dannan develop
  ran 1650 of 1655, one steady red left, a node cut off during a
  commit that never reads the new head after the heal; green on Dannan
  0.15.0, cause not yet proved (Dagda suspects its own handling of
  0.16.0's left-then-joined roster pair). The shared Dagda prefix
  waits on it. At Mimir's repin, watch a register read on a node that
  was briefly cut off.
  Dagda's leaning on Dannan's condition (its design to say): a value
  that cannot be read back is lost state as today (held but not
  carried, the store stops voting and recovers the name from peers).
  DurableStore's contract was read on node-c
  (d16/dagda-install/include/dagda/agree/durable_store.h): Parts{files,
  directory, key, domain, space, disk, completions, logger, suite},
  Codec, DurableStoreOptions{fresh, max_value_bytes 16 MiB, ...};
  ready() when its files are whole, or none and fresh; page() and
  figures() beside the AcceptorStore interface.
  6b's design is landed (COMPLETED). build/m4/m4.sh and the old
  build/prof/prof3.sh start nodes with no custody and with 0.2.x's option
  names, in the container: use prof3-native.sh instead.
  - For the release notes: a fresh package install no
    longer starts until the operator has made custody (one command), as
    Lir's does not; 0.2.x's install started as installed. The differential gate's count is now 185 (117 ruling
  35 refusals, 29 events of a refused command, 32 checks of a refused
  write, 5 undeclared script keys, 2 anything else), on one node and three.
  For any deploy of 0.3.0: each node's config.yaml takes the new cluster
  names before its upgrade (docs/packaging.md), or its service fails at
  the restart; the live nodes' files use the old names.
- **New consumer (the maintainer, 2026-12-23: "It should be Mimir"):**
  AthenaSIP's quickstart datastore moves from Redis to Mimir. Its blockers,
  in 0.3.0's list as AthenaSIP's, each told to it as it lands: persistence
  (6c), multi-key EVAL (transact()), the one-key write rate (bench-3b;
  measured 8,242/s alone, 6,520/s from three, Valkey about 72k-77k on the
  same cores; the profile adds a one-key EVAL write). Every command it sends
  is answered today. Undeclared script keys: AthenaSIP was asked to declare
  them (the robust path either way); M2 stays in 0.3.0 (the maintainer,
  2026-12-13; the coordinating session withdrew a line to the contrary,
  2026-12-23). A container image (amd64, arm64) for its
  Compose quickstart: none exists; a gap for the coordinating session,
  publishing is the maintainer's call.
- **Queued, low priority (the maintainer, 2026-12-23, relayed by the
  coordinating session): third-party dependencies to their latest.** After
  6a, in gaps. Mimir's are Debian trixie packages (rebuild mimir-dev:trixie,
  built 2026-12-11, on current trixie; record versions and the security
  fixes taken) and deb.yml's actions/checkout and actions/upload-artifact,
  v4 to v7. Our own stack stays at its pins; hands off the Pis' system
  packages and the live hosts. Branch, build, whole suite, CI; report the
  before and after to the coordinating session.
- **M4 rerun done 2026-12-23 (COMPLETED):** bench-3b lifts the 1,024
  refusal (one key: 8,242/s alone, 6,520/s from three nodes, every count
  exact) but many keys from three nodes fell a third against the baseline
  (1,227/s against 1,828/s). That fall is item 5's to explain (the
  many-key profile, report before fixing). The coordinating session,
  2026-12-23: 0316fc5 and b1507e1 stay off develop until it is explained;
  the profile follows custody (6b), and counts per node the proposer share,
  contended prepares and retries beside throughput, explains node-a's half
  rate (also slowest in the baseline), repeats one node with idle peers,
  and keeps Valkey on the node's cores with the same client settings.
- **Landed (COMPLETED):** onto Registers 2b2cd42, the read-only EXEC fix
  34374de, the repin 377d706, the pin file a2d24e1, the guard and the
  Differential isolation cd5d06a, the M4 MemoryStore baseline.
- **Next: per-register batching**, accepted by the coordinating session as a
  liveness fault (Decisions, with its conditions). The cause, read in the
  code: Database::propose sends each write as its own Registers::change, so
  a node's clients duel for one register. The design is written and
  accepted: build/designs/m4-write-rate.md, 3.1 to 3.4 and 9. In order:
  1-2. Done: d3de667 (COMPLETED). Known deviation from 3.2: the value
     is restored and dumped per member, not once per batch; no worse than
     today per write, to be measured by the profile.
  3. Done: forget_finished's remaining tests, its ledger fix and the
     bound of 3.4 as mimir-max-applied (1ec98a1, COMPLETED); its read check
     ARecordLongerThanTheBoundIsStillRead ran with d3de667 (red under a
     hand break). The compact record encoding (3.4) waits.
  3a. Done: 3.3, a pipeline's run of writes to one key in one round
     (2c17fe5, COMPLETED).
  3b. Done (e97cf9d, 0316fc5 on feature/durable-store, COMPLETED). The
     thousands-a-second test is DISABLED_ until Dannan's fair contended
     rounds (placed in Dannan 0.16.0 by the coordinating session); enable
     it on that pin.
  4. Ran 2026-12-23 (build/gate-results/2026-12-23-m4-33): the 1,024
     refusal is gone (3.3: 3,000 of 3,000 on one key, 368/s; the baseline
     194). 3.3, requests a second: one node many keys 1,815, one key 368;
     three at once many keys 436/467/527, one key 83/93 (node-b starved: 4
     writes, then the deadline; Dannan's fairness, 0.16.0). Findings: the
     views disagreed after the load (node-a 9002, node-b and node-c 8203,
     after 60 s): a notice over 64 KiB carried no record and left its
     replicas stale for good; fixed in b1507e1 (below). The baseline's logs were lost
     (rsync without -r, fixed). Asked for one more window: the baseline
     again and a 3b image (0316fc5). Then section 7's measurement.
     Set node-a, node-b, node-c; images mimir-dev:bench (cd5d06a) and
     mimir-dev:bench-33 (2c17fe5) on all three; build/m4/m4.sh takes the
     image and the output name. The 3b image (build/m4/image3b.sh, built
     on node-c and copied to the others) is on all three; the rerun wants
     an image with b1507e1 too, and the coordinating session's window.
  5. The many-keys rate profiled with perf on a Pi, once; where the time
     goes is reported, not fixed.
  6. DurableStore integration (feature/durable-store). Done: a458c35,
     Mimir finds Dagda (MIMIR_DAGDA_VERSION 0.8.6, MIMIR_DAGDA_COMMIT
     087326d6f, built on node-c against Dannan efd28c4f with only
     DAGDA_DANNAN_MINIMUM raised; it does not keep 0.16.0's slot floors, so
     its stores are thrown away); the simulated cluster's root gives a node
     a DurableStore on its own sim::Disk (Acceptors::durable); two tests in
     cluster_durable_test.cpp, red on MemoryStore (COMPLETED). Next, in
     order, per the maintainer's two rulings of 2026-12-23 (Decisions):
     a. Done, f7a7347 (COMPLETED): mimir-node reads its cluster settings
        through Dannan's reader; the old names are refused, naming the new.
     b, c. Done: custody and the durable store in the root (COMPLETED).
     Dagda's interim rule (the coordinating session, 2026-12-23, until
     Dagda 0.10.0): a Dagda object named from an agreement register must
     also be named from a Dagda register or head space, or stay claimed
     while named. Mimir's values live in the acceptor store itself, never
     as Dagda objects, so nothing is affected; a future spill of large
     values to Dagda objects must follow it.
- **Owed:** 0.2.3's gate log recounted per block on node-a, a
  three-way comparison with 0.2.2 and cd5d06a, with the reason for any
  category that differs.
- **To do when work resumes, from Dannan's split (Decisions):** the refusals
  for long keys and channels stop naming Dannan 0.16.0 as the fix and name
  0.17.0 (code, tests and docs that quote them); the transaction-size one
  names neither release, since Dannan dropped that work (below).
- **At the repin to Dannan 0.16.0: a timer can be cancelled** (the
  coordinating session, 2026-12-25; landed on Dannan's develop at 92b859af, the
  shape final). contract::Schedule and
  dannan::Time::after return contract::Cancel: never empty, safe from any thread, safe
  twice and after the run; a cancelled task never runs and is dropped. The
  one provider found in Mimir is HeldTime::after in
  mimir/test/checkpoint_fakes.h (feature/checkpoints only), which must keep
  that contract, tests red first: cancelled twice, cancelled after the run,
  and a cancelled task never firing. Calls that drop the result compile
  unchanged (Dannan confirms).
- **At the repin to Dannan 0.16.0: Mimir's message types become names**
  (Decisions, 2026-12-20). commit_notice (600) and shard_names (601), in
  mimir/cluster/agreements.h:43-46, are registered by name only; Dannan
  derives each 64-bit number from the name. The API comes from Dannan once
  built. No mixed 0.2.x and 0.3.0 cluster is planned for.
- **At the move to Dagda 0.10.0 (layout v20): every claim names its space**
  (the maintainer's choice for Dagda's collection fault, 2026-12-21, relayed
  by the coordinating session). Holders keep the references and spaces say
  when they end. Mimir has one claim site, the RegisterOp::put with refs in
  DagdaCheckpointStore::commit (dagda_checkpoint_store.cpp:124). Told to
  Dagda, from the code: a node can hold DATA with checkpoint_space unopened
  (opened on its first checkpoint write or a restore), and Mimir never ends
  a space. Nothing is designed round it. Dagda's contract, 2026-12-21
  (designed, not built): Dagda names the space itself on a register put with
  references, so that site needs no change; Mimir calls none of
  Claims::retain, Claims::retain_data_here or Objects::remove, whose old
  forms are deprecated. A node that has written a 0.10.0 claim cannot go back
  below 0.10.0; no Mimir release has written an older one.
- **Dannan's gossip fault (a dead node listed ACTIVE for up to dead_after;
  mended for 0.16.0) needs nothing here:** read in 0.2.1 and 0.2.2, Mimir
  never calls partition(), and its uses of the active list cost delay only
  (MIMIR NODES can list a dead node). Told to the coordinating session.
- **Large values: in 0.3.0 again (Decisions, 2026-12-23), over a 1 MiB
  inline limit; the design is to be brought up to date.** What follows
  is the state before that ruling. They go in Dagda, committed by
  reference; build/designs/large-objects-proposal.md has the design, what it
  waits on and what is still undesigned. Dagda, 2026-12-16: the maintainer
  confirmed to it that the upload lifecycle is in the release after 0.9.0,
  not yet designed there, with no number or date. 0.8.6 is tagged, its
  packages building; the majority register commit is on its develop for
  0.9.0, unreleased (RegisterOptions::majority); DurableStore v2 is planned for 0.9.0, after Dannan 0.16.0,
  not built. Dannan's forwarded transactions are on its develop. So 0.4.0
  waits for a Dagda release after 0.9.0. Dagda, 2026-12-20: work on 0.9.0
  itself is stopped by the maintainer's order of 2026-12-16 (only work other
  projects wait on goes ahead); Dagda is asking the maintainer whether Mimir
  0.3.0's need lifts it. Dagda reviews the proposal when its
  work starts.
  - Still to design here: a transaction of many values each small enough to
    stay inline but together over one message (120 MiB by default) or 256
    MiB. Likely the largest go to Dagda until the rest fit.
  - Not cured by it: over 4,096 names in one shard in a transaction (4,095 in
    the first; so 4,095 in all at `shards: 1`). A stated gap unless ruled
    otherwise.
- **M3 above 256 shards (Decisions, 2026-12-16):** FLUSHALL, FLUSHDB and
  SWAPDB are refused there in 0.3.0 with a clear error, and the docs say so.
  Dannan lifts its 256-part cap per transaction in 0.17.0 (piece registers,
  record format 2 behind an advert; a shared ask with Kvasir, the
  coordinating session, 2026-12-23); the refusal stands until then, and its
  text names Dannan 0.17.0 as the fix.
- **With M2, not before:** when scripts widen onto undeclared keys, the docs
  state in the same change, as a known gap against Redis, that such a script
  can starve under contention until Dannan 0.17.0 widens in place. Today's
  code does not widen, so the docs say nothing of it yet.
  AWideningScriptIsNotStarvedByOlderTransactions is DISABLED_ until then.
- **Then, in order (accepted by the coordinating session):** the same-shard guarded EXEC, red first
  (an EXEC whose watched keys share the one written key's shard becomes
  Registers::change with one guard per watched key, the changed_at read
  at WATCH; say how many of the 113 ruling 35 refusals it removes); a
  DISABLED_ test for a watched name forgotten between WATCH and EXEC.
  Cases c, d and f stay DISABLED_ until Dannan's multi-slot guards (its
  item 6); the coordinating session says when they land.
- **Then:** transact() for EXEC and multi-key EVAL, enabling 42cb9e2's tests; lift
  the strict whole-keyspace refusal on names(), enabling
  AStrictDbsizeInsideAWritingExecCountsItsOwnCreate; tell the hosted site
  when transact() lands. Then M5 (b) to (d). Order accepted by the
  coordinating session.
- **M5 (build/designs/m5-keyspace-view.md, accepted), each step test
  first:** (a) above; (b) onto Dannan's notices and anti-entropy (2.2),
  the section 6 intent handling moving with them, `cluster.anti_entropy`
  30 s; (c) the `keyspace_page` route, remote shards and peers instead of
  LOADING (2.3, 2.5, 2.7, 2.8), its fuzz target, the KEYS over more than
  1024 keys test; (d) the overlay inside a writing EXEC (2.10), enabling
  948afd0's plain tests and removing 3171e5f's refusal for plain
  connections. Section 7 is a known gap until (d) (overview, LLMS.yaml).
- **Owed to the coordinating session:** M2, M3, M4 refreshed against
  wt-durable and Dannan develop, re-expressed on Registers, carrying
  every ruling and answer in Decisions (2026-12-14): the one-slot guard
  split, M3's lazy-plus-periodic cleanup with bounded passes, the held
  transaction parts with their txn_state() fallback, and the tests named
  there (AWriteRacingAFlushIsAppliedOnce,
  AWriteLandingAfterTheFlushAndItsFirstSweepIsReclaimed,
  AKeyOfANewerGenerationSeenBeforeItsTableIsKept,
  AScriptReadingManyKeysAndWritingOneCommits,
  AScriptReadingManyKeysAcrossShardsAndWritingOneCommits,
  AWritingExecOverSeveralShardsIsNeverSeenTornByAPlainRead plus one
  dropping a part's notice, AWideningScriptIsNotStarvedByOlderTransactions,
  AClosedConnectionsTransactionNeverTouchesItsState). Line references
  refreshed after step (a) is committed.
- **Waiting on others:** Dannan 0.16.0 (multi-slot guards, AppliedWindow 5(a) with 5(c), the fn lifetime rule,
  orphan-adoption notices, transaction id and count in part notices, the
  64 MiB fix and the size-scaled deadline); Mimir 0.3.0 waits on it. On its
  develop: 8926159a (AppliedWindow release, note_all, format 3,
  retire_departed, the done guarantee), fc4f6da3 (fn lifetime; registers.h
  ABI), 6af45fb7 (resolved_txn, resolved_count, orphan notices). Dagda's
  DurableStore v2 is merged on its develop (991539310), but Dagda 0.9.0 is
  built on Dannan 0.15.0 (SameMinorVersion, libdannan.so.0.15) and Mimir
  0.3.0 needs 0.16.0: one process cannot load both, so 0.3.0 needs a Dagda
  release on Dannan 0.16.0 carrying DurableStore v2. Dagda, 2026-12-23: the
  first is 0.10.0 (it repins only at a minor; 0.9.x stays on 0.15.0), with
  DurableStore's contract unchanged but its records gaining SlotState's
  stamp_floor and forget_floor, a 0.9.0 store upgraded in place. Whether to
  pull that forward is the maintainer's and the coordinating session's
  (Dagda raised it with the latter). Mimir 0.3.0 cannot ship on DurableStore
  before it.

- **0.2.3 is dropped and gone (the maintainer, 2026-12-13: "Drop is
  completely.").** Tag deleted on both remotes; the staged debs are in
  `build/dropped-0.2.3/`. Checked 2026-12-14: the served index (InRelease
  of 2026-12-13 17:00:16Z, good signature from the archive key) lists
  mimir 0.2.0 to 0.2.2 only on both architectures, and the 0.2.3 pool
  files answer 404. The live nodes stay on 0.2.1 until the 0.3.0 window.
- **Release rule (the maintainer, 2026-12-13):** a release only for new
  functionality or something that needs it; or, for software in use, one
  patch batching its bug fixes. A version request names which.
- **0.3.0's scope is ruled (the coordinating session, 2026-12-13; Decisions).**
  The changelog is folded to it (248f67d, feature/durable-store). The CMake project version on develop still
  reads 0.2.3; it changes only with the coordinating session's yes (ask at
  the release, naming 0.3.0). Atomic multi-key writes are now in 0.3.0
  (Decisions). Their design addendum is accepted
  (`TODO/2026-12-13-0.3.0-transactions.md`, 3a6c6cd: EXEC and multi-key EVAL through
  transact(); its section 4 now says Mimir has no cap of its own and the
  remaining bounds are Dannan's until Dannan 0.16.0). Then tests first,
  each seen red.
- **0.3.0's scope, settled (the coordinating session, 2026-12-13).** The
  maintainer's rule: "if they need functionality that isn't there, they
  hold. If they can build on 0.15.0, they should, now." In: the ruled
  scope; the transactions and active repair; the registrar off plaintext
  AUTH (Mimir's part); what atomic commit unblocks (flushes, SWAPDB, SORT
  STORE, ACL SETUSER and DELUSER in MULTI, the AthenaSIP scripts); stage 2's
  owed items; P0 and IoC (Hash and Entropy ports, the root split); only the
  Dannan shared pieces 0.15.0 already has; GitHub CI. Held (need what does
  not exist yet): retiring the relaxations (zero use counts), values over
  the inline limit (Dagda's collector answer), the 0.16-only fixtures and
  the six orders, the Tir Admin plugin, routing and placement (Dannan
  0.16.0). Descoped (the coordinating session, for the site's persistence
  ASAP): stages 4 and 6 and the Lugh plugin. Struck: stage 5 on Dagda's
  registers.
- **0.3.0's order (2026-12-13):** the IoC check (building); the move to
  Dannan 0.15.0 with the audit's removals, counts_for, clock_in_bounds and
  the shared pieces it has; GitHub CI on develop and main (moved up by the
  coordinating session, so every later step runs against it); the active
  store repair; transaction tests red (among them the hosted site's
  MULTI/EXEC over SET, SET EX, DEL, SADD, SREM, ZADD, ZREM on several keys,
  its 0.5.0 need; it is told when transact() lands. Its sign-in throttle
  uses two single-key EVALs, which work today),
  then transact() for EXEC and EVAL, then what it unblocks; the MIGRATE and
  writing-EXEC bugs; P0 (Hash and Entropy ports, the root split, the IoC
  breaches); stage 2's owed items; the post-quantum TLS and the registrar's
  relaxation; DurableStore on Dagda 0.9.0 (steps 3 to 5); the release.
- **0.3.0 in progress on `feature/durable-store`** (worktree
  `build/wt-durable`, off develop 5e18bc2). The design is accepted
  (`TODO/2026-12-13-0.3.0-design.md`, 8c12d7c). It releases on Dagda 0.9.0
  and Dannan 0.15.0. Tests first, in order:
  1. Space serves the AcceptorStore it is given (a fake records the calls);
     the root builds the store. Done, f75c97c (full suite 491 passed, 34
     Differential skipped, 0 failed; cluster 51/51; node-a, image
     `mimir-dev:trixie` on Dannan 0.14.1). At the move to Dannan 0.15.0,
     finish_recovery's view fill must add `agree::counts_for(state,
     held.slot.served->version)`, as 0.15's each_held does; nothing fails
     without it.
  Added by the ruling, tests first and each seen red: MIGRATE answering OK
  when removing the moved key failed; DBSIZE, KEYS, SCAN and RANDOMKEY in a
  writing EXEC. Cut: the retired-settings refusal and the checkpoint INFO
  fields (never released).
  1a. An IoC check test, as Lugh's `lugh/test/node_ioc_check_test.cpp`
     (`mimir/test/ioc_check_test.cpp`, uncommitted). Seen red: 12 hits
     (Fanout's steady_clock, Database's steady_time_source fallback and
     random_device, bare std::mutex in three Gathered structs). Fixed, all
     but random_device: Database requires a time source, Fanout takes one,
     the Gathered structs use Dannan's Mutex. Committed 311c727 (node-a,
     Cluster/Command/Server/IocCheck: 399 ran, 398 passed, the check's only
     hits acl_commands.cpp:199 random_bytes and database.cpp random_device).
     The check itself stays uncommitted until those move onto Dannan
     0.15.0's Entropy port at the move, when it lands green.
  1b. Pub/sub over Dannan's topic bound (the coordinating session's ruling):
     Dannan's invalid_argument escaped SUBSCRIBE (seen red,
     AChannelOverDannansFanoutBoundIsRefusedNamingIt). Fix written:
     PubSub::uncarried, set by Fanout; SUBSCRIBE, PSUBSCRIBE, SSUBSCRIBE,
     PUBLISH and SPUBLISH refuse naming Dannan 0.16.0; a long key's event
     stays on its node, counted (events_uncarried, not yet in INFO); the
     routing step skips it. Committed 199415e (node-a, Cluster/Command/
     PubSub/Server: 396 ran, 396 passed).
  1c. Capability audit sent to the coordinating session (2026-12-13; table
     in build/cap-audit-2026-12-13.md): D1-D4 Dannan 0.16.0; M1-M14 Mimir,
     awaiting its ruling on which go in 0.3.0 (recommended M1 multi-key
     writes on transact(), M6, M8 script time limit, M9 SET IFEQ, M11
     CONFIG, M12 introspection, M13). CLAUDE.md carries the principle (the
     maintainer's yes; CLAUDE.md is globally ignored, so a local edit).
     Ruled: all fourteen in 0.3.0 (Decisions). In hand: the 0.15.0 move
     (image mimir-dev:trixie now on Dannan 0.15.0, the old one kept as
     trixie-d14; no Dagda is built on 0.15 yet, and Mimir does not link it
     until DurableStore); the designs for M2, M3, M4 and M5; the command
     table against commands.json (Mimir's 236 names in
     build/mimir-commands.txt; Valkey's list to take from a Valkey 8.1.1
     container's COMMAND LIST and COMMAND DOCS when a core is free). The
     token check is answered (Decisions).
  1d. The 0.15.0 move is done and pushed (4e69440, IoC check 0f00f0b,
     feature/durable-store; full suite on node-a 531 ran, 497 passed, 34
     Differential skipped, 0 failed). GitHub CI is done (below). Next in
     order: the active store repair; then the transactions.
  1g. The command table against Valkey 8.1.1, probed 2026-12-13
     (build/cmd-probe.sh and cmd-probe2.sh, one container on node-a; the
     dumps are in build/cmd-probe/). Commands: Valkey's 242 all present,
     plus MIMIR. Subcommands: Valkey's 137 all answer except MEMORY STATS.
     Argument tokens added in 7.x and 8.x: all present except SET IFEQ
     (already a known gap). COMMAND INFO is where the gaps are, and they
     matter to clients that take key positions from it:
     - no key specs (element 8) on 180 commands, and no subcommand entries
       (element 9) on any container command;
     - movablekeys missing on the 25 commands where Valkey derives it from
       key specs (EVAL family, FCALL family, the MPOP and Z-set
       set-operation families, SINTERCARD, XREAD, XREADGROUP, MIGRATE);
     - first, last and step: GEORADIUS, GEORADIUSBYMEMBER, SORT and SORT_RO
       give 0 0 0 where Valkey gives 1 1 1; OBJECT, XGROUP and XINFO give
       2 2 1 where Valkey, a container, gives 0 0 0;
     - container flags are the union of their subcommands' (CONFIG adds
       admin, loading, noscript and stale; MEMORY, OBJECT and XINFO add
       readonly; XGROUP adds write; SCRIPT and FUNCTION add noscript), where
       Valkey's container carries only its own;
     - flags otherwise: EXEC says skip_slowlog where 8.1 says
       skip_commandlog; MULTI and WATCH lack no_multi; WAIT and WAITAOF lack
       blocking; ECHO lacks loading and stale; EVAL, EVALSHA, FCALL, PFCOUNT,
       PUBLISH and SPUBLISH say may_replicate, which Valkey does not;
     - request and response tips missing on 42 commands.
     COMMAND DOCS answers an empty map today (connection.cpp). Ruled (the
     maintainer through the coordinating session, 2026-12-13): it serves
     the full argument structure written from the specification, with
     summaries in Mimir's own words and no Valkey text. Smaller: CLIENT NO-EVICT, CLIENT
     NO-TOUCH and MEMORY USAGE with no argument say "syntax error" where
     Valkey reports the wrong number of arguments. Accepted (the
     coordinating session, 2026-12-13): one change in 0.3.0, tests first,
     covering all of the above and MEMORY STATS. No 0.2.x patch: the key
     positions are read only by cluster-mode clients, which cannot attach
     to Mimir because it refuses CLUSTER SLOTS, SHARDS and NODES. Mimir's
     own routing and ACL checks use its key functions. It is placed after
     GitHub CI.
  1h. Redis Cluster clients cannot attach (CLUSTER is refused), and this
     was not among the fourteen. Proposed as M15 to the coordinating
     session, 2026-12-13, and accepted the same day: design first, with its
     limits set out against Valkey's. The gate is a test client, the
     differential check against Valkey 8.1.1, and valkey-cli -c and
     valkey-cli --cluster check on three nodes driven from GoogleTest, with
     a membership change mid-run. redis-py RedisCluster is in the gate too,
     run as a subprocess (the maintainer's exception, Decisions). Shard-aligned slot ranges are a later
     speed-up, not part of M15. The design, Mimir only, for 0.3.0:
     - every node derives one slot map from the agreed membership, the
       slots split evenly in node-id order and the other members as
       replicas;
     - never MOVED or ASK, since every node serves every key;
     - no CROSSSLOT;
     - CLUSTER SLOTS, SHARDS, NODES, INFO, MYID, MYSHARDID and KEYSLOT
       answered, COUNTKEYSINSLOT and GETKEYSINSLOT after M5;
     - READONLY, READWRITE and ASKING return OK;
     - the operator commands refused, naming Dannan's admission;
     - a cluster register of client endpoints, with
       cluster-announce-ip and cluster-announce-port.
  1e. Four design drafts in build/designs/, all written and reviewed:
     m5-keyspace-view (views converge on Dannan's notices and anti-entropy; a
     shard not whole here paged from a replica; strict reads need
     Agreement::list), m4-write-rate (each node forgets its own finished
     operations; one round per key per node carrying a batch; cap 16,384
     configurable), m2-script-keys (footprint closure inside transact()'s fn,
     decline and widen; rescinds ruling 36), m3-flush-swap-move (a dbtable
     register mapping logical to physical databases; FLUSHDB/FLUSHALL one
     change of it; MOVE, COPY, MIGRATE through transact(); SWAPDB needs a
     Dannan guarded change, refused until then). Next: send all four to the
     coordinating session with their Dannan asks; the questions that reopen
     rulings were answered by the maintainer (Decisions: 36 rescinded, the
     overlay); acceptance and the Dannan asks wait on the coordinating session.
  1f. The rest of the audit's gaps: M1 (multi-key writes) goes with the
     transaction step; M6 to M14 follow the transactions, in table order
     (build/cap-audit-2026-12-13.md), each test first.
  2. The disk view reader (section 3a). First half done, b4e1298: a record
     that does not decode is refused, its shard logged and kept unsure,
     named reads of it strict, whole-view reads LOADING (test
     ADamagedRecordInTheStoreIsReadFromAMajority, seen red; cluster 52/52,
     full 526 ran, 492 passed, 34 skipped, 0 failed, node-a). Second half,
     ruled: active repair with no restart (addendum
     `2026-12-13-0.3.0-transactions.md`, section 8, accepted), the excess
     over 16 kept-aside records counted and logged. Dannan answered
     (2026-12-13, Decisions): on 0.15.0 the store must not answer a damaged
     or default state; repair is ready() false (the node abstains in every
     slot), catch_up the damaged slot's names, ready() true. The first half
     leaves the damaged bytes in the acceptor state, so they can still win a
     prepare: a defect the second half closes, its test first.
     Second half done (acc839a, feature/durable-store): the repair, green,
     in COMPLETED. Recovery's own catch-up already writes every name the
     others hold whole, so damage on disk at restart is healed there unseen;
     the repair takes what that misses. LOADING names a failed repair
     (e2bff4a). Still to do here: kept-aside bytes (16 at most, 1 MiB each,
     a debug command). A fill at a ready start (DurableStore) will need a
     store wrapper. Damage the catch-up heals unseen is a Dannan and Dagda
     ask (the store reports names failing their check on any load, catch_up
     passes on those it overwrote); the coordinating session carries it in
     the batch with the four designs. Mimir does not decode every value
     itself (coordinating session, 2026-12-13).
  3. Restart with a ready store; then with a lost store, on
     `Agreement::recover`; then the whole-cluster restart on SimNetwork with
     the fake FileSystem.
  4. The inline limit is ruled at 1 MiB (Decisions, 2026-12-23), so no
     measurement between 8 and 64 MiB is owed; redo the memory sum for
     the coordinating session at 1 MiB.
  5. The restore tool and its digest command, against a fake.
  Dagda 0.9.0 is not out: write against MemoryStore behind the interface
  until DurableStore can be linked (the build servers have Dagda 0.8.2).
- **0.3.0's scope as designed** (under review, above; the design is the detail):
  Dannan 0.15.0 (wire v3, post-quantum only), Dagda's DurableStore, the
  post-quantum client TLS and relaxations, MigrateClient's timer mended with
  a fake, the clock-sync unit (`Wants=`/`After=time-sync.target`, read back
  with `systemctl show` in the package step), `ServerBed::wait_until`
  replaced by a closed-connections signal, the one-Dannan check moved into
  `tools/ci.sh package`. The store's `max_value_bytes` follows the 1 MiB
  inline limit (the maintainer, 2026-12-23, in place of 2026-12-13's); `fresh` only
  from Mimir's own record of founding or a new node id
  (`../dagda/build/durable-contract.md`). After 0.3.0, on Dannan 0.16.0:
  TellingTime onto SteppedTime's waits, and named orders 2, 3, 5, 6, 7 and 8
  on `SimNetwork::hold` (the seeds loop stays until then).
- **The Tir Admin plugin is raised in priority (the maintainer,
  2026-12-23, to every Tir stack session, relayed by the coordinating
  session: "Your Tir Admin plugin should be higher priority.").** How
  much he did not say; the coordinating session reads it as ahead of
  work off the critical path, after the run in hand. Mimir's reading:
  the design note and what needs no cores start now, beside the waits;
  6b, 6c and the redesign keep their place. **Ruled since (Decisions):
  it ships in 0.3.0, the key browser after the first cut, the packaged
  listener on at loopback.** The design note, now draft 3 with a
  "Ruled" section, is build/designs/admin-api.md (scratch): a
  second HTTPS listener on dannan::admin (the
  kit is in the pinned Dannan develop, so the API builds ahead on
  feature/admin-api off feature/durable-store); scopes, routes,
  redaction, tests and order are in it.
  The coordinating session read draft 1 and found it sound in shape,
  with seven findings; draft 2 mends them and is with Tir Admin and
  Dannan since 2026-12-23. **No admin code before both answer** (the
  coordinating session). Decided in draft 2, with reasons:
  one internal client that is no ACL user runs every change, the
  route's scope the only gate (this API administers and repairs ACLs,
  so the ACL cannot gate it); `mimir:read` shows no user data (slow
  log arguments and ACL log key names need `mimir:data.read`; secret
  arguments masked under every scope); each route states its reach,
  node or cluster (ACL is the cluster's by agreement; CONFIG SET,
  CLIENT KILL and the resets are this node's); lock-out as RESP has
  it, the admin API the way back; the log resets under
  `mimir:diagnostics.write` without step-up (evidence, not access or
  data); the event stream is a reading, latest only for a slow
  reader, bounded per subject and in all, configurable; INFO and the
  lists split into a typed model and two renderers, so Mimir adds no
  text reader. Open, asked: Tir Admin for the library tag, missing
  components and the registry entry; Dannan for whether stream bounds
  and the two-certificate listener are the kit's, and what changed in
  the kit since the pin; both for whether a node token stays refused
  on step-up routes (the coordinating session recommends it does;
  Dannan agrees, 2026-12-23: a mark on a token would be a secret
  asserting a sign-on that never happened, and a program that must
  call such a route gets a credential from Lugh; Tir Admin agrees,
  with which routes ask being the operator's setting, on by default,
  so a cluster with no Lugh can still change ACLs here; Dannan
  answers the rest and reviews after its gate of four is running);
  **draft 3 (2026-12-23) takes Tir Admin's three changes**: actions
  (POST .../kill, .../reset) in place of DELETE without If-Match;
  stream bounds raised to 64 a subject and 1024 in all; `admin.step_up`.
  Tir Admin agrees to the rest and to code starting; it answered: pin
  tir-admin-ui 0.1.7 (it has Overview and the Dannan screens), one
  DetailPanel an INFO section, the rate tile written in the plugin
  and offered to the library, the registry entry's form (in the
  note). **Next, behind 6b and 6c (the coordinating session's yes):
  the typed models (INFO, CLIENT LIST, SLOWLOG, ACL LIST, ACL LOG,
  CONFIG GET) with the text byte for byte, the redaction list, the
  handlers over them, red first, on feature/admin-api.** The
  worktree is build/wt-admin (feature/admin-api at ef4954f, nothing
  written or pushed yet; `basemind scan` was run in it). **Step 0
  cleared 2026-12-23 (the coordinating session, told the findings):
  SLOWLOG is a stub** (GET empty, LEN 0; nothing kept) **and INFO
  lacks commandstats, total_commands_processed, ops a second,
  total_connections_received and used_memory**; both Mimir's own
  gaps against Valkey, both mended as step 0, red first. Its three
  conditions: (1) the slow log and the counters are per node, in
  memory and bounded, and the API and the docs say so in those
  words (SLOWLOG GET on a node is that node's commands, as in
  Valkey Cluster; no figure pretends to be the cluster's);
  (2) redaction is tested from the command table, not a hand list:
  a test that fails when a command marked as taking a secret is
  added without its redaction, covering CONFIG SET of the
  requirepass and masterauth forms and whatever carries Dannan's
  `admin.users` forms; (3) time only from the injected time source
  and wall clock, instantaneous_ops_per_sec tested by stepping;
  used_memory says exactly what it measures, no invented number.
  Read so far for it: MONITOR already redacts through
  `redacted(args, i)` in database.cpp (just above
  Database::feed_monitors at about line 756), a function over the
  arguments, so the slow log shares it and condition 2 becomes a
  mark in the command table that it is checked against;
  command_server_test.cpp has a TickingTime clock (each reading a
  tick later) that the LATENCY HISTOGRAM test passes as
  settings.time, the way to give a command a known duration.
  **Owed to Dannan, not yet read (2026-12-23):** its Codec chain
  design note, draft 1, ../dannan/build/designs/codec-chain.md,
  which the coordinating session reads before any code. Two
  questions in it for Mimir: is Mimir's summary a function of the
  value alone and advanceable by a delta without the value, for
  each kind of delta Mimir sends (the default SHA-256 cannot be),
  and for which deltas will chain answer nothing. It also states
  what a quorum keeping on chain alone costs when a delta does not
  apply (the committed value held nowhere), and offers, for the
  0.17.0 batched round, that the accept carry the summary and
  length the delta leaves so an acceptor checks its chain answer at
  the keep. **The coordinating session has read it (2026-12-23):
  accepted in its narrow shape for 0.16.0, with one hold from the
  maintainer's ruling that night on Dagda's split ("accept the loss
  - no"): no durable store ships keeping a delta without applying
  it, on the codec's word alone, until either Dannan 0.17.0's
  accept carries the proposer's summary and length for the acceptor
  to check, or the owner's written argument that the case cannot
  arise has been read by the coordinating session and put to the
  maintainer** (what the summary is; that it is a function of the
  value alone; that every merge write outside agreement changes
  it; that apply is deterministic; the property test and fuzz
  target). **Mimir owes now:** answers to Dannan's two questions,
  and what 0.3.0 loses in time if chain-alone waits for 0.17.0, as
  a figure marked measured or estimated. **Answered 2026-12-23, to
  both (no ruling back yet):** Mimir's shipped code sets no codec
  and sends whole values, so nothing built depends on chain; the
  answers are the redesign's 4.2.2. (1) As 4.2.2 was worded (a
  hash of the summary before and the effects) the summary is not a
  function of the value alone; mended in the design: the record
  carries its summary in a fixed field and summary(value) reads it
  out. (2) Every agreement delta advances it without the value: a
  delta is the command's settled effects, which state the length
  they leave; chain answers nothing only for a delta its decoder
  refuses. So the proposer's summary and length already ride in
  Mimir's delta, and 0.17.0's check in the accept adds a second
  decoder, not a new fact: Mimir's way out of the hold is the
  written argument. (3) A gap the note found, Mimir's to design:
  merge writes outside agreement must change the summary but reach
  replicas in different orders, so that part must be order-free
  (from the merge stamps the record carries), not chained. Until
  it is designed the written argument is not offered. (4) The
  figure, ESTIMATED: only agreement writes to values over 4 KiB on
  a durable node pay; each accept reads, applies and hashes the
  whole value, about 0.1 ms at 64 KiB, 0.4 ms at 256 KiB, 1.5 to
  2 ms at 1 MiB on a build server, against the design's 3 us a
  name; ephemeral writes, locks and counters lose nothing. Dagda's
  measurement of its keep would replace the estimate.
  **Ruled by the coordinating session the same night (see
  Decisions):** 0.3.0 applies at every keep on a durable store, no
  chain-alone; chain-alone follows the written argument. Mimir told Dannan that count-and-go-on-by-apply
  suits it (a chain_faults() count that fails Mimir's suite).
  **Owed by Mimir, with the redesign's design text:** the
  order-free merge part of the summary; then the property test and
  the fuzz target on the delta decoder. 
  **Step 0's first part is done (COMPLETED, 2026-12-24):** the slow
  log, COMMANDLOG slow and the run's own time, committed on
  feature/admin-api. What the Valkey 8.1.1 probe showed
  (build/admin/slowlog-probe.out, untracked; its INFO stats, memory
  and clients sections from line 745 are the INFO model's fields)
  and the next parts need:
  - COMMANDLOG large-request and large-reply each have their own
    numbering from 0; the value is the request's or the reply's
    bytes on the wire (SET big <40 bytes> is 69, GET small 24; GET
    big's reply 47); at or over the threshold is logged, after the
    command ran (the CONFIG SET of the threshold to 20 is entry 0
    at 70 bytes; COMMANDLOG GET -1 large-request logs itself in
    both); -1 and 0 are accepted for the two byte thresholds. The
    four settings' lower bounds are not probed: the next probe.
  - INFO commandstats: `cmdstat_<name>:calls=,usec=,
    usec_per_call=N.NN,rejected_calls=,failed_calls=`, subcommands
    as `config|get`; calls counts every run, failed ones too (INCR
    on text: calls=1, failed_calls=1); an arity refusal is
    rejected_calls on that command and no call (set: calls=2,
    rejected_calls=1); an unknown command has no line. INFO
    errorstats: `errorstat_ERR:count=3` (the refusal, the failure
    and the unknown command, by the error's first word). INFO
    stats: total_commands_processed counts runs only (8, the
    refusal and the unknown command left out), total_error_replies
    3, unexpected_error_replies, rejected_connections,
    keyspace_hits and misses, expired_keys, evicted_keys,
    total_connections_received, total_net_input_bytes and
    output_bytes, total_reads_processed and writes_processed, the
    four acl_access_denied counters. CONFIG RESETSTAT counts itself
    after the reset.
  **The counters' probe (2026-12-24, Valkey 8.1.1; the output is
  build/admin/stats-probe.out):**
  - Rejected, with no call: arity (`CONFIG GET` bare under
    `config|get`, `CONFIG` bare under `config`), NOAUTH, NOPERM, OOM,
    MULTI or WATCH inside MULTI. An unknown command or subcommand is an
    error only. A queued command is counted when EXEC runs it.
  - EXEC: a command failing inside is failed for itself, not for exec;
    EXECABORT, and EXEC or DISCARD without MULTI, are failed calls.
    MULTI, DISCARD, WATCH and UNWATCH each count a call.
  - Scripts: an error from redis.call, or from redis.pcall and then
    returned, is failed for the inner command and for eval, and counted
    once in errorstats; one that pcall swallows is failed for the inner
    command only. A wrong arity inside is rejected for the inner
    command. A script's own error (error_reply, a raise, a compile
    error, NOSCRIPT) is failed for eval, counted once.
  - A blocking command counts one call when it ends (served or timed
    out), none while parked or if its client is killed; served onto a
    wrong type it is failed. A command CLIENT PAUSE held counts once.
  - An error's name is its first word, ':' as '_'; past 128 names the
    rest go to errorstat_ERRORSTATS_OVERFLOW, total_error_replies still
    counting all.
  - INFO alone and `default` show Errorstats, not Commandstats or
    Latencystats; `all` and `everything` show all three, headers even
    when empty. CONFIG RESETSTAT clears keyspace_hits and misses, not
    the acl_access_denied counters.
  - Not known: how a refusal in RESP2 subscribed mode counts (that case
    of the probe failed to send).
  **The code's shape (2026-12-24, from reading every site):**
  - Per full name {calls, time, rejected, failed}, an errors map with the
    128-name limit, and total_error_replies and
    total_commands_processed, beside `_latency`; Called holds the same
    kept with a run by agreement, merged where forget_waiter merges its
    latency. reset_latency_locked becomes the reset of all of them.
  - forget_waiter is given the reply, none when the connection is gone:
    then nothing is counted, latency and slow log included.
  - Call gets a mark that its error is counted already. scripting.cpp
    sets it when the error it answers came from a command it called
    (the error table carries a field saying so, which on_error and
    write_reply read); ran_locked then counts the failure and not the
    error. For a run by agreement the mark is kept in Called.
  - A handler's refusal of a subcommand is told apart in ran_locked: a
    name ACL does not know (Acl::known false) is an error alone; an
    arity error naming exactly the command's own full name, one with a
    '|', is rejected. Any other failure (MSET's odd arguments) is failed.
  - The counters are a value type of their own in a new header,
    mimir/command/command_stats.h: ran, rejected, error, merge, clear.
  - call_command's own refusals (unknown command, arity, noscript,
    read-only, ACL) are counted as errors there and their table marked,
    so that one pcall swallows still counts once.
  - MIGRATE's failure is known only in finish_migrate: its call is
    counted when it is accepted, its failure and error there.
  - latencystats needs finer steps than LATENCY HISTOGRAM's: a sparse
    map of HDR buckets at two significant digits, as Valkey's (values
    below 256 ns exact, then 128 buckets a doubling), read at 50, 99 and
    99.9 (latency-tracking-info-percentiles, a setting Mimir lacks).
  **Where the code goes:** ran_locked is given the reply (a leading '-'
  is a failure); refusals in execute_one and run_locked go to one
  function for rejected calls, and the unknown-command and arity ones
  come before the lock is taken, so they must take it; a waiting
  command's reply is known in decided, decided_keys, read_strictly,
  watch_strictly, serve_ready and cancel_wait; what a run inside an
  agreement counts is held in Called, as its latency is, since the run
  may be made again; scripting.cpp's call_command checks arity itself,
  before run_locked, and its error table must carry that the error is
  already counted; connection.cpp `info` treats `default` as
  `everything`, which commandstats must not.
  **Next for step 0, in order:** (1) done; (2) the
  table's mark for secret arguments, so `redacted` is driven from
  it; (3) the INFO and CLIENT LIST models; (4) COMMANDLOG
  large-request and large-reply on the CommandLog class, after
  their probe. CONFIG SET's secret values (requirepass, masterauth
  and the like) are not Mimir settings, so nothing hides them;
  `admin.users` is redacted with the admin listener's settings,
  test first.
  ACL and
  CONFIG are typed already; INFO (connection.cpp `info`) and CLIENT
  LIST (`client_line`) need a model and a renderer; a command's run
  is timed at LatencyRun in Database::execute_one, where the slow
  log and commandstats hang.
  **Dannan, ahead of its full review (2026-12-23, at its develop
  eb23c577):** the kit's password sign-on reads `admin.users` from
  the node's config, each an Argon2id PHC string, a secret for the
  redaction walk and CONFIG GET, and `admin.verifier` gains a third
  kind (its note: ../dannan/build/designs/admin-password-sign-on.md);
  ApiOptions has stream_idle, stream_total and stream_queue_bytes
  and no count of streams, so `admin.streams_per_subject` and
  `admin.streams` are Mimir's own options until the kit has them
  (Dannan will say); the two-certificate listener is
  listen::CertificatePaths chain and key (ML-DSA or SLH-DSA) with
  classical_chain and classical_key (the ECDSA pair) under
  ClassicalTls::certificate, a named Relaxation that warns each
  handshake, and the config key names are Mimir's to choose;
  `<service>:admin` including the other scopes lands in the kit
  (fix/admin-scope-includes) after its gate of four: Mimir writes
  none.
  **Dannan's review as the kit's owner (2026-12-23): agreed as a
  design; listener, TLS config and stream code may start.** Its
  changes are in build/designs/admin-api.md: the relaxation is a
  crypto::Relaxation Mimir's root builds and hands to
  ClassicalTls::certificate, `refuse` from
  `tls.relaxations.<name>.refuse`, and nothing counts its
  handshakes (none required); the packaged self-signed pair goes in
  `chain` and `key` and WARNs every handshake, loopback or not,
  which the packaging docs must call expected; `admin.step_up`
  becomes the acr list the marked routes accept with a max_age
  (empty is off), so a cluster with password sign-on and no Lugh
  can still step up (the default is settled: Decisions,
  2026-12-23); the audit line logs the acr,
  not a verifier; the stream route sets `stream` and `event_bytes`,
  writes an SSE comment every 15 s when quiet so a dead reader is
  found, and gives its count back on `ready(false)`. Since
  efd28c4f the kit gained (f4550260) `transfer`, `stream_total`,
  `stream_queue_bytes` and per-route bounds with counts at
  /api/v1/dannan/bounds, all defaulted; the root reads
  `admin.transfer`, `admin.stream_total`, `admin.stream_queue_bytes`
  and `admin.page_default` into ApiOptions. Still to land before
  0.16.0's tag: the `:admin` rule and admin::PasswordSignOn
  (FirstOf, UserStore, `dannan-admin user`), which the root wires
  and writes no route for. Some CONFIG SET names are the cluster's
  by agreement (Database::cluster_setting), so the config route's
  reach is per setting. Detail and the intended slow log shape: the
  note's last section. First code: the slow log, tests red first in
  command_server_test.cpp (two existing SLOWLOG expectations there
  assume the stub's empty list and stay true on a fresh node). The
  listener, TLS config and stream bounds wait for Dannan's answers;
  the console reaching Mimir waits on Lugh's release on Dannan 0.16.0, which has the
  verifier for the kit's port (it does not hold the tag); the package's self-signed pair goes in debian/mimir.postinst.
- **Plugin split: a Tir Admin plugin** (the maintainer asked for Tir Admin
  integration, 2026-12-13; the maintainer's 2026-12-11 order puts "plugin
  split" after each service's current release). Tir Admin loads a service's
  own plugin and speaks only to Lugh, never RESP. Mimir needs: an HTTPS JSON
  admin API (INFO and catching-up, CLIENT LIST/KILL, ACL, CONFIG GET,
  SLOWLOG, membership) that takes a Lugh access token as Bearer and checks
  Mimir's own scope on every route (proposed `mimir:read`, `mimir:admin`;
  the audience alone is not enough), asks for stronger sign-on per RFC 9470
  (`acr_values="urn:lugh:acr:phr"`) on dangerous changes; CORS on the API,
  manifest and module as `../tir-admin/docs/plugins.md` lists; one ES module
  built on tir-admin-ui 0.1.6 and served at `/.well-known/tir-admin.json`.
  Read: `../tir-admin/docs/plugins.md`, `docs/architecture.md`,
  `spike/service/`, and Lugh's dashboard plugin. Ruled (see Decisions):
  in 0.3.0 by default, its descope proposed; one shape shared by every Tir project
  (`../lir-develop-cluster/TODO/2026-12-13-admin-plugins.md`): Dannan
  0.16.0's kit (/api/v1, nested errors, ETag and If-Match, {items,next}
  pages, CORS, whoami/cluster/node); auth is plugin-based, so Mimir runs
  without Lugh on Dannan's minimal token adapter and takes Lugh's adapter
  as the option (Lugh's tokens checked through Lugh's client, never parsed
  loosely); plugin source in
  `admin/`, built on the build servers, shipped in the deb. Its design note
  goes to the coordinating session first; the token and request readers go
  in the input read. Under `mimir:read`, CONFIG GET and the ACL list never
  return secrets (passwords, hashes, TLS key paths, anything that signs in):
  the API redacts them, not the plugin (Tir Admin, 2026-12-13). Tir Admin
  waits on nothing; tell it the scopes when the plugin builds.
- **The client TLS port on Dannan 0.15.0** (Dannan's answer): the listener
  does all of it and Mimir sets nothing on the OpenSSL context. The root
  passes the Suite's `crypto::TlsAlgorithms` groups ("X25519MLKEM768") and
  signature algorithms ("mldsa65") explicitly; a classical group needs
  `tuning.classical.groups`, the Relaxation "mimir.resp.classical_groups",
  refused when unset, and Dannan WARNs each classical handshake itself. The
  certificate is an ML-DSA-65 leaf made with openssl 3.5, through
  `CertificatePaths`. `Stream::group()` gives the negotiated group for INFO.
- **Post-quantum direction (the maintainer, 2026-12-13, through the
  coordinating session):** everything with both ends ours goes
  post-quantum-only in the next minor release (X25519MLKEM768 or ML-KEM,
  ML-DSA, through Dannan's ports), certificates we run go to ML-DSA, each
  fallback a named Relaxation (WARN on use, a setting that refuses it, a
  retirement step). The inventory was accepted for 0.3.0 as written
  (2026-12-13): every relaxation refused by default, retirement a proposed descope (needs zero use counts first);
  MigrateClient's raw timer mended in the same change, with its fake in a
  test; the registrar's TLS client is the claim board's work, in the
  coordinating session's plan; mimir.service stays reserved to it.
- **Bugs to show by a test, read in the code and not reproduced, both older
  than 0.2.2:** (1) in a cluster, MIGRATE answers OK even when the agreement
  to remove the moved key failed, leaving it on both sides; (2) in an EXEC
  that writes, DBSIZE, KEYS, SCAN and RANDOMKEY answer for the transaction's
  named keys alone (`Database::run_locked`).
- **GitHub CI is on develop** (b571f47, 2026-12-13): check and the release
  suite on Debian 13 arm64 for each push to develop and main, Dannan at
  debian/control's lower bound from the stack's apt repository. First run
  green (check passed; 524 ran, 490 passed, 34 Differential skipped, 0
  failed), after the same steps passed in plain debian:trixie on node-a.
  main takes it at the next release merge. deb.yml is on checkout and
  upload-artifact v7.
- **Exports kept** in `build/export/` until 0.3.0 is live and its digest
  matches (the maintainer, 2026-12-13, superseding the 2026-12-18 deletion).
- **Live nodes:** all three run 0.2.1, 133 keys, digest d23cf490..., full
  mesh on 16379 since 2026-12-13 13:50Z (COMPLETED.md). Nightly reboots at
  03:00, 03:30 and 04:00 London stay (the maintainer); the memory-only risk
  stands until 0.3.0.
- **The forge is a carbon copy of GitHub** (the coordinating session,
  2026-12-13, correcting itself: there never was a hold from the maintainer).
  Push every branch and tag to both, never forced; level and compared with
  `git ls-remote` on 2026-12-13.
- **No live node is restarted or upgraded without the maintainer's word**,
  and never two at once. If one restarts by itself, tell the coordinating
  session at once and compare that node's keys with the other two before any
  repair is written. Caught up is the log line "caught up with the cluster"; about 100 s on
  the live nodes (2026-12-13).
  Every pair has its own link since the mesh (2026-12-13). live-b resolves names through a public
  resolver since 2026-12-11 (the maintainer's change), so the apt repository
  answers there.
  The steps and tools for the next install: `build/live-install/`.
  A machine's reboot or upgrade restarts Mimir too: live-a's start at 11:25
  GMT on 2026-12-10 was a reboot by hand after an upgrade of its packages.
  Mimir logs no writes, so whether that restart lost one cannot be shown.
- **The hosted site's only live copy is in memory on live-a to live-c.** Its
  keys are exported read-only into `build/export/` (ignored by git, mode 600,
  never uploaded), approved by the maintainer, and again before any work on
  those nodes. Last taken 2026-12-11 11:57Z: 131 keys, equal on all three (six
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
     deadline"); 8 MiB works; nothing between was tried. Cause found by
     Dannan (2026-12-13, develop d614ba65, for 0.16.0): its 16 MiB control
     queue refused the 64 MiB accept; capacity's first part removes it.
     Mimir's own part: the per-try deadline (5 s) and the write window
     (proposal_window_ms, 15 s) grow with the value's size, the allowance
     per byte measured by Mimir's three-node 64 MiB SET test at the 0.16.0
     repin (Dannan's two-node run: under 4.5 s, too near 5 s). Accepted by
     the coordinating session. Dannan 0.16.0 also stops abandoning an
     accept still moving (a round bounds silence, a transfer its
     no-progress watch), so the deadline covers the whole write, not each
     round; measure with that in. Dannan advises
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
     Superseded 2026-12-23 (Decisions): the limit is 1 MiB and large
     values ship in 0.3.0. As it stood: a value over the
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
     The limit of about 8.5 operations a second on one key was 0.2.4's;
     0.2.4 is not a release, and nothing in 0.3.0 needs it (the scope
     list). It stays a documented limit.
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
     64 MiB has not run with a longer `agree.first_round`: the probes and
     Mimir set no agreement tuning (Dannan told, 2026-12-11).
     A node restored from an older copy of a Dagda store can lose
     acknowledged writes everywhere. The cure is an empty file
     `author-chain-broken` in each space's directory under `heads/` before its
     first start; Dagda 0.8.6 brings a guard. Into the operations part of the
     docs with 0.3.0. No live node is restored from a backup without asking
     the coordinating session.
     At the repin to 0.15.0: Mimir issues no hybrid stamp today, so a ceiling
     far ahead touches nothing. But 0.15.0's `issuing()` is false for a
     ceiling far ahead with a right wall clock, and 0.2.2 refuses writes on
     it (`Agreements::clock_in_bounds`, `mimir/cluster/agreements.h`). Call
     `context.nodes().clock_in_bounds()` there instead, which judges the wall
     clocks alone (Dannan, 2026-12-11), with a test first: a ceiling far
     ahead, a right clock, the write taken. Not in 0.2.2: in 0.14.x the two
     answer the same, and its gate is under way. True means only "not shown
     to be wrong": more than half of the roster must disagree, so never false
     with two nodes; up to 2 s off is in bounds, well inside the retry
     check's 105 s. Dannan's known fault until 0.16.0: an offset has no age,
     so a mended clock can read false until most peers return or a restart.
     Read each live node's ceiling with
     Dannan's new command before the repin: Dannan 0.9 to 0.11 raised it
     without a stamp. Test that a throw from `now()` inside `transact()`
     fails that one write as unavailable.
  2. Done in 0.3.0's step 1 (f75c97c): Space and Agreements use only the
     AcceptorStore interface; the view fill is `load()` then `caught_up()`.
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
     the coordinating session. Each node: stop, install, edit the config,
     make custody, start. The same upgrade closes the open default user
     (Decisions, 2026-12-24): users in secrets.yaml, the site its own user
     with EVAL, `default` off. The order, so that the site is never
     refused (a proposal, shown to the maintainer with the release plan):
     a. While all three are stopped, each node's settings get
        `auth: {plaintext: true}`, with the listener on loopback only, and
        its secrets.yaml three users: `default` as it is today, the site's,
        and an operator's. Passwords are made on the nodes, never printed.
     b. Start, restore the keys, compare. Sign in afresh as the operator and
        as the site's user, on each node.
     c. Give the site its user and password in the store URL in its own
        secrets.yaml, and restart it one node at a time. Before the next,
        CLIENT LIST shows its connections under its own user, it has made a
        write that takes and releases its lock (EVAL), and ACL LOG is empty.
     d. When no connection is left on `default`: ACL SETUSER default off,
        once, as the operator; it is agreed, so every node follows. Prove
        that a fresh connection with no password is refused on each node and
        that the site still serves and writes.
     e. Put `user default off` in each node's secrets.yaml.
     The way back, until e, is the operator's ACL SETUSER default on.
     To check first, on a test cluster at 0.3.0: whether a restarted node
     takes its users from its settings or from the store when they differ
     (that decides how e is done), and the smallest command set the site
     needs, from its own code.
- **Stopped: `feature/checkpoints`.** What it holds is in COMPLETED.md; the
  (2026-12-13, told the coordinating session) A Dagda register commit
  finishes when fsynced on the committing node only, so if the branch were
  revived its pointer would need RegisterOptions::majority (Dagda 0.9.0):
  an older checkpoint loses acknowledged writes. No acknowledged write on
  any other branch goes through a Dagda commit; DurableStore's keep() must
  mean fsynced on this node, the majority being Dannan's.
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
  The last release is 0.2.2; the live nodes run 0.2.1.
- Settled (the coordinating session, 2026-12-07): the registrar's nodes are
  three clusters of one, none naming node-d, so nothing was retired; "not
  one cluster" is recorded by the coordinating session as a later finding.
