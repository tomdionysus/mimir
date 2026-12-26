# Mimir - Active Work

Last updated: 2026-12-26. `COMPLETED.md` is the record, with gate counts. The
design is `TODO/2026-11-15-mimir-design.md`: the maintainer's rulings (1 to
45), the two classes of command, agreement in Dannan, durability, and the
order of the stages. The audits of 2026-12-07 (crypto, IoC, linking, and the
plan against its dependencies) are `TODO/2026-12-07-audits.md`.

## Resume here

State at 2026-12-26. All development stopped on 2026-12-25 by the
maintainer's order and resumed on 2026-12-26 (Decisions). The first work now
is conforming to the new cluster model, draft 4f of Dannan's design; all else
in this file waits behind it. 6b and 6c are done on feature/durable-store
(c015d5f; COMPLETED), whose tip is 4ff579e.

**In hand: conforming to the cluster model**, on feature/cluster-model
(build/wt-cluster), cut from feature/durable-store at 4ff579e.
Its tip is 893e67b, pushed: a refused decision is answered by its named reason
(COMPLETED). feature/merged-writes and feature/cluster-port are moved up to it.
A session has one place in line, so the gates go one after another, each in
the background: port-run.sh (in line now, two cores), merged-run.sh, the
adapter's second run (all in build/native/, untracked), then the three-node
profile.
In order:
1. Map Mimir onto 4f, as a design document (draft 1 is
   build/designs/cluster-model.md, untracked): one fixed domain; each shard a
   decided set and a keep-both merged space under one shared placement name;
   users and function libraries under random identities; for each command,
   merged, decided, or refused while cut off, and by which reason. What
   happens to data that comes back is build/designs/merge.md (untracked),
   draft 3, cut to the rulings on 2026-12-26. Its section 4 goes on a scratch
   model before code. One question in it for the coordinating session: a plain
   key written only on a lost side is set aside, not served.
2. A port for what Mimir asks of the cluster (founding, node states, a decided
   change, a strict read, a merged write, events, reasons), with a fake. The
   present Agreements class is its first adapter. First
   slice written on feature/cluster-port (build/wt-port, at 893e67b,
   uncommitted, not compiled): mimir/command/standing.h, its fake
   mimir/test/fixtures/set_standing.h and mimir/test/command_standing_test.cpp
   (22 tests). Deciding and strict reads stay on command::Agreements. No
   standing given means a founded node in good standing, so mimir-node behaves
   as before until an adapter is wired in:
   - not founded: every command that needs data or cluster state is refused
     CLUSTERDOWN, before it is queued; PING, HELLO, AUTH and INFO answer;
   - stores lost with no holder in reach: the same commands are refused
     CLUSTERDOWN, with that reason;
   - a plain read of a shard this node is behind on is answered and counted,
     as INFO's mimir_reads_behind;
   - a shard's set formed again breaks the WATCHes on its keys and no others,
     and the oldest blocking pop of each of its keys asks the new set (the next
     in line, if that one goes first).
   Its gate, after the two before it in line (one place per session):
   build/native/port-run.sh in the background. Red without the port's use;
   red on a copy that refuses, counts and breaks too much (the guards); then
   green and the suite once. Copy build/native/port-formatted/ over the
   branch, commit with that evidence, push both remotes. Joining needs no more than
   this: reads are counted, and Agreements passes the rest on. Still to do on
   the port: its adapter onto Dannan's contract 2 (Decisions), in
   build/native/adapter/ (untracked), with a fake Cluster and 13 tests. Its
   first run (2026-12-26, node-d, contract 2 at 0f5528ce): green 13 of 13; red
   on a naive copy 12 of 13. WhatHappensAsItStartsIsNotMissed passed there by
   accident, as that copy reads every shard as behind, so it is not yet seen
   red. The second run (adapter-run.sh, one core) needs:
   - a copy of the good adapter that differs only in reading before it
     subscribes, on which that test must fail; and the test to check that the
     other shards are level;
   - arrived(), from Dagda's catalogue and not Dannan's events: the constructor
     also takes dagda's Catalogue and the fixed domain's name, watches first and
     then asks look_fixed, and answers true from any state but no_entry; Dagda's
     version 10 headers staged; a fake Catalogue; tests first.
   Use the formatted files in adapter-formatted/ as the source. It goes into the
   branch once port-run.sh has passed, built only where those headers are. Open: a set this node is not in
   answers not level, so once shards sit on some nodes only, such a shard must
   not count as one this node is behind on.
3. Red tests from 4f's text on the fake: not_founded, joining, arriving,
   no_majority, not_caught_up, stores_lost, change_pending, outcome not known,
   set_reformed, and local reads marked behind.
   Found 2026-12-26 on the coordinating session's question, a hole in the
   port: on a founded node that Mimir's fixed domain has not reached
   (`no_entry`), a plain GET would answer nil, a false "not found". Every
   command on data now answers TRYAGAIN naming it, reads included: written in
   the port's database.cpp, its fake and three tests, so it runs in
   port-run.sh. Left: the adapter's answer to it (item 2). The same on admin
   routes: 503 by name. Agreements::Refused lacks `no_entry` and 4g's other new
   reasons too.
4. Founding: the explicit act, and the start flag for a memory-only node.
5. **The merged write path** (allowed 2026-12-26, Decisions), on
   feature/merged-writes (build/wt-merged, cut from feature/cluster-model at
   893e67b). Its first slice is
   written there, uncommitted, not compiled yet: mimir/keyspace/merged_string,
   its tests, a bounded encoding and a fuzz target. Queue it with
   build/native/merged-run.sh (untracked: red on a naive copy, green, suite
   once), when its turn in line comes;
   the formatted files come back in build/native/merged-formatted. First
   slice: a plain string key's state and its merge, pure logic in
   mimir/keyspace, no clock and no thread. It serves whichever layer keeps the
   copies: Dagda's keep-both siblings are two such states. Rules, from
   build/designs/write-path-rethink.md 4.4.3a:
   - the state is what the writes give when replayed in order of (hybrid
     stamp, node); merging two copies is the union of their writes, replayed;
   - a full SET makes every write before it irrelevant, so those are dropped
     and an ordinary key holds one entry; only the newest SET's bytes are kept;
   - EXPIRE and PERSIST after it are all kept, not only the newest, until the
     shard's settled stamp passes them: collapsing sooner gives a result that
     depends on the order copies meet, as a late extension can show that a key
     thought ended never was;
   - SET KEEPTTL keeps what came before it, for the expiry;
   - DEL carries the stamp of the SET it had seen and removes no newer one;
   - folding up to the settled stamp replays into a base; the copy with the
     higher fold wins the base, and the writes past it are united.
   Tests, red first against a last-writer-only stub: each rule; the same state
   in every order of arrival, and when folded or not; then a bounded encoding
   with a fuzz target. Then the keyspace thread and the batched send (that
   document's section 7).
   Read against Dagda's register and version 10 (2bd42dd22), 2026-12-26; the
   state fits unchanged, on three rules for the code that stores it:
   - its register carries no expiry of its own (Dagda drops an expired one at
     its next edit, and an EXPIRE still to come may extend the key): the expiry
     stays in the state;
   - it folds no further than the space's dropped frontier, so what a returning
     member brings above that merges as any write does;
   - Mimir never keeps a brought key with `below_frontier_too`: the merge would
     drop those writes without a word. They are set aside for the operator.
   A hand-over read shows every held value, in the held register's siblings.
   Open: APPEND, SETRANGE and SETBIT read before they write. As a whole-value
   SET KEEPTTL two concurrent ones keep one; to be classed before they move.

**Draft 4g, fifth to seventh passes** (entries 89-119, sha256 cbe832b1),
answered 2026-12-26: no objection. What they mean here:
- 118: a lock that a node adopting a new founding still holds from the old one
  never comes back into a set opened since; it is evidence for the hand-over.
- 92, "nothing held" is one kind: a key absent at WATCH, then written and
  removed before EXEC, passes the decided condition, where Valkey aborts.
  Ours to close (the watch's own counts see it only once the change is here;
  otherwise a value that says removed) before MULTI is built on 4.7.
- 110: a restart with its stores whole keeps its incarnation (4.8); a
  memory-only node takes a new one at every start, so its seats start empty.
- 112: a change sent and not answered is not known, never cancelled: as
  `undecided()` says it already.
- Administrators as cluster data: Mimir signs people in through Dannan's kit
  and has asked to keep them in Dagda, `admin.users` staying as the seed;
  0.3.0 does not wait for it. Dagda builds the adapter after its step 6. Until
  the maintainer answers whether a removal stays final against a later edit
  made on a cut-off side: one record for each administrator, under a random id.
- After set_reformed with a loss, a count read before it is void as a condition.

**Waiting on others for it**
- Landed 2026-12-26, declarations only: Dannan's second contract
  (feature/contract-2, now 0f5528ce, dannan/cluster/) and Dagda's
  version 10 (feature/cluster-contract, now 2bd42dd22, dagda/context_v10.h).
  Mimir's port is to be checked against both. Mimir's points on them are
  answered (Decisions, "the contracts' answers"). Not in them yet: the
  decided spaces' store port, the keep-both kind and placement name at open,
  several keys.
- Dannan: the found act, joining, states and events (its steps 2 and 7);
  counting and placement (1 and 4); found again and the hand-over (9); the
  several-keys rule, after its model.
- Dagda: the store port with formations (Dannan's step 5); the fixed domain;
  a keep-both space for each shard; removal records with the two floors; the
  late-data hand-over; the dropped frontier (its step 6), which a key turning
  decided in two steps rests on (Decisions).
- The plan (what starts, what is needed, the live move) went to the
  coordinating session on 2026-12-26.

**What waits behind it, in order**
- **The admin console's trial: stopped by the maintainer on 2026-12-26**
  (Decisions). Nothing below waits for it any more; run it only when the
  coordinating session asks again. (Its third build was stopped with everything
  else on 2026-12-25, so the finished tree has never compiled; asked for by the
  coordinating session, 2026-12-25; the maintainer chose it and put it right
  after Dannan and Dagda: three build servers, nothing live, nothing tagged).
  Lugh's verifier is wired into feature/admin-api as an optional part,
  against Dannan c5f15a453, Dagda's trial build (017b76403, this trial only,
  never a pin) and Lugh's client at d71d9ad. The code, 11 tests and the docs
  are in build/wt-admin, uncommitted.
  The first build (2026-12-25, node-c) stopped at the thirteenth file, before
  any test: at this Dannan a message type is registered by name and its number
  comes from the name. Both of ours are now "mimir/commit_notice" and
  "mimir/shard_names", in the red tree and the green. A comparison of the
  pinned Dannan's headers with the trial's found one more: an Agreement's
  call function takes a net::Progress, now given in cluster_store_test.cpp.
  The second build (2026-12-25, node-b) compiled both mends and all the rest
  but that same test: a store's value() now takes the offset and length of the
  piece asked for (the header comparison missed it). Both calls ask for the
  whole value, in both trees; not compiled yet. No test has run.
  To run again when its turn comes: build/native/trial-run.sh (untracked) waits
  for two cores on node-a, node-b or node-c, and gives them back however it ends. It compiles
  the green tree first (the coordinating session's wish), builds the red tree
  and runs the new tests, then the green one with both suites once,
  with Lugh and without; its output names are red and green under trial on
  that machine. Then:
  - decide where the three mends are committed: they do not compile at
    this branch's pin (Dannan efd28c4f), and the trial's Dagda is never a pin.
    Proposed: a branch of its own off feature/admin-api, merged back at the
    0.16.0 repin;
  - commit with the red evidence, push, report to the console's and the
    coordinating sessions (no time estimates in reports);
  - give the console's session the commit, the binary's path, its sha256, the
    libraries it needs beside it and the start command.
  The trial's node runs on node-a as root, with test data only: its admin
  listener on loopback 18475, HTTPS only, behind the console's proxy. The
  issuer has a post-quantum route (ML-DSA-65, ML-KEM, TLS 1.3, the same
  issuer name) and signs tokens with ES256 alone. The issuer's exact name,
  its CA file, the certificate's paths and the console's origin are in the
  console's session's messages, and in build/native/trial-settings.md. All
  seven scopes are granted there; admin.step_up stays at its default, met by
  enrolling a passkey. Its shape is under Decisions.
- **On feature/admin-api's next build: Lugh's client at 902ce5f**
  (feature/admin-verifier, untagged). It mends a use of the caller's objects
  after a fetch outlives its RelyingParty; the node does not meet it, since it
  stops the party and joins its io threads first (read in tools/mimir_node.cpp,
  not run). Its headers changed, so the node is rebuilt whole. Give it the
  node's log sink (`settings.keys.logger`), so an issuer whose keys cannot be
  fetched is logged, with a test, red first. The trial stays at d71d9ad.
- The three-node run (1a): the "before" figures for the merged write path, so
  it is wanted before that path changes speed. Queue it with
  build/prof/window-queue.sh, given a start time and an output name, **only
  when no other wait of Mimir's is in line**: a session has one place, and the
  script cancels it when it exits. It asks for three build servers whole, one
  after another, and holds none idle for more than 30 minutes while the third
  clears (the coordinating session's rule). Its results go to the coordinating session.
- Expiry's design (1c) is accepted by the coordinating session with two mends,
  both written in: how a restarted node's old incarnation stops counting, and
  that its new stamps stay above the old ones. Its part on a wrong clock is
  overtaken by "never refuse; hold what arrives out of bounds". Dannan's
  background mark is on its 0.17.0 list (the design's 6 (g)); nothing waits
  for it.
- One question for the maintainer still to put, through the coordinating
  session: the large-durable-key limit, with figures to follow the profile.
- Draft 4g answered on 2026-12-26: no objection, one sentence asked for (that
  "seen to hold a removal" ends with the member's incarnation; it is with
  Dannan, with a case for the model). A fifth pass drops a removal's record by
  ballot, never by count. MULTI, MSET and
  scripts still wait for its several-keys model.
- **To build in 0.3.0, ruled 2026-12-26 (Decisions)**: the marker count and
  size in Status and the admin view, with a warning past a setting; maxmemory
  and the eviction policies. Both after the port and the merged string.
- **After the cluster model's work: MIGRATE over TLS, and `listen.port` 0** (both in 0.3.0,
  gaps under capability parity; accepted, see Decisions). The plan is
  build/designs/migrate-tls.md (untracked). First probe Valkey 8.1.1: when its
  MIGRATE uses TLS, whether it checks the target's name, and what it does with
  port 0 and no TLS port. Then the tests, red first, then the code.
- **A standalone admin page** comes with the console project's shared host in
  the component library, and no shell is written here (see Decisions). In
  0.3.0 if that host is ready by the Dannan 0.16.0 repin, otherwise in the
  first release after. The page's base is filled by Dannan's 0.17.0, so not at
  the 0.16.0 repin. At the repin, check that the kit refuses a sign-in from
  any other Origin with 403 (Decisions).
- **Admin routing, and dark and light** (the maintainer, Decisions), after the
  trial. The coordinating session accepted the plan on 2026-12-25. The gaps,
  found by reading, nothing run:
  - the one design is accepted (2026-12-25): the console project's
    docs/admin-base.md, to be read again before any admin work. No page is
    released before it follows the rule (the maintainer, relayed); a change of
    the API alone may merge to develop. The library
    is built first, Dannan's part is in its 0.17.0, then each service. For us:
    the service is configured with its base, and Dannan's kit writes it into
    the page; screens' paths are built with the library's helper; the
    manifest's entry has no leading slash (the console refuses the old form
    from its 0.2.0); the module's files are found beside the module. No screen
    of ours has a reserved name (by reading). The admin branch merges only
    with the library's source check and its routing tests green;
  - a name that is empty, "." or ".." cannot be a segment of an address, and a
    key's or a user's name may be any of them, or bytes that are not UTF-8:
    the coordinating session's word (2026-12-25): the library's helper puts
    one "~" before a name that is only "~" signs (none, or more) followed by
    nothing, "." or "..", and takes one off when reading, for every service;
    any other name, "~bob" say, stays as it is, and the empty key is "~". A name that is not UTF-8
    stays ours. Any text we made for it could also be another key's name, so
    it gets a path of its own shape, not a mark inside the name (accepted:
    keys/<db>/bytes/<its bytes in base64url>, one segment longer than
    keys/<db>/<name>, whose own "/" is encoded, so the two cannot meet), with
    a test for each;
  - the fixed "/admin/": admin/vite.config.ts (the build's base and the
    manifest's entry) and screens_prefix in mimir/admin/screens.h, which
    screens.cpp demands of the entry. Goes with the design's build;
  - API paths and two links are written with a leading slash, though joined to
    apiBase and to the router's base; allowed, since the library's check flags
    only addresses the browser itself sees;
  - an opened key, setting and user is held in the page's state, so it has no
    address, a refresh loses it and nothing can link to it. The paths:
    keys/<db>/<name> (the maintainer's answer, Decisions), config/<name>,
    acl/users/<name>, each built with the library's helper;
  - the key search's terms are lost on a refresh: they go in the query of the
    list's own path (a filter, not a route; the coordinating session allows
    it);
  - the node answers no shell page yet; that comes with the shared host;
  - tests: the stand already mounts at a base that is not "/", and opens
    screens by address; refresh, a deep screen, and a link keeping the base
    are missing. Red first.
  Right already: a browser router on host.basePath, no hash or query routes,
  and a not-found screen. The themes wait for a tag of the library.

The work, in order:
0. **The joining and placement design is accepted, and the maintainer has
   answered what 0.3.0 needs of it** (2026-12-24, Decisions;
   build/designs/joining.md, untracked, its section 10 the audit against the
   storage order): sets of 3, with 5 as a setting; joining ships first, and
   a command over keys whose sets share no node is refused with a named error
   until Dannan's forwarded transactions; 0.3.0 does not wait for the paged
   move. Still open, in a later round the coordinating session puts: repair
   by itself after a time, and what a cut-off node says for a shard it lacks.
   Dannan's placement design asked how Mimir will use it; answered, and
   recorded in joining.md's section 11: its default, given the hook for the
   ephemeral writes. Its paper (Dannan's TODO/2026-12-24-placement.md, read
   2026-12-24, nothing built) carries Mimir's points, and goes to the
   coordinating session and then the maintainer. Mimir's
   three findings are in it: a dead node is retired once no committed set
   names it (safe to wipe is a separate answer, which needs Mimir's holder or
   an operator's accept_loss); Mimir calls set_weight at start when its
   configured number differs from the agreed one; a slot written faster than
   it is copied has its writes refused as "moving", retryable, for at most
   2 s. Mimir retries that inside the command's deadline, so a client sees a
   delay and never the refusal (a test for joining's list).
   Dannan confirms the paged slot move is in 0.16.0, which 0.3.0 waits for:
   the 4096-name bound goes then, and the CHANGELOG's line on it comes out
   when the move lands, not before.
   Nothing of it is built yet. What it found, by reading and a model, not by
   runs:
   - Dannan's transfer() refuses a slot of more than 4096 names (max_names,
     dannan/agree/wire.h): at 256 shards no growth or repair past about a
     million keys. 0.3.0 ships without the mend, so its docs name the bound
     as Dannan's, with the paged move as its fix.
   - Writes over keys whose sets share no node need Dannan's forwarded
     transactions (its 0.17.0); refused by name until then.
   - A merging `ephemeral` write is not in Dannan's registers, so a move
     would lose it: the write-path redesign and joining are designed together.
   - A node outside a shard's set would today answer a plain read as missing
     and not know it (Agreements::key_settled). This is the first step.
   - Asked of Dannan through the coordinating session besides: how a node
     finds a moved slot once every founding node has gone, an agreed
     retire(), and rendezvous weighted by capacity (by_capacity moves about
     four times what it must from nine nodes to ten).
   The coordinating session has sent these to Dannan (2026-12-24).
   The fourth live node joins after the live 0.3.0 upgrade; nothing is
   installed at 0.2.1.
   **The live move to 0.3.0** (the maintainer's 2026-12-13 ruling; read this
   way by the coordinating session, 2026-12-24): stop all three nodes, take
   an export, found the 0.3.0 cluster once on the same three, restore,
   compare. There is no rolling path (the wire changed). A 0.3.0 store cannot
   be opened by 0.2.x, so the way back is 0.2.1 from the same export, without
   what was written since. From 0.3.0 on, nodes are added by joining. The
   CHANGELOG says so; the steps are written with the release.
1. **The admin API and its plugin** (feature/admin-api, build/wt-admin; the
   design is build/designs/admin-api.md, untracked). Step 0, the listener,
   every route of the first cut but `persistence`, the key browser and the
   built screens on a real node have landed on the branch (COMPLETED),
   against Dannan's develop in a private prefix. Nothing more of it can be
   done before the repin. The branch is merged only after Dannan 0.16.0's tag.
   Left, and what each waits for:
   - The repin (item 3): the password sign-on (PasswordSignOn, UserStore,
     FirstOf, `dannan-admin user`; on Dannan's develop from ae377fd7), the
     hiding of `admin.users` with it, the stream's bounds that came after the
     pin, and `404 not_found` for a manifest with no plugin (`200 {}` now).
   - feature/durable-store's merge: `persistence`, since custody, the store's
     kind and recovery's progress exist only there.
   - Dannan 0.16.0's package and a throwaway container: `tools/ci.sh package`,
     which has not run (the package's part is 346f251; the certificate's
     recipe alone was run by hand).
   - The branch being whole: the client tests and the differential gate once
     more after the repin, and sanitizers once, before the merge.
   - Lugh's release on Dannan 0.16.0: its verifier. Wiring it starts now, on
     the branch, for the trial above; the merge still waits for the release.
   Builds are native: build/native/any-green.sh is the pattern.
1a. **The three-node write-path run: after the trial's builds** (above), on
   any three of the four build servers. What the queue starts:
   `bash build/prof/window.sh 2026-12-25-prof3 <server> <server> <server>`
   (board names), as a background command; `--dry-run` first checks them and
   claims nothing. The script claims all three whole as prof3,
   runs prof3-native.sh, then on node-d, or the measured node without it,
   native/stall-probe.py (the one SET of 72 ms beside key pages: every SET,
   page and late wake on one clock), and releases as each part ends. Hold no
   cores before.
   The binary is feature/durable-store at 81d8a55, a release build, so the
   nodes keep their votes on disk. The profile was checked on two nodes, 200
   INCR a run: counters right, clean stops. Not tried: its perf, ping and
   Valkey parts, its larger one-key runs, and the probe.
   To look at in the full run, from that check on shared servers and too
   small to be a figure: many keys had about 95 ms p50 where one key had 6.
   The move to the shared prefix dagda-0160b is refused for now (the
   coordinating session, 2026-12-25): the run comes first.
1b. The admin branch's client tests and differential gate passed at 2d9567d
   (2026-12-25, COMPLETED). They run once more after the repin, which changes
   the code under them. Sanitizers wait for the branch to be whole, by
   CLAUDE.md's rule (the coordinating session agreed).
1c. **Law 2's gaps in Mimir, found by reading on 2026-12-25; nothing
   measured.** Catch-up's progress and repair's batches are mended
   (feature/durable-store a2b62d4, COMPLETED); the rest goes with the
   write-path redesign (Decisions), each test first, the shares from Dannan
   0.16.0's (g5).
   - **Expiry**: a fixed 200 keys a database each 100 ms (mimir/command/expiry.h
     on feature/durable-store, tools/mimir_node.cpp on the others). It does not rise with the backlog, does not take an
     idle node whole, and is no option. It holds the one keyspace lock, so a
     larger step costs callers directly. **Its first test is in and red**
     (feature/durable-store 4ff579e; COMPLETED): on stepped time today's turn
     leaves 21,430 of a backlog of 40,000 where 4,000 is the most. It is
     DISABLED_ until the redesign's commit gives expiry its share. The share is designed, not built or approved
     (build/designs/write-path-rethink.md, 4.4): an index by time, each
     replica dropping merging keys itself, agreed removal for the rest, and
     a share of the keyspace thread by time spent. The coordinating session
     accepted the shape; its mends are in 4.4.3a (a key's state is its writes
     replayed in stamp order; an ended key is forgotten once every replica is
     heard past its end) and 4.4.4. Its two questions are in the list above.
     **Known fault of 0.2.x, by reading:** a turn walks the whole key map
     under the node's lock when few keys have an expiry. In the README's
     limits; mended by the index in 0.3.0, no patch release (the coordinating
     session). A removal that fails may not be made again (a test must show
     it).
   - **Catch-up's class**: it runs as control, ahead of callers, with no share
     and no option. Mimir asks for names as control (agreements.cpp,
     gather_names); Dannan sends every agreement call as control (its node.cpp),
     so a background read cannot say what it is. One shard and one round at a
     time is all that bounds it. Dannan 0.16.0's (g5) lets a caller name the
     class of an agreement read and of catch_up (control by default, answered
     in that class on the peer, no wire change): catch-up and repair then run
     at loader, and Mimir's own name requests move with them. The name page loads the shard's whole name
     list for each 1,000 names given.
   - **Repair**: same class as catch-up. It always takes the first damaged
     shard, so one that cannot be repaired holds up the others. With a kept
     store, a decided record that does not decode is marked failed and not
     tried again until a restart; its keys are read from a majority.
2. LASTSAVE answers the store's last sync, once Dagda's develop has
   `std::optional<int64_t> last_sync_ms` in DurableStore::Figures
   (taken for 0.10.0; Dagda says when). Until then it
   answers the node's start time, as the README says.
3. The repin, once. It was to be at Dannan 0.16.0's tag; the cluster model's
   line now replaces Dannan 0.16.0 and Dagda 0.9.0 as releases (2026-12-26,
   Decisions), so it is at that line's first tags of both. Wherever this file says "the 0.16.0 repin", read
   that. Until then Mimir builds ahead on Dannan's develop.
   Dagda's second shared pair for building ahead is on the build servers at
   /root/dagda-0160b (Dannan 23b3ca39, Dagda 48b105b7c; BUILD-STAMP in
   each); the first, /root/dagda-0160, is unchanged. Move to it when the
   coordinating session says. The newest green pair is Dannan 2cede831 with
   Dagda 6c77b6dac (2026-12-25), in no shared prefix that we know of.
On Dannan: 0.16.0's tag, and the mend for a joiner's founding record, which
waits for the maintainer (proposed 2026-12-25: a node configured with
agreement_genesis answers a fetch with a record made from its set). Dannan
confirmed from its code that a joiner with no genesis set adopts nothing at
0.16.0 and retries. Until that is ruled, a joiner is given the cluster's own
cluster.genesis too. The maintainer has also ruled (relayed) that the hosted
system decides who founds a cluster with no configured set; Dannan never
founds by itself. For joining, and to test: a node that founded alone and is
later given cluster.bootstrap without cluster.genesis has an empty set by
tools/mimir_node.cpp, so it must name itself too. On the
coordinating session: the window for the three-node profile.
Dagda's keep-both table carries Mimir as "none", which stands; a row
is owed only if the large-value design founds a space. Keep-both is on
Dagda's develop (31dd64440, 2026-12-24), so what held 0.9.0 has landed; its
tag is Dagda's and the maintainer's. 0.9.0's lease answers say how they
settled (contract version 9); Mimir uses no lease, so nothing is owed. From 0.9.0 a register space is
keep_both unless it names later_write_wins: name one if Mimir ever founds a
space. Dagda's replies on large-object draft 3 come after its 0.9.0 work.
Version steps (tags, bumps, packages, staging,
announcements) wait for the coordinating session's fresh yes (Decisions).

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
  [the private git server] (forge). But also, they should clean out branches that are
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

- **2026-12-26, a watch is broken by a count, not by a mark.** Each shard has a
  count of how often its replica set was formed again; WATCH records it before
  it asks its majority, and EXEC compares it, inside its agreement as well.
  Marking the sessions then watching would miss a WATCH still being read and an
  EXEC already proposed, whose session is a copy.
- **2026-12-26, the maintainer, on releases and the cluster model** (through
  the coordinating session): the draft 4f line replaces Dannan 0.16.0 and
  Dagda 0.9.0 as releases. A cut-off member refuses by name in a fixed domain
  declared while it was away. Undoing a found-over sets aside the writes made
  since the act, recoverable, until the separate move to layout v20.
- **2026-12-26, the coordinating session, following that: 0.3.0 pins the first
  tags of the 4f line** (Dannan's contract 2, Dagda's context v10), not Dannan
  0.16.0 or Dagda 0.10.0. The repin waits for them. Large values still come
  with Dagda's large-object work, now on that line.
- **2026-12-26, the contracts' answers** (Dannan and Dagda, through the
  coordinating session; mechanism, not rulings):
  - a named subscription resumes after its place; an unnamed one starts from
    the present, each register in order. Subscribe first, then read;
  - an outcome not known carries the place the change would take. A later
    strict read below that place: it never happened; at it: this change or
    another's, told apart by our operation id in the value; past it: cannot be
    said;
  - a node's identity is dannan::identity::NodeId everywhere, fakes too;
  - a key turning decided: once the merged space's dropped frontier covers the
    removal, an old value comes back as late data (below_frontier) and is
    never merged. A key that ends while its removal is owed keeps a decided
    record of its end until that frontier covers the removal, or every member
    of the merged space's set holds it. It needs the space to be keep-both;
  - while the removal stands, a write it had not seen shows as a sibling
    beside it, and Mimir's merge replays that as a decided write;
  - late data says how it stands (none, unseen, seen_and_removed,
    below_frontier); only below_frontier is set aside for an operator;
  - a merged removal's marker goes, and the dropped frontier moves, once every
    member of the set has merged past it or been retired, or when the space's
    window ends, whichever is earlier (Dagda's step 6; a member declared gone
    does not count). The frontier is the one position Mimir reads; there is no
    second call. So a decided record of a key's end is kept only until the
    members catch up while all are in reach, and up to the window while one is
    away.
- **2026-12-26: Mimir does not shorten its spaces' window for short-lived
  keys.** The window is the space's, and one space holds keys of every
  lifetime: a shorter one would set aside a returning member's writes to keys
  that live for ever. Splitting spaces by lifetime does not mend it, as EXPIRE
  and PERSIST change a key's lifetime. The cost is markers that stand while a
  member is away (the next ruling).
- **2026-12-26, the maintainer, on removal markers while a member is away: "No
  cap, shown"** (through the coordinating session). Nothing is refused or
  dropped early. The count and size are shown in Status and in the admin view,
  with a warning once past a setting. The way out is the operator declaring the
  away member gone. The figure before them: 1,000 new rate-limit keys a second
  for 30 days is about 2.6 billion markers.
- **2026-12-26, the maintainer, on maxmemory and the eviction policies: "In
  0.3.0"** (through the coordinating session).
- **2026-12-26, draft 4g, on a decided removal's record** (a lock's, 4.7; apart
  from the merged marker above): it is dropped only when every member of the
  formation holds the removal or stands past it at that key. The floors count
  for nothing: they are one for the set, and as first worded a removed lock
  could have come back.
- **2026-12-26: the port's adapter goes onto Dannan's contract 2**, not onto
  today's Agreements, which would report good standing always. Its shape:
  - a shard is behind when its SetState is not `not_behind` (`caught_up` asks
    for a majority too, which a plain read must not);
  - it keeps the answers in atomics, refreshed from the events, as a command
    asks under the database's lock and must not walk 256 sets;
  - subscribe first, then read; every event reads the state again rather than
    trusting the copy it carries, so an old event cannot undo a newer reading;
  - set_reformed breaks its shard, founded_over every shard; after
    some_may_be_missed, each shard whose loss mark changed;
  - stores lost is the node's `stores_lost` with no shard whose set has
    arrived here or has a holder in reach (`SetState::holders_reached`, which
    Dannan added for this).
- **2026-12-26, the maintainer, on the merged write path: "Yes, build it
  now"** (through the coordinating session), with the three-node run alongside
  as a before-and-after measurement. It ends "Wait for reviews" of 2026-12-23
  and every line below that holds redesign code for that approval.
- **2026-12-26, the maintainer** (the same way): feature branches, design
  documents included, are committed and pushed freely; merges to develop, tags
  and releases still wait for their yes. "Stop the trial now": the admin
  console's trial is stopped, and its build waits ahead of nothing.
- **2026-12-26, Dagda, on a key turning decided** (mechanism, not a ruling):
  not one commit but two steps, the decided creation first and the merged
  removal after, the decided value standing from its creation. Mimir's
  conditions, sent to the coordinating session: the removal covers only what
  the creation read, and a key that ends while its removal is owed keeps its
  ended record until every member holds the removal, or the old value returns.
- **2026-12-26, the maintainer, on the stop** (through the coordinating
  session): "Ok, build stop is lifted for everyone - BUT the focus is on
  building out and integrating with the new Dannan/Dagda structure. All Tir
  projects must conform to it ASAP." Questions go to the coordinating
  session, which puts them to the maintainer. It ends the stop of 2026-12-25
  ("So, STOP all development.").
- **2026-12-26, the maintainer, on how the cluster model is built** (round 31,
  through the coordinating session): "Build stable parts, model 4.7
  (Recommended)". The rule for a change over several keys is not built, by
  anyone, until an exhaustive model of it passes. MULTI, MSET and scripts rest
  on it; they keep their present code until then. "Hosts' agreement is
  enough" stands for the maintainer's own review of the state table.
- **2026-12-25 and 26, the maintainer, the cluster model's rules** (through
  the coordinating session; Dannan's TODO/2026-12-25-cluster-model.md is the
  record of rulings and wins over any copy; its design is draft 4f). What
  binds Mimir:
  - a cluster is founded once, by an explicit act on one node; a node with
    peers configured never founds; a memory-only node may found by a start
    flag. No genesis list, and "no peers founds alone" goes;
  - a cut-off node takes plain writes and merges them later. Only what must
    have one winner or one order needs a majority, and without one it is
    refused at once by a named reason. Nothing needs every member;
  - every condition a caller gives is decided (SET NX, XX or GET, SETNX, the
    EXPIRE family's flags and the rest: the merge design's list). A node's own
    type check is not a condition;
  - a cut-off node may take a plain LPUSH, RPUSH or SADD to a list or set that
    is decided only through pops ("Yes, a plain add is accepted."). Keys last
    written under a condition or by a script stay strict;
  - two clusters never merge ("No merging."). A former member returns alone:
    its merged data merges, its decided values are handed over;
  - a wrong clock never refuses a write; this replaces the forwarding in
    write-path-rethink.md 4.4.3a, as rule 6 replaces its wait for every replica.
  Mimir answered no objection to drafts 4b to 4f. Its cases taken into the
  text: levelling at an opening, no marking round, the removal record kept
  until every member holds it, and the ballot floor.
- **2026-12-25, the maintainer, on key names in the admin's addresses: "Yes,
  encoded"** (the question tool, through the coordinating session). An opened
  key is at keys/<db>/<name>, encoded by the library's path helper. The
  names are then kept in the browser's history and the front door's log,
  which was put to the coordinating session with the question.
- **2026-12-25, the maintainer, on admin routing and theme** (through the
  coordinating session): "Routing for admin interfaces: Proper grown up
  RESTful paths, no amateur-hour hash or query routing, real paths, path base
  injection (that's what the admin shell is for), refreshes work properly,
  hard linking works properly. No exceptions." and "Dark and light". It
  replaces the day's earlier answers and the rule on a manifest's base. The
  shell is given its base and hands it to the plugin (host.basePath); every
  link, asset and API address is built on it, and nothing names "/" or a fixed
  path. The service answers the shell's page for any path under the base,
  assets and the API excepted, and an unknown screen is the plugin's own
  not-found. The coordinating session's enforcement: the library's source
  check; three browser tests under a base that is not "/" (a hard link to a
  deep screen, a refresh there, a link that keeps the base), red first, with
  no admin merge, release or tag without them; one design, from the console's
  and the library's sessions, for how the shell gets its base and the form of
  the manifest's entry, before anyone builds it. Nothing changes in the trial,
  and no shipped behaviour before it accepts each project's plan. Nobody
  edits the web standard while it drafts the amendment.
- **2026-12-25, the standalone admin page is the plugin's host** (the
  coordinating session; the maintainer may overrule). It signs on and calls
  the plugin's own mount, so nothing can differ between the two frames. One
  shared host, written once in the component library, serves every project.
  Sign-on is what that host offers, two ways only: the kit's password session,
  and Lugh where issuers are configured (that may come later). No page has a
  token field and no token is built into a page's files, by the maintainer's
  rule of 2026-12-13, "Nobody signs in by pasting a token"; configured tokens
  are for programs that call the API. Console origins and Lugh's issuer
  addresses in settings are allowed.
- **2026-12-25, which Origin a sign-in may come from** (the coordinating
  session). A route that sets or reads a cookie takes "https://" and the Host
  asked, and nothing else. One that returns a bearer token and sets no cookie,
  as the kit's POST /session, takes its own origin or one in the configured
  list. Dannan's kit refuses any other with 403; no service writes its own.
- **2026-12-25, the maintainer, on admin interfaces** (relayed): they
  "shouldn't care what they're served under", are "just containers for the
  admin plugin for that system", and "are expected to use the common component
  library and have compatible styling". So one plugin holds every screen, a
  standalone page is a thin frame round it, no host name is written into code,
  and there is no styling of our own where the library has it.
- **2026-12-25, the maintainer, on MIGRATE to a classical target: "Two named
  relaxations (Recommended)"** (the question tool, through the coordinating
  session). One setting for a classical certificate and one for a classical
  group, mimir.migrate.classical_certificate and
  mimir.migrate.classical_groups, each refused by default and WARNed when
  used; both tested on and off. RSA stays refused either way.
- **2026-12-25, MIGRATE over TLS** (the coordinating session). `tls.migrate`,
  off by default, never falls back to plaintext; its CAs are named in `tls.ca`
  and the node refuses to start without them. RSA targets are refused with no
  exception. The target's name is always checked, with no setting against it:
  verifying less than we can is a weakness, not parity.
- **2026-12-25, `listen.port` 0 turns the plaintext listener off** (the
  coordinating session, under capability parity: it is Valkey's meaning, and
  without it a node cannot serve TLS alone). It meant any free port, so this
  is a breaking change: 0.3.0, announced in its upgrade notes. Tests that want
  any free port ask for one explicitly, in a way of their own.
- **2026-12-25, the trial's build goes before the three-node run** (the
  coordinating session, replacing its "window first"). Why: the maintainer
  put the trial right after Dannan and Dagda, and the run needs quiet
  machines, which three trial builds beside it would not leave. The
  maintainer's approval of the write path therefore comes later.
- **2026-12-25, Lugh's sign-on in the admin API (working choices, for the
  trial).** A CMake option, MIMIR_WITH_LUGH, off by default, links Lugh's
  client into mimir-node alone; the library never names it, so the core stays
  Lugh-free. Settings: admin.lugh.issuers (https URLs, exactly as tokens name
  them) and admin.lugh.ca (a PEM bundle; the system's roots by default). An
  issuer is reached with the Suite's algorithms alone, and no setting allows
  less (the coordinating session, 2026-12-25): its certificate proves the
  keys are Lugh's, so accepting a classical one is a new policy, the
  maintainer's to make and not on a trial's account. A node built
  without Lugh and given issuers refuses to start, naming the setting. The
  configured tokens are asked first, then Lugh, under Dannan's FirstOf. The
  relying party is destroyed after the io threads end: a fetch in flight
  hands its keys to a verifier it holds by reference. Tests use the real
  binary, with openssl's own server as the issuer. Noted for Lugh: its client
  logs nothing when an issuer's keys cannot be fetched, so an operator sees
  only 503.
- **A node with a wrong clock still votes (Dannan's answer, accepted by the
  coordinating session, 2026-12-25).** Its acceptor goes on answering, since
  an agreement's votes carry no clock stamp; only proposing is held back, and
  that is Mimir's to gate. Mimir's placement ignores a node's health, so a
  clock fault moves no data. Why: a shard keeps its three voters through a
  clock fault. Dannan writes the promise, with a test, into 0.16.0; Mimir
  checks it at the repin.
- **Nothing builds or tests on the maintainer's own machine, syntax checks
  included (the maintainer, 2026-12-25, relayed).** Editing, git and driving
  jobs over ssh stay there; everything else runs on a build server under a
  claim.

- 2026-12-25 (the coordinating session): expiry's share, the time index, the
  hashed first proposer and the replay rule are accepted, for the maintainer's
  approval with the write path. Its two mends (the design's 4.4.3a): an old
  incarnation is retired once every replica of the shard holds the same last
  sequence of it, since a crashed node cannot say what that was; and a
  restarted node's stamps rest on Dannan's durable ceiling. Why not on the
  out-of-bounds check: it misses a clock under 2 s off and a node that has
  heard no peer.
- 2026-12-25 (the coordinating session, on Mimir's proposal; the maintainer
  approves it with the write path): a node whose clock cannot stamp passes
  commands to a replica with a good clock, by joining's forwarding, for merging
  and agreement keys alike, and refuses only when it can reach none. It serves a
  shard from its own copies again only once it has caught up. Why: every command
  works on any node; a slow clock comes back only by being set, so refusing
  could last for ever; and such a node takes in no peer's writes, so its own
  reads would go stale. So this part needs joining's forwarding first.
- 2026-12-25 (proposed by Mimir on the coordinating session's review; part of
  what the maintainer approves with the write path): a merging key's state is
  its writes replayed in stamp order, and a replica forgets an ended key only
  once it has heard every other replica past the key's end. Why: the first
  rule, a new life after "the old one's expiry", did not settle an extension
  made on one replica while another had dropped the key. In a scratch model
  this rule ended right in all 121,880 scripts; forgetting by a replica's own
  clock ended wrong in 13,240. The model covers a set only, not Mimir's code.
- 2026-12-25 (the coordinating session): the whole-map walk of expiry's turn
  is recorded as a known fault of 0.2.x and mended in 0.3.0, with no patch
  release unless a user is hurt. Why: the maintainer's wish for less churn.
- 2026-12-25 (Mimir's proposal, for the coordinating session to read): when catch-up or repair and expiry
  are all behind, each class keeps its 10% floor, and the loader takes the
  rest of the 50% first. Why: they
  restore copies, and an overdue key is already hidden from reads.
- 2026-12-25 (the coordinating session's objection, then its agreement): the
  test that expiry drains under load runs on stepped time, over the expiry
  component and the in-process agreement fake, not on a real node over a
  socket as first planned. Why: over a socket it is a race against the wall
  clock on a shared machine, and the node program makes its own clock, with no
  way in for a test added to what ships. The bound is Valkey 8.1's documented
  one (its slow cycle tolerates no more than 10% of the expired keys in
  memory); Valkey gives no time for it, so the 100 steps are ours. Only the
  backlog is counted, by name, never the callers' own keys.
- 2026-12-25 (the coordinating session): catch-up without a kept store is
  mended now, before the write-path redesign, by batches of at most 256.
  Repair of damaged records takes the same batches in the same change. Expiry's
  share, and repair's order and retry (one bad shard holding up the others),
  stay with the redesign. Why: a node that can never rejoin is a fault today,
  not a matter of speed.
- **2026-12-25, law 2 reworded by the maintainer, "Carry it as written"
  (relayed by the coordinating session):** background work must happen, with
  a reserved, never-zero share that rises with its backlog. In
  docs/principles-and-laws.md on develop, with Mimir's background work named:
  expiry, catch-up, repair, reclaim. The branches take it from develop.
- 2026-12-25: the Keys screen goes past empty pages by itself, at most 50 a
  click and 20 ms apart. Why: at 1,000 keys a page a rare key could be 200
  clicks away; the rest between pages, and the end after 50, keep the screen
  from being the client that slows writers.
- 2026-12-25: a key page examines at most 1,000 keys, not 10,000, and the walk
  keeps the database lock throughout (agreed with the coordinating session).
  Why: beside pages of 10,000 asked for without a pause, a typical SET took
  8.4 ms against 0.23 ms alone. A lower bound was preferred to a lock break.
- 2026-12-25: the key browser walks as SCAN does, by its own route, not the
  kit's list. Why: the kit's list over held items copies and sorts every one
  for each page, and takes a short page as the last, which a walk with a
  pattern is not. A key is named by the base64url of its bytes, because the
  text shown for bytes that are not UTF-8 cannot be turned back. It counts no
  look-up, as MEMORY USAGE does not. It removes no expired key it meets, so a
  read stays a read; a page examines at most 1,000 keys, so a pattern few
  match never holds the database for long; a view gives at most 100 elements
  and 64 KiB. A key over 32 KiB is listed without an id, because the HTTP
  request's head is bounded at 64 KiB.
- 2026-12-25: the admin screens are read from a directory, `admin.plugin`,
  /usr/share/mimir/admin by default, and served by the kit's Common at
  /admin/. When the default holds no manifest the node says so once and serves
  the API alone, because a source build has no screens; a directory the
  operator named, or a manifest that is not of contract 1 or whose module is
  missing, stops the start, because a console would only find it broken later.
- **The admin event stream** (`GET /api/v1/events`, `mimir:read`), 2026-12-24:
  - One sampler for all streams, running only while one is open: once a
    second it takes one reading (INFO's clients, stats and persistence) and
    offers it to each. Not a reading a stream, since each takes the
    database's lock.
  - A reading is `operations_per_second` (the commands counted between two
    readings over the injected time between them; null in the first),
    `connected_clients`, `blocked_clients` and `catching_up`. No memory
    figure, which the design had: Mimir measures none, and one is not made
    up. It is added with `used_memory`.
  - It is sent when it differs from the last one sent; a stream still writing
    skips it and gets the latest when it is ready. After 15 s with nothing
    sent, a comment line.
  - `admin.streams` (1024) and `admin.streams_per_subject` (64), past either
    429 `rate_limited`. Mimir's own until the kit has them.
  - Stopping the listener ends every stream first: the HTTP server waits for
    what is in flight, and a stream has no end of its own.
- **2026-12-24, the admin node lists** (this session's). `keyspace` has no
  average ttl: Mimir measures none, and a 0 would be read as one. Text from
  a client that is not UTF-8 (a slow log argument, a user or client name) is
  shown quoted and escaped as MONITOR shows it, since JSON carries no other
  bytes. A setting's value is neither sorted nor filtered on, and
  Valkey's secret setting names are answered null, in one list, though Mimir
  has none of them yet. A slow log filter cannot name the arguments, so a
  caller without `mimir:data.read` cannot guess at them. `persistence`
  follows feature/durable-store, where what it reports exists.
- **2026-12-24, a user's ETag is the count of the users' committed changes**
  (this session's; it replaces Dannan's ballot, chosen earlier the same day
  and never built). The count is `Record::serial` of the users' register: the
  same on every node, 0 before the first change, and in the record each
  proposal is given, so If-Match is compared where the change is made and
  cannot race another. The ballot moves on a strict read too, and is not known
  inside the change. A digest of the user would let whoever has `mimir:read`
  try guesses against its passwords; leaving them out would miss a password
  changed meanwhile. A change to another user changes the tag too: refused
  needlessly at worst, never accepted wrongly. The refusals' log leaves out
  channels as well as keys without `mimir:data.read`: both are users' data.
- **2026-12-24, who runs an admin change** (this session's). A session marked
  internal: it is in no list of connections, is asked for neither
  authentication nor the ACL, and CLIENT PAUSE does not hold it, since this
  API is the way back; the route's scope is its gate. The rest is a
  connection's: arity, agreement, the slow log with its masking. It needs no
  timer: no such command blocks, agreement ends itself, and past the route's
  deadline the kit answers `timed_out` while the audit line still tells the
  true outcome.
- **2026-12-24, what PUT of a user takes** (this session's). `enabled` and
  `rules` (as GET shows them) replace what was there; `password`, when given,
  replaces every password, and without it they are kept, since a reader cannot
  send back what it is never shown. A password, a hash or a flag inside
  `rules` is refused, so no secret stands in a field this API shows.
  A user is created by the same PUT, with `201`, and it carries If-Match as
  every PUT does: the tag is the count of all the users' changes, so any
  user's serves, and `default` is always there to read it from. Two makers of
  one name cannot both win: the second is `412 changed`.
- **2026-12-24, what a change through the admin API answers and records**
  (this session's). PUT of a user answers it as it now is (`201` when made,
  else `200`) with its new ETag; DELETE answers `204`. Either says
  `"administrators": 0` in a body when no user is left that can sign in and
  run ACL SETUSER. The store's refusals: `users_changed` is `412 changed`; an
  outcome not known is `503 timed_out`, since the change may stand; any other
  CLUSTERDOWN, and LOADING, is `503 unavailable`, nothing made; a count of
  zero is `404 not_found`; the rest `400 invalid` with the store's words. The
  audit line is written when the true outcome is known, even after the
  route's deadline has answered, with every outside word quoted, since a
  newline in one would forge a line. The password goes to SETUSER before the
  rules: an unclosed parenthesis in the rules would otherwise swallow it into
  an error's text.
- **2026-12-24, a setting's ETag and its guard** (this session's). `GET
  config/{name}` is added, since a PATCH needs an ETag to name. The tag is the
  value itself in hex, not a digest or a count: the same reader may read the
  value, a node's settings have no count, and it needs no hash. So a secret
  setting gets no tag, and a PATCH of one is refused. The change carries the
  value read (`Session::setting_was`), and CONFIG SET's own handler compares it
  with the value it is about to replace, under the lock or inside the
  agreement, so two changes from one reading cannot both win, on one node or
  two: the later is `412 changed`.
- **2026-12-24, how the admin listener is wired** (this session's). A
  member's version is the one it already advertises under Mimir's own name,
  so no new advert. An admin certificate that cannot be read refuses the
  start, naming admin.tls.certificate, never a node running without the
  API it was told to serve. Its TLS groups are the Suite's alone, whatever
  the RESP port's relaxations allow: a console is a current browser.
  `/api/v1/cluster`'s id is `mimir`, the space's name, since a cluster has
  no id of its own.
- **2026-12-24, the admin info route** (this session's). It answers every
  section INFO has, `commandstats` and the rest included, and adds no
  `cluster` section of its own: catching up, damaged records and repairs are
  already figures of `persistence`. Figures keep their INFO names, so the
  two are read side by side.
- **2026-12-24, what the admin listener says of the cluster** (this
  session's). A member's state is Dannan's reading: present is `up`,
  draining `leaving`, silent or departed `down`; `joining` is never said of
  another node, since no record tells it. `/ready` is ready once this node's
  acceptors vote, since before that it cannot take its part in a write.
- **2026-12-24, the admin listener's settings** (this session's).
  `admin.listen.port` turns it on; there is no default port. The keys are
  spelt as Dannan's develop spells a listener's. The package's pair is what
  serves when no certificate is named, so "the operator's own" is any other
  path: an address off loopback is refused until `admin.tls.certificate`
  names one, with no marker to keep true. The packaged pair's relaxation
  (`mimir.admin.classical_certificate`) is allowed by default, as ruled; the
  operator's own classical certificate is refused until allowed, as on the
  RESP port. Step-up's acr list defaults to Lugh's `urn:lugh:acr:phr` and
  the password's; an empty list is off. No `admin.verifier` until there is a
  second kind.
- **2026-12-25, a race with the clock is forced, not only mended** (the
  coordinating session). A test holds the API's one thread while the clock
  moves, so everything the move makes due is queued before any of it runs;
  the case is seen red with the mend undone. Reason: a mend for a hang seen
  once proves nothing until the hang can be made at will.
- **2026-12-24, INFO counts the open TLS connections by negotiated group**
  (this session's): `mimir_tls_groups` in the Clients section, so an operator
  sees who still needs the classical groups before refusing them again.
  CLIENT LIST gains no field: the relaxation's WARN already names the peer.
- **2026-12-24, the admin listener is written on the present Dannan pin**
  (this session's). The password sign-on needs a later Dannan, whose
  agreement code changed much; taking it now would make the repin twice.
  Bearer tokens cover the listener and its routes until then.
- **2026-12-24, how the large-request and large-reply logs are measured**
  (this session's, by the probe of valkey-server 8.1.1). `Session::replied`
  carries what an EXEC has answered so far, since Valkey logs each command in
  it with the reply up to then; execute() resets it. A waiting command copies
  its request's size and whether its reply is dropped when it starts to wait,
  because a run of writes has several in flight on one session.
- **2026-12-24, 0.3.0 ships joining first, on sets of 3** (the maintainer,
  "Sets of 3, ship joining first", relayed by the coordinating session). A
  set of 5 is a setting. A command across sets is refused with a named error
  until Dannan's forwarded transactions arrive, and 0.3.0 does not wait for
  the paged move. This goes against joining.md's recommendation to wait for
  both; the bounds are Dannan's and temporary, and the docs say so.
  The maintainer was then shown the figure (a slot of over 4096 names cannot
  move, so past about a million keys at 256 shards a cluster cannot grow or
  repair) and kept it, "with the limit stated". It is in the CHANGELOG's
  0.3.0 section; the README and docs state it when joining lands.
- **2026-12-24, the counted reads' mend ships "Only in 0.3.0"** (the
  maintainer, relayed by the coordinating session). No 0.2.x patch. 0.2.1
  and 0.2.2 keep the fault: ZUNION, ZINTER, ZDIFF, ZINTERCARD and SINTERCARD
  can read a key as missing inside a writing EXEC or a script.
- **2026-12-24, client TLS names no group list** (the coordinating session
  asked every project: on OpenSSL 3.5 a ':' between the hybrid and X25519
  lets a hybrid-capable client settle for X25519). A search of the code,
  docs, examples and package found none. Corrected the same day: OpenSSL's
  defaults do not stand on the pinned Dannan, which refuses a listener that
  names no groups ("Resume here", item 1c), so 0.3.0 must name them. A list,
  if one is ever added, is written `X25519MLKEM768/X25519:P-256`. Not
  tested: which group a hybrid-capable client gets.
- **2026-12-24, the TLS policy of both client-facing listeners**, applying
  the maintainer's ruling of 2026-12-13 (the coordinating session confirmed
  it stands, and withdrew a list that offered X25519 and P-256 by default):
  X25519MLKEM768 and mldsa65 alone by default; classical groups, the
  operator's own ECDSA or Ed25519 certificate, and a client's classical
  certificate each under its own named relaxation, refused when unset, a WARN
  at each use; the refusal of a certificate names its setting; no RSA; made
  once in the root for the RESP and admin listeners. The client-certificate
  relaxation needs no ruling of its own: the same ruling covers it (the
  coordinating session). The admin listener's
  packaged P-256 pair keeps its ruled exception. The settings are spelt as
  Dannan's develop spells them (`tls.relaxations.<name>.refuse`), so the
  repin renames nothing. The cost: an ordinary client without ML-KEM and
  ML-DSA cannot use `tls.port` until the operator allows the classical ones;
  the release notes must say so.
- **2026-12-24, the script table mend goes first to feature/admin-api, its
  own commit, and ships in 0.3.0 with no 0.2.x patch release** (the
  maintainer's answer, "Wait for 0.3.0"). They were told that 0.2.2 has the
  same code and that the mend and its test are already public. The live
  nodes run 0.2.1, on loopback only.
  Read on the live nodes afterwards, and sent to the coordinating session
  for the maintainer: the one user is the open default; the hosted site
  needs EVAL to release its write lock, so refusing EVAL by ACL would break
  it. Mimir's recommendation is to leave them as they are until 0.3.0.
  With those facts before them the maintainer kept "Wait for 0.3.0"
  (relayed by the coordinating session).
- **2026-12-24, the storage order** (the maintainer, to every project that
  stores data, relayed): "All projects that store data need to be: any
  number of nodes. nodes can come and go. nodes add redundancy and capacity.
  No node special, no (permanent) role special." Clarified the same day:
  "there are valid cases for full replication": small data every node reads
  may be whole on every node; data that grows must spread. A keyspace grows,
  so placement in 0.3.0 stands. In Mimir the users, functions and scripts
  are the small data. An audit is owed; no code changes for it until the
  fixes are sequenced with the maintainer.
- **2026-12-24, placement on replica sets comes into 0.3.0 with joining**
  (the maintainer's correction, relayed by the coordinating session): every
  node holding every key was never the plan at any durability level. Shards
  go on replica sets by placement::by_capacity among nodes advertising
  `mimir`, move by transfer(), and a node outside a set forwards (ruling
  38). `decided` is a majority of the shard's set; `ephemeral` keeps
  answering. This ends the hold on "routing with placement". Reason: only
  then does a new node add storage and write throughput, and a cluster
  outlive more losses, by repair between them. Paper first.
- **2026-12-24, joining a running cluster is in Mimir 0.3.0** (the
  maintainer, relayed by the coordinating session), on Dannan's
  agree::Admission, with a wanted() of Mimir's own and the store's catch_up
  where seed() does not fit. A node is added by joining, never by
  refounding. The 0.3.0 cluster itself is founded once, at the live upgrade,
  on the same three nodes, its keys restored from an export (the
  coordinating session's reading of the maintainer's words, 2026-12-24; the
  maintainer sees it again in the release plan). The
  fourth live node joins after the live 0.3.0 upgrade. This replaces the
  2026-12-08 decision that joining is unscheduled. Reason: 0.2.1 cannot
  take a node into a running cluster, and refounding needs an outage.
- **2026-12-24, the live nodes' open default user goes at the 0.3.0
  upgrade** (the maintainer, relayed by the coordinating session): real
  users with passwords in secrets.yaml, the hosted site given a user of its
  own that may run EVAL, and `default` off. Nothing changes before.
  Reason: today any program on those hosts may run any command.
  Found the same day: the site's store URL takes a
  user name and password, read from its own secrets.yaml, and it speaks only
  to the node on its own host. Mimir's proposal is `auth.plaintext` with the
  listener on loopback, not TLS: the password then never leaves the host.
  A listener on any other address needs TLS. The order is in item 6 of the
  release steps.
- **2026-12-24, latency-tracking-info-percentiles takes what Valkey's
  strtod takes, but refuses nan.** Reason: a percentile that is no number
  can only be shown as nonsense. Valkey's own answer to nan was not probed.
- **2026-12-24, a client that leaves while its command waits is not
  counted**, in the statistics, the latencies or the slow log: Valkey
  counts none for a blocked client that is killed.
- **2026-12-24, MIGRATE's failure is counted when its target has
  answered**, its call when it is accepted: the talk with the target is
  off the lock, so the outcome is not known at the call.
- **2026-12-24, Mimir's own refusals inside a script or a transaction
  (an undeclared key, a view not yet whole) count as rejected calls**:
  the command did not run, which is what Valkey's rejected means.
- **2026-12-24, the BLMOVE fault is mended ahead of the counters, on
  feature/admin-api, as its own commit.** Reason: the counters' blocking
  test cannot pass without it, and a client left waiting for ever is a
  fault of its own.
- **2026-12-24, the counters' nested, refused and blocking cases follow a
  probe of Valkey 8.1.1.** Reason: tests come from Valkey's behaviour,
  and its documentation does not say how these count.
- **2026-12-24, after the slow log's full run failed five tests on
  wrong expectations, only CommandServer ran again, not the suite.**
  Reason: only that test file changed, and the other suites had passed
  on the same library.
- **2026-12-24, a durable node whose store has stopped on a fault
  refuses SAVE, BGSAVE, BGREWRITEAOF and SHUTDOWN SAVE.** Reason: the
  ruling's ground is that every answered write is already on disk, and
  a stopped store keeps nothing more; Valkey's SAVE also fails when it
  cannot write. SHUTDOWN SAVE FORCE still stops the node.
- **2026-12-24, the maintainer ruled "Answer as Valkey" for SAVE,
  BGSAVE, BGREWRITEAOF and LASTSAVE on a node that keeps its data on
  disk.** SAVE says OK, since every answered write is on disk at a
  majority; BGSAVE and BGREWRITEAOF give Valkey's started lines;
  LASTSAVE gives the time of the store's last sync. No RDB or AOF file
  appears. A node with no state directory goes on refusing. This ends
  ruling 31's "until Dagda" for durable nodes.
- **2026-12-24, INFO's store figures come through a function in
  DatabaseSettings, given by the root,** as MIMIR NODES' addresses do.
  Reason: the cluster's Agreements knows only Dannan's AcceptorStore,
  which has no figures, and nothing under mimir/ should name Dagda.
  Seals are left out: they say nothing an operator acts on.
- **2026-12-24, the suite is not run again for 6c items 3 and 4.**
  Reason: nothing mimir_tests compiles changes between item 2's run
  and theirs (the root, tools/mimir_node.cpp, is exempt from the IoC
  check; cluster.h and node_restart_test.cpp are the client tests');
  the same 582 tests twice would be a wasted run. Their gate is the
  red and green NodeRestart runs, the client tests whole and the
  differential. The sanitizers before the squash run the suite once
  more in any case.
- **2026-12-24, Mimir's row in Dagda's keep-both table is "None:
  everything is under agreement"** (answered to Dagda that night).
  Mimir's only use of Dagda is DurableStore under Dannan's agreement;
  it founds no register space, so keep_both and later_write_wins do
  not apply. Provisional, not a row: if Dagda's large-object draft 2
  puts claims in a register space, Mimir writes each claim under a
  name unique to its write (the agreement's dot) and the agreed
  record settles which stands. Sections 3, 7, 8 and 13 of Dagda's
  keep-both design 2 read on 2026-12-24: its table carries Mimir as
  "none: everything is under agreement on DurableStore", which
  stands. For the large-value design, what a register space would
  give: a `get` is this node's own head and waits on no one, a
  register does not record whether its commit reached a majority,
  and a blind write to an unsettled entry is refused; so a claim
  keyed by its write's dot never conflicts, and whether a claim
  stands is read from the agreed record, never from the register.
  A row is owed only if the large-value design founds a space.
  Corrected to Dagda the same night: the stopped, unreleased
  feature/checkpoints does found one (DagdaCheckpointStore::commit,
  a RegisterOp::put with refs into its checkpoint space); no such
  space exists outside test stores, and its rule and settle are not
  designed: they go to the maintainer if the branch is ever revived.
  Mimir has no call to Dagda's Leases on a branch that ships, so
  Dagda's 0.9.0 change to standing() and release() needs nothing.

- **2026-12-24, the expiry and RANDOMKEY faults are mended in 0.3.0 only**
  (the coordinating session, 2026-12-24). Both are in 0.2.1 and 0.2.2, whose
  keyspace code is identical (read, not run). Active expiry's costs memory
  only, and hardly any on a large keyspace, since a turn stops at 200 keys;
  so no memory test at that size. RANDOMKEY's is a wrong answer, but rare:
  should the hosted site call it, a patch is the maintainer's question.
- **2026-12-24, the command logs hide what Valkey 8.1.1 hides, and
  nothing is written for a secret Mimir cannot hold.** `redacted`
  covers AUTH, HELLO's AUTH, everything after ACL SETUSER, GETUSER and
  DELUSER, and MIGRATE's AUTH and AUTH2, each from the probe and each
  with a test. CONFIG SET's secret values (requirepass, masterauth,
  primaryauth, masteruser) get no code: they are not Mimir settings,
  the CONFIG SET is refused and never logged, and code no test can
  reach is not written. `admin.users` is redacted, test first, when
  the admin listener's settings exist.
- **2026-12-24, the slow log's two settings are one each under
  Valkey 8.1's two names, and the other two logs' four settings exist
  now** (commandlog-request-larger-than and the rest, at Valkey's
  defaults), before those logs do. Reason: CONFIG GET and SET of a
  name Valkey has must not be refused; the logs themselves are step
  0's item 4.
- **2026-12-24, a test written ahead of its code stays out of the
  staged tree until the gate before it is green**
  (build/admin/pending-commandstats-test.cpp). Reason: a gate runs
  once, and a test with no code in the tree would fail the slow log's
  green run for a reason that is not the slow log's.
- **2026-12-24, the new command-log tests run on a clock of 1 ns
  ticks** where what is tested is what is logged and not for how
  long. Reason: every entry is then 0 us whatever path the command
  took, so the test does not rest on tick counts that are only read,
  never yet run.

- **2026-12-24, Dagda 0.9.0 is held for keep-both (the maintainer, about
  00:40Z, relayed by the coordinating session: "Hold 0.9.0 for it").**
  It is not tagged until no acknowledged register write is dropped when
  a split heals, gated; about one P0 stage of Dagda's work longer, no
  date. Reason: his "accept the loss - no". Nothing changes in Mimir's
  design (agreement over DurableStore is not that fault); only the tag
  Mimir's pin waits on moves, and the coordinating session says when it
  lands. The chain note's hold was tightened: every durable store
  applies at every keep until a delta is known applied by someone
  before a quorum can commit it; Mimir 0.3.0 already does. The two step
  0 notes (COMMANDLOG mended with SLOWLOG; the two-script fault case)
  are accepted as written.
- **2026-12-23, Mimir 0.3.0 applies at every keep on a durable store; no
  delta is kept on the codec's chain answer alone (the coordinating
  session, on Mimir's recommendation; it tells the maintainer the
  outline).** Reason: the maintainer's ruling on Dagda's split
  ("accept the loss - no"): a quorum that kept a delta on chain alone
  and cannot make the value holds the committed value nowhere. The
  docs state the cost as the store's, with Mimir's figures marked
  estimated until Dagda's measurement replaces them, and name the
  fix. Chain-alone follows only when the argument (the summary carried
  in the record, the order-free part for merge writes, the property
  test, the fuzz target) has been read by the coordinating session and
  put to the maintainer; Dannan 0.17.0's check in the accept is not
  Mimir's route out. Against the capability rule: hundreds of
  agreement writes a second to one large durable key is a limit the
  maintainer must see, so it goes to him with the 4.2.2 redesign when
  that is brought for approval, in a line of its own with the numbers.
- **2026-12-23, a key's summary is carried in the record, in a fixed
  field, and read out by summary(value); it is no longer defined only
  as a chain over history (Mimir, on the finding in Dannan's chain
  note).** Reason: a store fills a whole value's summary itself and
  acceptors compare summaries, so a replica that took a name whole
  must hold the same summary as one that took the deltas, or every
  later delta is asked for whole at one of them. Agreement deltas
  still advance it at the cost of the delta. Open: merge writes
  outside agreement need an order-free part, not yet designed.
- **2026-12-23, `admin.step_up` is the acr list the marked routes accept
  plus a max_age, and its default is Lugh's step-up acr and
  `urn:dannan:acr:password`, max_age 300 s (the coordinating session,
  on Dannan's review and Mimir's recommendation; it tells the
  maintainer).** Node tokens stay refused on those routes; an empty
  list is off and WARNs at start. Reason: a fresh password sign-on
  inside max_age is a real re-authentication, and a default that leaves
  a new package unable to administer itself is a limit of our making.
  Held to: the docs say in plain words that the password acr is one
  factor and not phishing-resistant, and how to narrow the list to
  Lugh's alone; a test that a password session older than max_age is
  refused with step_up_required and a fresh one passes; a test that a
  configured token and a node token are refused whatever the list.
- **2026-12-23, one measure of a command's run for LATENCY HISTOGRAM,
  the slow log and commandstats: the time this node spent running the
  command's code under its lock, told once when the command is
  answered (the coordinating session: not held, mend it with the slow
  log, red first).** Finding, Mimir's own: the histogram does not time
  a write's handler. In Database::execute_one the timer (LatencyRun)
  is destroyed before the proposal is made (AfterUnlock), and the
  handler runs later in the agreement's speculation, untimed; a
  command a transaction or a script runs is counted again on every
  retried speculation. The measure is the accept span plus each run of
  the handler in speculation; time waiting on agreement is left out,
  as Valkey leaves out blocked time, and is a separate figure the docs
  name. Held to: the corrected SET expectation in
  LatencyHistogramAsValkeysTracking carries its reason from Valkey's
  definition (the command's execution time), and a case that shows the
  fault is seen red before the mend.
- **2026-12-23, the Codec chain call is Dannan 0.16.0's, design first
  (the maintainer, "0.16.0, but design first", relayed by Dannan).** It
  lands in 0.16.0 on its own, after a design note the coordinating
  session has read, answering what a store that has not applied answers
  to prepare and adoption, and need_whole when chain refuses. Dannan
  sends the note to Mimir and Dagda once its gate of four is running.
  It replaces "asked of Dannan for 0.17.0". Mimir's property test and
  fuzz target for the chained summary follow that note.
- **2026-12-23, the slow log and INFO's counters are built now, as
  admin step 0 (the coordinating session's yes, with three conditions:
  per node and said so, redaction checked against the command table,
  injected time only).** Reason: both are Mimir's own gaps against
  Valkey 8 (the capability principle), and the admin API ruled into
  0.3.0 would show empty figures without them. The slow log's duration
  is the time the command's code ran on this node (what LATENCY
  HISTOGRAM times); time waiting on agreement is not counted, as Valkey
  leaves out blocked time, and is a separate measure for the API.
- **2026-12-23, Mimir's answers to Dagda's large-object draft 1** (in
  "Resume here"): no bound in Dagda on "nowhere"; every command keeps
  hold, write, retain, commit, drop; Mimir computes no Dagda id. The
  coordinating session holds draft 2 to saying that it replaces the
  maintainer's rulings 1 and 3 of 2026-12-15 on Mimir's lease proposal
  (his to confirm) and to the ephemeral queue giving backpressure and
  falling to disk; the error-on-read consequence goes in its question
  to him. Reason for agreeing to the replacement: a hold frees only a
  copy nothing ever named, and a Mimir upload cannot outlive its
  connection.
- **2026-12-23, the admin API and plugin ship in 0.3.0 (the maintainer,
  "In 0.3.0", in the coordinating session's question round, relayed by
  it; it supersedes "after 0.3.0" of 2026-12-13 and the entry below).**
  Also his, the same round: the key browser "Yes, after first cut",
  under `mimir:data.read`; a packaged node's admin listener "On at
  loopback" (the package makes a self-signed ECDSA pair at install; the
  coordinating session adds P-256, no RSA, key readable by the service
  user only, made once, never overwritten on upgrade, and a
  non-loopback address needs the operator's own certificates); the
  password sign-on for standalone pages is built once in Dannan's kit
  in 0.16.0, Mimir writes none. So 0.3.0 waits on Dannan 0.16.0's kit
  too; Lugh's verifier does not hold the tag. The coordinating session
  allows a start now, behind 6b and 6c: the typed models with the text
  byte for byte, the redaction list, the handlers over them, red
  first; the listener, TLS config and stream bounds wait for Dannan.
  Packaging follows: debian/mimir.postinst makes the pair (openssl,
  ECDSA P-256), beside 6b's custody notes.
- **2026-12-23, the admin plugin is worked on now, its release slot
  unchanged.** The maintainer's "Your Tir Admin plugin should be higher
  priority" (to every Tir stack session, relayed by the coordinating
  session; a peer's relay) is read as moving the work, not the slot:
  the design note and what needs no cores run beside the waits, behind
  persistence and the write-path redesign on cores. The slot itself he
  has since ruled (the entry above: in 0.3.0). The note's own decisions
  are in "Resume here" (the plugin entry) and build/designs/admin-api.md.
- **2026-12-23, 6b and 6c's green run stay on one build server; after
  the repin Mimir waits on any.** Why: the prefixes at Mimir's current
  pins exist only there and a cold build of a pin about to be left is
  waste (accepted by the coordinating session); the repin builds
  against the shared Dannan and Dagda prefixes on every server.
- **2026-12-23, the chained Codec call is asked of Dannan, not worked
  around.** A delta keep on DurableStore reads and hashes the whole
  value; the mend is Dannan's Codec call and Dagda's append-only keep.
  Why: a cost from a lower layer is fixed there (the capability
  principle); the coordinating session says not to design around it.

- **Build ahead of an upstream release, on a branch (the maintainer,
  2026-12-23: "Ok, do this please", to the coordinating session's
  proposal, relayed by it).** While Mimir waits on an upstream release it
  builds and tests against that upstream's develop in a private prefix,
  on a feature branch; it merges to its own develop only after the
  upstream's tag; nothing is packaged, released or deployed on an
  untagged pin; an integration fault goes to the upstream session and
  the coordinating session at once; this runs behind Mimir's own
  critical-path work, on ordinary claims. Mimir already works so:
  feature/durable-store builds against Dannan develop (efd28c4f) and
  Dagda develop (087326d6f) in node-c's d16 prefix. What it adds: move
  the Dannan pin forward on the branch as 0.16.0's work lands (the
  stamped change is on its develop at 9cfb925a, the custody ceiling mend
  next), and Dagda's as 0.10.0's lands, before the tags, after 6b and 6c.

- **Three rulings of 2026-12-23 (the maintainer, through the question
  tool to the coordinating session, relayed by it and by Dannan).**
  (1) "Both in 0.17.0": Dannan 0.17.0 carries the batched round (design
  6, a to d) and the one-slot multi-name accept (6f, with its own
  proof). Mimir 0.3.0 waits for it, as "All in 0.3.0" already says.
  (2) "Accept, add one-slot write": design 8.7 as recommended. A command
  over keys in different slots is a Dannan transaction, about three
  round trips; a guarded EXEC is two; keys that share a hash tag cost
  one. Reason: one round trip each holds for one key; several keys in
  several slots cannot be agreed in one. The coordinating session tells
  AthenaSIP what hash tags buy. (3) "1 MiB, large in 0.3.0": a round or
  a merge run carries a value of about 1 MiB at most; a larger value
  lives in Dagda by reference, and that ships in 0.3.0. Reason: values
  of tens of MiB through agreement are the large data Dannan is not to
  carry, and a 1 MiB refusal with nothing behind it would break "as
  capable as Redis". Supersedes 2026-12-20's "large values are 0.4.0's"
  and 2026-12-13's "measured inline limit, at most 64 MiB"; the
  measurement is no longer owed.
- **The large-value upload lifecycle is in Dagda 0.10.0 (the
  maintainer, 2026-12-23, through the question tool to the coordinating
  session).** Mimir 0.3.0 takes large values on Dagda 0.10.0. Reason:
  his rule that planned work goes in the next minor; Dagda had it after
  0.10.0. Dagda writes one design for all its hosts, to the maintainer
  before code.
- **The clock ceiling mend is Dannan 0.16.0 (the maintainer, relayed by
  Dannan and the coordinating session, 2026-12-23).** Mimir keeps its
  carry in --init-state until its pin is 0.16.0, then removes the carry
  and keeps the test. Dannan's tests include a state Mimir carried.
- **6c fills the view by a majority read, not from the store alone
  (this session, 2026-12-23; Dannan agrees it is the safe shape).** A
  ready store votes at once; the view is not whole and no key settled
  until each slot's names are read strictly at a majority and filled.
  By Agreement::read, not catch_up, which writes over what a voting
  store accepted since (In hand, 6c item 2).
  Reason: AcceptorState has no mark of a decided value, so a fill from
  disk could serve an accept that never committed. Dannan answers, after
  its 0.16.0 gate, whether a decided mark can be kept and whether the
  read needs no recovery_wait; the shape is revisited then.
- **The coordinating session accepted design revision 3 (2026-12-23).**
  Its review, not the maintainer's approval: code still waits for the
  three-node run and his yes.

- **A cut-off node keeps answering; Dannan reviews now (the maintainer,
  2026-12-23, through the question tool).** (1) "Keep answering": a node
  that can reach no other replica goes on taking `ephemeral` writes, on
  both sides of a split, merged when it heals; what is on that node only
  (bytes and age) is reported in INFO, and an operator may set a bound,
  off by default, past which such writes are refused with a named error.
  Reason: Redis's own default (min-replicas-to-write 0) and the one rule.
  (2) "Dannan reviews now": Dannan's session reads and answers the design
  request now, an exception to its 0.16.0-only order, since 0.3.0 waits
  on Dannan's batched round. Passed on through the coordinating session.

- **The write-path design: the maintainer's four answers (2026-12-23,
  through the question tool).** (1) "Wait for reviews": no code until the
  coordinating session and Dannan's session have reviewed
  build/designs/write-path-rethink.md and the three-node run is done.
  (2) Agreement commands (locks, pops, scripts, default INCR) are gated at
  "One round trip each": one majority round trip and no more, shared by
  every write of the tick, equal to or better than Valkey under
  pipelining or many clients; merging writes at `ephemeral` equal Valkey
  outright. Reason: ruling 23's round is a floor Valkey does not pay.
  (3) "Keep agreement" as INCR's default class (ruling 3 unchanged);
  plain-speed benchmarks use SET. (4) "All in 0.3.0": 0.3.0 waits for the
  whole redesign, Dannan's batched round included; nothing goes to 0.4.0.
  While the code waits, 6a to 6c go on, since 0.3.0 needs them either way
  (this session's choice; it replaces "6a to 6c are parked behind it").

- **Design first, then code (the maintainer, 2026-12-23, chose "Design
  first" over fixing Mimir's copies at once).** The coordinating session
  asked for Mimir's copy removals now, each measured; the maintainer chose
  to have the redesign (Mimir's share, the batched round asked of Dannan,
  ephemeral and durable paths, the -c 50 -P 1 bound) written and brought to
  him before any code. Reason: a rethink, not tuning; copy removals in code
  the redesign replaces would be wasted. Each change after approval still
  gets a measured before and after in per-write CPU on one claimed node.

- **The gate by durability (the maintainer, 2026-12-23, verbatim: "Yes -
  fair - onviously in high durability the writes must be slower, there's no
  other way. But for ephemeral mode, it needs to be as fast as redis").**
  Ephemeral mode (no durable store) must equal or beat Valkey 8 as configured
  by default (no AOF, no wait for replicas), same hardware and client
  settings. Durable mode is compared with Valkey under appendfsync always
  and may be slower by what the flush costs, no more. Reason: a flush per
  commit has a physical cost (0.7 to 1.9 ms on the build servers' NVMe);
  ephemeral mode has none, so anything slower there is Mimir's or Dannan's
  overhead. Still to settle with numbers: whether ephemeral mode's reply
  waits for a majority holding the write in memory: settled by the
  existing rulings, not by a new default. Ruling 24 names the levels:
  `ephemeral` answers at once, `decided` waits for a majority in memory.
  (The coordinating session's default, first adopted here, was `decided`
  under another name; corrected the same day.) Margins use eth0's loaded
  average (0.66 ms worst pair), not its best case.

- **The performance gate is a standard Redis server (the maintainer,
  2026-12-23, verbatim: "The performance needs to equal or exceed a standard
  Redis server.").** Reason: Mimir is a Redis-compatible server; a tenth of
  Valkey is not acceptable. The rethought write path is gated on equalling
  or beating Valkey 8 on the same hardware and client settings (M4's
  shapes: one key and many keys, -c 50 -P 1 and pipelined). At -c 50 that
  needs a commit under about 0.67 ms, round trip included; the durability
  choice (flush per commit against majority-in-memory with group flushes)
  goes to the maintainer with the design.

- **The write path is rethought before anything else (the maintainer,
  2026-12-23, verbatim: "No, if it's that shit you need to rethink your
  architecture").** Reason: one key at about 8,000/s (a tenth of Valkey) and
  1,600/s over many keys on one node is not a database; tuning the
  register-per-key path is not enough. The design starts from a measured
  breakdown (the coordinating session's condition) and goes to the
  maintainer before code. 6a to 6c wait behind it.

- **2026-12-23, how custody is made and packaged (this session's
  choices, following Lir and Dannan, stack rule 4).** --init-state makes
  whatever a state lacks (the id, the custody) and refuses when it lacks
  nothing, so a 0.2.x state gains custody without becoming new. A
  credential's new root is the only thing on stdout, as dannan-node and
  lir-node print it, because the operator pipes it to systemd-creds and
  an event line beside it would be sealed into the credential; the event
  goes to stderr then. The package does not make custody in its
  postinst: sealing needs the host's systemd credential key, which a
  container or a chroot build has not, and Lir and Lugh leave it to the
  operator. Tests and scripts use the passphrase variable.
- **2026-12-23, --init-state carries the clock ceiling into custody.**
  A state that gains custody (every 0.2.x node) would otherwise lose its
  hybrid clock's ceiling, kept by Dannan in a plain file without custody
  and in the sealed counters with it; its clock could then issue a stamp
  it issued before. Done in mimir-node with Dannan's public calls until
  Dannan says whether its node should do it.
- **2026-12-23, a custody source with no cluster.state is refused**,
  naming cluster.state: a node that keeps nothing has nothing to seal,
  and the node would otherwise fail on a custody missing from its
  throwaway directory. The tests' passphrase variable has no MIMIR_
  prefix, so the settings reader never takes it for a setting.
- **2026-12-23, the differential gate's base is 185** (117, 29, 32, 5,
  2), since AthenaSIP's presence script was pinned (04327f9); 174 before.
- **2026-12-23, the maintainer: a node that keeps state needs key custody.**
  DurableStore seals only under the node-local key (Dagda's one rule), from
  Dannan's key custody. --init-state makes custody; a node with
  cluster.state and none refuses to start; a node without cluster.state
  keeps MemoryStore. Reason: nothing persists unsealed; the upgrading notes
  tell operators to add custody first.
- **2026-12-23, the maintainer: mimir-node adopts Dannan's node settings
  reader** (add_node_settings, config::node_config), renaming cluster.listen
  and cluster.port to Dannan's cluster.listen.address and
  cluster.listen.port; the old names are refused with the new. Reason:
  stack rule 3, no copy of Dannan's reader; it brings custody.
- **2026-12-23, the coordinating session: Mimir 0.3.0 ships on Dagda
  0.10.0**, which follows Dannan 0.16.0's tag and carries DurableStore
  (Dagda 0.9.0 stays on Dannan 0.15.0). Supersedes "0.3.0 ships on Dagda
  0.9.0". The integration against Dagda develop is accepted as an
  experiment.

- **2026-12-23, a batched write is finished at its batch's outcome (the
  maintainer).** The batch is emptied then, so a later try applies nothing;
  waiting for Dannan to let its closures go (at the deadline) held every id
  5 s and capped one hot key near 3,300 writes a second. Other writes still
  wait for their last holder.

- **2026-12-22, 3.3's run is held at the database and counted there
  (Mimir's choice).** A connection holds the key's line while it executes a
  pipelined run, so the run queues as one batch; rounds are counted by the
  database, not the server, because a pipeline may arrive in several reads.
- **2026-12-22, batching's INFO fields are cumulative counters (Mimir's
  choice, a departure from the design's "rounds a second and mean batch
  size").** mimir_batched_changes and mimir_batched_writes: a rate and a
  mean are two readings apart, as with Valkey's totals, and counters lose
  nothing a sampled rate would keep.
- **2026-12-22, the M4 set is node-a, node-b and node-c, controlled over
  their main network** (the old set's third founder left; this machine is
  off the private switch). The cd5d06a baseline is run again on it before any comparison.

- **2026-12-20, hosted message types are registered by name (the
  maintainer, relayed by Dannan and the coordinating session).** In Dannan
  0.16.0 (wire 4) MessageType is 64 bits: the first 8 bytes, big-endian, of
  SHA-256 of "system/message", fixed in the wire spec; a second registration
  of one number on a node is refused. Retained-memory owners widen likewise,
  hashed from the system's name. So Mimir's 600 and 601 become names at its
  repin to 0.16.0. Supersedes the same day's number blocks (D11), which
  would have moved them to 800 and 801. Mimir uses no MemoryOwner number.

- **2026-12-20, 0.3.0 ships on Dagda 0.9.0; large values are 0.4.0's (the
  maintainer, directly; superseded 2026-12-23, above).** 0.3.0 runs on DurableStore with values over the
  measured safe inline size refused, documented as a temporary difference
  from Redis; large values in Dagda follow in 0.4.0. Why: Dagda placed the
  upload lifecycle in the release after 0.9.0, with no number or date, and
  DurableStore and batching need not wait for it. Supersedes the 2026-12-16
  entry below that 0.3.0 waits for large objects; the refusal above 256
  shards stands.

- **2026-12-16, 0.3.0 waits for large objects (the maintainer, directly; superseded 2026-12-20).**
  Asked whether to ship 0.3.0 with its limits documented or wait, with the
  unbuilt Dagda and Dannan work named, they chose to wait. Why: no gap
  against Redis's 512 MiB values. Supersedes "0.3.0 ships with the largest
  value measured as safe" (2026-12-10), and "0.3.0 does not wait for it" and
  the inline-limit refusals in the stage text below. The coordinating session
  says these questions are the maintainer's, and withdraws its 2026-12-13
  ruling on the reference layer. Not a go-ahead to build.

- **2026-12-16, FLUSHALL, FLUSHDB and SWAPDB above 256 shards are refused in
  0.3.0 (the maintainer, directly).** A clear error, documented as a gap;
  Dannan is asked to raise its part count in a later release. Why: the
  default is 256, where it does not arise, and neither a redesign nor a cap
  on `shards` is worth it.

- **2026-12-15, large values live in Dagda (the maintainer, directly).**
  "Your dagda solution is the correct one": immutable pieces in Dagda first,
  then Dannan votes on a small record that refers to them. The maintainer's
  shape: a distributed "/tmp", the pieces owned by a lease of a couple of
  hours, renewed on progress, kept for good by the vote and otherwise
  collected. Discussed with Dannan and Dagda; the result is
  build/designs/large-objects-proposal.md (untracked): a voted lease in
  Dannan decides, a Dagda register entry keeps the pieces. Ruled on it:
  one chosen node deletes, with failover; the lifecycle lives in Dagda, so
  any hosted system can use it; after a whole-cluster stop longer than the
  lease, unfinished uploads get a fresh period; APPEND and SETRANGE write
  only the changed bytes, in the first version. No go-ahead to build, and no
  release is set for it. Why: Dannan
  carries no large data (next entry).

- **2026-12-15, Dannan carries no large data (the maintainer, as relayed by
  Dannan).** "Dannan is primarily a clustering orchestration technology, with
  a useful library for systems built on it. It shouldn't be transferring
  large data, and it certainly shouldn't be storing it." Piece registers are
  dropped; large values in a transaction live in Dagda and Dannan commits
  references. Bounds that stay: new values of one transaction within 256 MiB
  together, 256 parts, one message within 120 MiB by default (in 0.16.0 one
  over it fails at once, naming the bound). Supersedes "transactions of any
  size" in the split below, and in the 2026-12-13 audit entry "values in
  pieces inside Dannan" and "Mimir builds no blob or reference layer".

- **2026-12-22, AppliedWindow waits for the count of drops; forget_finished
  is the interim.** The window's spans refuse a first try issued inside one
  (the 2026-12-10 design chose the count of drops to avoid that). The first
  entry of this date held that out of reach, since Dannan's 5 s clock bound
  (HybridClock::admit) would stop a far-off node's changes. Dannan answered
  the same day that it does not: the agreement admits no stamp for prepare,
  accept or commit, and a node is kept from proposing only by its own
  out_of_bounds(), set from clock probes against clock_offset_bound, late.
  Until then a node with a wrong clock can drop a span, and a first try in
  it is answered unknown. That is a write told unknown that nothing stopped,
  so the ruling below picks the interim. The 2026-12-10 design (count of
  drops, bar) stands; the window is taken with 0.17.0's count, and format v3
  refusing 0.15 nodes is then noted in upgrading. Why: the ruling below.

- **2026-12-15, finished operations on a hot key (the coordinating session).**
  Dannan's AppliedWindow if it works without the count of drops, else
  Mimir's own forget_finished as an interim (Resume here, item 3). Why: it
  avoids writing code that would then be removed. The starvation of a
  widening script until Dannan 0.17.0 is recorded in the docs as a gap
  against Redis parity, not only in the plan.

- **2026-12-15, Dannan's 0.16.0 and 0.17.0 split (the maintainer, as relayed
  by Dannan).** 0.16.0: guards across several slots, transactions of any
  size, forwarded data transact and names(), and all on its develop, the
  slot function included. 0.17.0: widen in place, acceptor-queue grouping,
  512 MiB values and the bounds as settings, digest names (long keys and
  channels), bringing a ready store current, AppliedWindow's count of drops,
  placement with transfer. Why: what nobody is blocked on moves out.
  Supersedes the entries below that put any of these elsewhere or say there
  is no 0.17.0.
  Dannan, the same day: forwarded transactions are in 0.16.0's scope but not
  written; its develop has only names(), answered inside the slot's set, and
  single-name forwarding. Until then a transaction must begin on a node in
  the set of every slot it names, or it is refused, so EXEC, MSET and RENAME
  across slots need it wherever replica sets differ. 2026-12-16: both are now
  on Dannan's develop at 474b4fde, unreleased (the coordinating session).

- **2026-12-15, per-register batching before the guarded EXEC (the
  coordinating session).** Why: one key with 50 clients runs about 10 writes
  a second and then fails CLUSTERDOWN, a liveness fault. Conditions: each
  write keeps its operation id, reply and exactly-once; one that joins a
  round told unknown is told unknown, never done, tested; the queue per
  register is bounded in depth and bytes with a stated refusal, each queued
  write with its own deadline; cross-node competition on a key goes to the
  coordinating session after the numbers; the many-keys rate is profiled and
  reported, not fixed.

- **2026-12-15, the Differential set is counted per failure, not per line**
  (found writing the categories; the coordinating session asked for the
  recount): a refusal whose diff is printed carries its text twice, so the
  old grep counted 165 refusals where there were 151 (0.2.2, 0.2.3 and
  since). Five categories: refusals, refused commands' events, checks of a
  refused write, undeclared script keys, anything else.
- **2026-12-15, every gate log is copied off the Pi it ran on** (the
  coordinating session): 0.2.3's gate log lived only on node-a and went
  down with it. When a run ends its logs go to build/gate-results/ on the
  Mac (or a second Pi), and the report names the path. Until node-a is
  back, 0.2.2's per-block count (238 = 151, 5, 82) is the provisional base,
  compared category by category; 0.2.3's recount follows as a three-way
  comparison, with the reason for any category that differs.
- **2026-12-15, a guard must be seen red against the break it names**, and
  the runner refuses to build when the break fails to apply: the
  strict-read guard ran green twice against a break that had silently not
  applied (its anchor line occurred twice).
- **2026-12-15, a value-less change never settles an unknown write**
  (Dannan's B tests, the coordinating session). Only a strict read or a
  change a majority accepts settles one; Mimir's retry goes through
  Registers::change, which Dannan confirms always accepts at a majority.
  M4's design, section 9, states it with its guard.
- **2026-12-15, an unreleased Dannan is pinned by commit in a tracked file**
  (the coordinating session): MIMIR_DANNAN_COMMIT, so a checkout rebuilds
  what was tested.
- **2026-12-15, ids are retried only by their issuing process** (checked
  for Dannan's reaping): no horizon wait is needed.
- **2026-12-15, the Differential knock-ons (the coordinating session,
  accepting this session's audit).** No count that moves between runs is
  a gate figure: the SPOP case gets its own set. A reply that differs
  only because an earlier refused command changed nothing is isolated
  with its own setup; SetUp resets uncompared and asserts every database
  empty on both servers (the 165 then drop by 35, the same refusal no
  longer counted per case); a read that checks a refused write's result
  stays, marked, and counts apart only if that command really was
  refused earlier in the same run; a refused command's missing events
  count with the refusals.
- **2026-12-15, Dannan's B design reviewed (section 6 of its 0.16.0
  design; passed to Dannan with the coordinating session's endorsement).**
  The per-node done guarantee suffices for M4's release (only the issuing
  node releases, in its next write of the key) and for M3's flush race
  (late landers from any node are swept; an unknown write is resolved by
  the writer's own strict read), given: a strict read counts as the later
  act; the guarantee holds across epochs, tested; the fast path covered
  by a red or excluded in words; the watermark per window's name; old
  epochs' issuers reaped. Answers: watermark yes, Noted::released yes,
  release() refused under v2 yes (Mimir on v3 from 0.3.0), both reds.
  Owed in M4's design, with a test: an operation is registered open
  before it takes its id.
- **2026-12-15, Dannan's A (develop efd28c4f) has one-slot guards only
  (the coordinating session, accepting this session's evidence).** Every
  guard must lie in the changed name's slot; multi-slot guards are
  Dannan's item 6, still to come. So WATCH cases c, d and f stay DISABLED_
  until they land. Order accepted: repin to efd28c4f, the M4 baseline,
  then the same-shard guarded EXEC (red first), reporting how many of the
  165 ruling 35 differences it removes.
- **2026-12-14, this session: a test client's every read has a deadline
  on asio's own clock.** SO_RCVTIMEO does not bound asio's blocking read
  (it polls again without limit), so a reply shorter than expected hung
  the whole suite for hours on a shared build server instead of failing
  one test. server_test's and differential_test's clients now read
  asynchronously with io_context::run_for(5 s) and cancel; no client in
  the tests may block on a socket without such a deadline.
- **2026-12-14, Dannan's slot function landed: develop f741e7bc.**
  `agree::Registers(agreement, space, time, TxnClock clock = {},
  Registers::SlotFn slot = slot_of)`, SlotFn =
  `std::function<Slot(std::span<const uint8_t> name, uint32_t count)>`;
  change, read, forget, apply and transact place names by it; a slot past
  the table refuses ("past the table"); an empty function throws
  invalid_argument; every node's facades for a space use the same function,
  so Mimir's (Valkey slot to shard range) is given from the composition
  root; a forwarded op carries the sender's slot, a member refuses one past
  its table with 400. Dannan gates 2205/2205. Registers::names is next in
  Dannan.
- **2026-12-14, M3 cleanup against late landers (accepted by the
  coordinating session, with each sweep pass bounded: a names() page
  limit per pass and a resume cursor). Dannan asked Q1 (every chosen
  value surfaces, a dead proposer's late accept included) and Q2
  (transact notices carry the id and part count).** Dannan's answers: Q1
  yes, through names() (it pages enough replicas to meet any choosing
  majority; an unsettled name is settled by a strict identity read, which
  commits the orphan), so the sweep needs no marks; an orphan adoption
  sends no notice today, fixed in 0.16.0 (a notice with previous empty);
  a gap in previous proves nothing. Q2 not today; in 0.16.0 after A, B, C
  each part's notice gains the transaction id and the count of names it
  resolves. Notices are at most once: M2 holds parts with a fallback to
  txn_state() on the record or a strict read under a deadline, with a
  test that drops one part's notice; the torn-read test stays DISABLED_
  until those fields land. Under Dannan's accepted A guarantee a write
  guarded on the old dbtable copy can be chosen after the flush, so a
  one-shot sweep leaks. Replaced: no reclaim set; ids monotonic, dead =
  below next_id and unmapped; a dead id's name met anywhere (notice,
  anti-entropy, names(), fill, local view) is never served and queued for
  forget(); a periodic names() sweep at the anti-entropy period, forever,
  jumping live ids' ranges; only a strictly read table condemns; a name
  of an id at or past the cached next_id is held unserved, never
  forgotten. Needs from Dannan (asked to confirm): every chosen value is
  eventually committed with a notice or listed; otherwise its acceptor
  marks. Tests: AWriteLandingAfterTheFlushAndItsFirstSweepIsReclaimed,
  AKeyOfANewerGenerationSeenBeforeItsTableIsKept. Notice order: nothing
  in M3 to M5 relies on it; M2's multi-shard EXEC can be seen torn by a
  plain read elsewhere, closed if transact's notices carry the id and
  part list (asked), test
  AWritingExecOverSeveralShardsIsNeverSeenTornByAPlainRead, DISABLED_.
- **2026-12-15, the read-only EXEC defect (case e), fix approved by the
  coordinating session, after the Registers commit, red first.** Found:
  a read-only EXEC checks watches locally only (database.cpp:2579), so a
  watched key changed on another node and not yet applied here goes
  unseen. Condition: for every watched key, the local write count at the
  read equals the WATCH-time count and equals a majority re-read made
  after the reads; any difference answers nil; a local count behind
  waits for apply within the call's deadline, never answers stale. Red
  tests: AReadOnlyExecSeesAWatchedKeyChangedOnAnotherNode, and a lagging
  replica where WATCH saw a newer count than the local apply. Multi-shard
  e stays on 0.16.0's guards with transact().
- **2026-12-15, Dannan: registers have no TTL; changed_at floors after a
  forget.** Key expiry stays Mimir's, in its record (a change stamps
  changed_at, so a guard sees it). An expiry passing with no write moves
  no changed_at: at EXEC, a watched key whose record shows an expiry
  passed since WATCH counts as changed (Valkey aborts). WATCH guards with
  the changed_at it read, absent names reading the slot's floor, never a
  constant 0. Tests: cases c to f DISABLED_ in cluster_space_test.cpp,
  plus one for a watched name forgotten between WATCH and EXEC (to write).
- **2026-12-15, Dannan 0.16.0 carries widen-in-place, acceptor-queue
  grouping and guards across several slots; there is no 0.17.0 (the
  maintainer's ruling, through the coordinating session).** Mimir's
  answer: multi-slot guards are not needed for WATCH's correctness (the
  first-slot rule holds) but are for capability: a locked read part
  rewrites the watched value and holds back other writers, where Redis
  lets them through and aborts the EXEC, and many watched keys meet the
  record bound. Mimir will use them, asking for guards in any number of
  slots checked at the commit point, guard-only transactions, the intent
  condition, no rewrite of guarded names, and a guard bound far above
  the record bound. M4's numbers are not measured: the per-key cap today
  is Mimir's own window (8.5/s, read from the code); a MemoryStore
  baseline of rounds a second per node runs after the Registers move,
  and the durable figure waits on Dagda 0.9.0.
- **2026-12-14, guards in one slot per transaction (Dannan 0.16.0's
  form).** Mimir's answer to the coordinating session: no case needs
  guards in several slots for correctness. The dbtable copies change only
  together (flush and swap are one transact of every copy), so a
  transaction guards only its first part's copy, provided a guarded name
  held by another transaction's intent counts as changed at the commit
  point (asked of Dannan). Watched keys and script reads in other shards
  become locked read parts. The cost, read-heavy transactions across
  shards meeting the record bound, is a gap recorded against
  "transactions of any size"; test
  AScriptReadingManyKeysAcrossShardsAndWritingOneCommits, DISABLED_.
  Accepted by the coordinating session: the intent condition goes to
  Dannan as part of the guarded change with a forcing test; M2's refresh
  states the split (first-slot reads guarded, other slots locked read
  parts) and carries the gap and its test beside the one-shard version,
  saying what the test fails with against today's record bound. The
  guarded change may change shape (held on a design point): build against
  its API, not its internals.
- **2026-12-14, Dannan's Registers::names landed: develop 55d5d18c.**
  `names(slot, after, limit, deadline, executor, done)` answers a
  NamesPage {listed, names (byte order), more, last (the next cursor),
  answered, why, serving}: committed names with a value only, never a
  transaction record; only a node in the slot's set answers, one outside
  refused with serving (route to the set; forwarding is Dannan 0.17.0).
  Unblocks strict whole-keyspace reads: lift the strict refusal on it,
  AStrictDbsize... enabled and green. Pin 55d5d18c or later on the move
  to Registers. Next from Dannan, after its retiring-race fix: the
  guarded change, AppliedWindow, the fn lifetime rule.
- **2026-12-14, the coordinating session on M2, M3, M4.** All three:
  refresh file:line against wt-durable 948afd0 and Dannan develop, and
  re-express on agree::Registers. M2 accepted with conditions: a key only
  read is still rewritten into the transaction record (Dannan
  agreement.h:627-629), so read-large-write-small and the TRYAGAIN rounds
  bound (3.7) are gaps recorded with their Dannan versions; the script
  runs on Mimir's executor against the parts' values, fn only compares
  them byte for byte and emits the precomputed writes, declining on any
  difference (no Lua under Dannan's mutex); BUSY a flag checked before
  the lock, kill readable without it; FLUSHDB, SWAPDB, MOVE, SELECT in a
  script or EXEC add M3's dbtable to the footprint, names carry physical
  ids; the rounds test changes the named key (a pointer), not a read
  value; Q2 by agreement, Q3 a recorded gap, Q4 UNKILLABLE as Valkey, Q6
  ask now with the read condition merged with M3's guard (one unlocked
  "unchanged" condition checked in the same round). M3: rework 2.2 (the
  parallel strict table read is unsound under a flush: use Dannan
  0.16.0's guarded change; test AWriteRacingAFlushIsAppliedOnce red
  first); per-shard dbtable copies from the start, saying how the slot
  function places dbtable/<shard>; plain reads after a flush lag as ruling
  32 allows; physical ids 4 bytes, never 0xFF 0x00 first, never
  system_db; MIGRATE KEYS over 4096 names in a shard names Dannan's bound
  as a gap; the MIGRATE bug (database.cpp:2765, OK before the removals
  decide) gets a red test now; SWAPDB refused as a gap only if Dannan
  cannot give the guard. M4 accepted with conditions: adopt Dannan's
  AppliedWindow (operations.h:44-156) with 5(a) asked for 0.16.0, a
  register.cpp change only as a recorded interim; a queued command keeps
  its arrival deadline and is answered, never proposed, once past it; a
  command over 1 MiB goes alone; 3.4's bound derived from the node count;
  count M3's per-write table read in section 7; Q2 through Dannan's
  encoding, Q3 fixed constants, Q5 a recorded gap, Q6 after measuring.
  Owed to the coordinating session: the three designs refreshed, and the
  combined Dannan asks (M2 widen-in-place, read condition with M3's
  guard, fn lifetime, M4 5(a), 5(c), 5(d) with its Dagda half).
- **2026-12-14, the coordinating session: M5 accepted as written; build
  it now.** Its open questions: (1) the overlay inside a writing EXEC;
  (2) a catching-up or unsure node answers the four from peers, LOADING
  only when no replica can, failing with the shard named; (3) a strict
  connection's KEYS, SCAN, DBSIZE and RANDOMKEY are refused until
  Dannan's `Registers::names` (0.16.0), not served plain: a strict
  connection asked for a majority and plain would break that quietly,
  and Valkey has no strict mode, so no Redis capability is refused;
  recorded as waiting on Dannan; (4) `cluster.anti_entropy` 30 s by
  default, a setting with a refused range; (5) onto Dannan's notices in
  the 0.15.0 move step, before transact(), deleting Mimir's notice and
  its 64 KiB rule (rule 3). Conditions: `keyspace_page`'s 1024 keys and
  4 MiB are page sizes only, never a cap on KEYS, SCAN COUNT or DBSIZE
  (a test: KEYS over more than 1024 keys of a remote shard); per-slot
  counts (64 KiB per database in use) accepted; the Valkey 8
  differential gate is part of 0.3.0's gate.
- **2026-12-14, this session: tests that wait on transact() are committed
  DISABLED_.** A test of the addendum written and seen red before the code
  it needs can land would break every gate if committed live; it is
  committed with GoogleTest's DISABLED_ prefix, listed in Resume here, and
  enabled in the commit that makes it pass. Never deleted, and still
  counted (GoogleTest reports the disabled count).
- **2026-12-14, the coordinating session: transactions go through
  agree::Registers, at Dannan 0.16.0.** EXEC and multi-key EVAL take
  `Registers::transact()` with a caller's slot function (Dannan 0.16.0,
  Mimir's ask of 2026-12-08), and Mimir's change and read move onto
  Registers with them, following slot moves rather than the genesis set.
  Why: on the raw Agreement a locked name comes back as an intent, and
  handling it (decline, finish or wait, kept value to reads) is
  Registers' code (registers.cpp:182-369); a copy in Mimir is the
  duplication rule 3 forbids. No 0.15.x for it (a new argument is new
  functionality); Dannan lands it early on its develop, and Mimir builds
  against that commit while developing, pinning the 0.16.0 tag at
  release. Now: every test of the addendum's sections 2, 3, 5 and 7, each
  seen red; section 7's refusal and section 6's intent checks (recovery,
  notices, view: a key holding an intent is read strictly, never counted
  as damaged) land now. The hosted site keeps single-key batches until
  then.

- **2026-12-14, the maintainer, on git identity.** Commits carry the maintainer's public address, author, committer and tagger ("Yes but the
  addresses - do it"). All history and the released tags were rewritten
  to it and force-pushed with leases; the repo's user.email is set to it.

- **2026-12-14, the coordinating session, on the kept-aside bytes.** A
  damaged record's bytes are shown by `MIMIR DAMAGED`, ACL `@admin
  @dangerous`, not DEBUG (refused, as Valkey's default). The 16-record
  and 1 MiB bounds are protective bounds Redis lacks, so under the
  capability principle they are CONFIG settings
  (`mimir-damaged-records-kept`, `mimir-damaged-record-bytes`) with those
  defaults, and the excess is counted and logged.

- **2026-12-13, the maintainer through the coordinating session, on M15's
  gate.** redis-py's RedisCluster (Debian's python3-redis) is allowed in the
  M15 gate as an external client: GoogleTest runs it as a subprocess, as it
  runs valkey-cli, with only a short driver script in the tree and no
  Python test code. An exception to "No Python tests" for this use only;
  CLAUDE.md is unchanged. Also ruled the same day: COMMAND DOCS serves the
  full argument structure with summaries in Mimir's own words (1g). Reason:
  a real cluster client proves more than a client written for the test.
- **2026-12-13, the maintainer, on M2 and M5 (asked from this session).**
  (1) Ruling 36 is rescinded: a script may touch and write keys it did not
  declare, as on standalone Valkey 8, by footprint closure inside
  transact() (build/designs/m2-script-keys.md). The two tests that pin the
  refusal are rewritten to the new expectation, not deleted. (2) Inside a
  writing EXEC, KEYS, SCAN, DBSIZE and RANDOMKEY answer from the
  cluster-wide view overlaid with the transaction's own effects
  (m5-keyspace-view.md 2.10), replacing the addendum's refusal. Reason: the
  capability rule; both are Redis's behaviour. The coordinating session is
  still to accept the four designs; the Dannan asks go through it.
- **2026-12-13, the maintainer, on 0.3.0.** (1) The move is a stop-all
  window. Freeze the site's writes, take a fresh export, and prove it valid
  in a scratch instance (digest, key count, TTLs). Stop all three, start
  0.3.0, restore, and compare. Abort: 0.2.1 again from the same export
  (0.2.3 dropped).
  Why: Dannan 0.15+ speaks wire v3 only and refuses 0.14's v2, so there is
  no rolling path. (2) Lower the store's value cap, not raise MemoryMax
  (1G stays). The store's `max_value_bytes` follows Mimir's measured inline
  limit, at most 64 MiB, in place of 256 MiB. Why: the 1 GiB cap. (3) The
  exports are kept past 2026-12-18, until 0.3.0 is live and its digest
  matches.

- **2026-12-13, the maintainer (overruling the coordinator's "repin once
  onto 0.16"): release on Dannan 0.15.0 now; wait for 0.16 only for a
  0.16-only need.** 0.3.0 releases on Dagda 0.9.0 and Dannan 0.15.0. Its
  only 0.16 items are test fixtures (SteppedTime waits, SimNetwork::hold),
  which move to the release after it.
- **Version steps wait for the coordinating session's yes (the maintainer,
  2026-12-13, through it: "less version churn").** No tag, version bump,
  release, package build or staging, or announcement without asking it first
  and having a fresh yes, even for versions already planned or approved.
  Feature branches, develop, gates and test runs go on as usual. When a
  version seems due, say what it carries and why it cannot fold into a later
  one. 0.2.4 is not a release. 0.2.3 is dropped (the next entry).

- **0.3.0's scope (the coordinating session, 2026-12-13, on the
  maintainer's release rule).** In: durable storage proven by stopping a
  whole cluster; catch-up reads; 0.2.2's fixes; post-quantum client TLS,
  node links and MIGRATE's TLS (with MigrateClient's timer mend, P0); the
  value limit refused at once; the restore tool; INFO store figures; the
  clock-sync unit; the blocking-timeout fix, the README note, one Dannan for
  both architectures in `tools/ci.sh package`, the `-fsigned-char` lane;
  the MIGRATE false-OK and writing-EXEC reads, tests first, as the one
  batched patch for 0.2.1 in the wild; the IoC check, clock_in_bounds,
  Agreement::recover, the open-time measurement and the memory sum. Docs
  only: the per-key and commit-notice limits. Out: the six orders, the seeds
  loop and wait_until (first release after Dannan 0.16.0); large values; the retired-settings
  refusal and checkpoint INFO fields. Why: 0.3.0 is worth the release on
  durable storage; everything else in it is needed by something in it, or
  is a fix for software in use.
- **Store repair on Dannan 0.15.0 (Dannan, 2026-12-13, copied to the
  coordinating session).** Agreement never decodes a value: whatever the
  store loads is the acceptor state, and a damaged one carrying the highest
  ballot is carried forward. Answering a default or lower state instead can
  let two values commit. Per-slot abstention is not offered: ready() is
  store-wide, so repair is ready() false, catch_up() of the damaged names
  (which installs over any held state, safe only because this node did not
  vote), then ready() true by the store itself. The node abstains everywhere
  meanwhile, so each slot needs a majority of its other replicas. A
  per-slot ready(Slot) is an ask to the coordinating session, with a
  measured cost, only if whole-node abstention proves too dear. Ruled (the
  coordinating session, 2026-12-13): repair abstains store-wide under the
  bound `store_repair_wait`; never the damaged value, never an empty state;
  the start, end and duration logged, and each repair counted in INFO,
  because meanwhile the cluster has 2 of 3 voters and no tolerance for a
  second failure. ready(Slot) is not asked: repairs are rare and short.
  How it is read (Mimir, 2026-12-13): the bound decides when the failure is
  reported, not when abstention ends. A repair not finished in
  store_repair_wait is said in the log and INFO and retried each
  store_repair_wait. The node goes on abstaining until the repair finishes,
  because voting earlier would let its acceptor offer the damaged state
  ("never the damaged value"). Meanwhile it still serves clients through a
  majority of the others. The repair runs inside recover(), before
  caught_up(), so no store wrapper is needed until a fill at a ready start.
- **Mimir is always as capable as Redis (the maintainer, through the
  coordinating session, 2026-12-13):** "We don't limit functionality to make
  things easier for ourselves or because of some arbitary underlying limit.
  Mimir is a Redis compatible server, so it must ALWAYS be as capable as
  Redis." A cap imposed by what lies underneath is a defect. Mimir's limits
  are Redis's: proto-max-bulk-len (512 MB) per value, client-query-buffer-
  limit, maxmemory, each configurable with Redis's default. The per-EXEC
  and EVAL byte cap is a defect; large transactions are a requirement on
  Dannan (the coordinating session tells Dannan), Mimir's side in 0.3.0;
  whether 0.3.0 waits for Dannan is the coordinating session's call. An
  audit of every such cap, with its cause and the layer that fixes it, goes
  to the coordinating session before any fix (running), with every command
  of Valkey 8's table Mimir lacks. SCAN and its kin exist (checked on
  live-a, 0.2.1), against the hosted site's audit. Then (the coordinating
  session, 2026-12-13): Dannan 0.16.0 carries all of it: values in pieces
  inside Dannan, transactions of any size, long keys, fanout topic length,
  interest bound and payloads; Registers and transact() keep their
  signatures. So Mimir builds no blob or reference layer and has no
  4096-name refusal or byte cap of its own. Until Mimir runs on that Dannan
  the remaining limits are Dannan's, named so in the addendum and the
  errors as defects with a fix scheduled; the parts of 0.3.0 that need them
  wait for it. Whether 0.3.0 waits is the coordinating session's and the
  maintainer's call. Mimir's own defect: Fanout drops publish()'s refusal,
  and Dannan's throw escaped SUBSCRIBE; fixed, 199415e. The maintainer
  approved the principle's section in CLAUDE.md (2026-12-13, done). The
  audit went to the coordinating session; its ruling on M1-M14 is awaited.
  Supersedes the transaction size entry below.
- **All fourteen audit gaps are in 0.3.0, designs first (the maintainer,
  through the coordinating session, 2026-12-13).** Rulings 33 and 21 move
  to Redis's behaviour: KEYS, SCAN, DBSIZE and RANDOMKEY are cluster-wide,
  a SCAN cursor valid on any node; `databases` defaults to 16. Four designs
  go to the coordinating session before code: M2 (undeclared script keys,
  keyless script writes), M3 (cluster-wide FLUSHALL, FLUSHDB, SWAPDB, MOVE,
  COPY, MIGRATE), M4 (the per-key write rate; say what Dannan must give, if
  anything), M5 (the cluster-wide keyspace view). M1 goes with the
  transaction step; M6 to M14 join the order. Red first throughout. The
  command table is checked against Valkey's commands.json, not memory. The
  move to Dannan 0.15.0 carries on meanwhile. The maintainer's hard rule:
  "You never sign in by pasting a token in a webpage - this is a hard rule
  everywhere for everything"; anything of Mimir's that does it is reported. Reported: Mimir's code
  has none; its planned Tir Admin plugin defaulted to the console's
  pasted-token sign-in. The coordinating session corrected the shared shape
  (2026-12-13): people sign in to the console through Lugh only; Dannan's
  node-configured tokens are for programs, never typed into a page; a
  service not yet on Lugh is a link to its own standalone page. Mimir's
  plugin takes Lugh, or its own standalone sign-in until then.
- **Transaction size (the hosted site, on the maintainer's decision, and the
  coordinating session, 2026-12-13).** The site asked for Redis's bound on
  one EXEC or EVAL, not the 8 to 64 MiB cap. The 65,536-key cap is dropped
  in 0.3.0. The 256-shard cap never binds at the default 256 shards. The
  byte cap is Dannan's (transact() carries every value in one record);
  Dannan is asked whether staged records installed by digest work on
  0.15.0 or are 0.16.0 protocol. If 0.16, the lift is held, and the site
  fits under the cap or brings its per-article fallback to the coordinating
  session. Mimir writes no commit layer of its own. Dannan answered: in
  Dannan it is 0.16.0 protocol (about a week; collection racing a finisher
  is the risk). On 0.15.0 the same comes from references in Mimir's value
  format: large values written first under their digest, the transaction
  switching keys to references, a sweep of unreferenced blobs. Superseded: Dannan
  0.16.0 does it inside Dannan (entry above). The site's import is about
  100 KB (its estimate).
- **Everything planned is 0.3.0 unless descoped (the maintainer, through
  the coordinating session, 2026-12-13).** "for Mimir, ALL new
  functionality planned until the end of time is 0.3.0. We MIGHT descope
  and leave more for 0.4.0, but we only plan one minor version ahead."
  Leaving anything out is a descope proposed to the coordinating session
  with its reason, which takes it to the maintainer. An earlier relay
  ("unnumbered backlog") had the rule backwards and is withdrawn.
- **Atomic multi-key writes go in 0.3.0 (the maintainer, asked directly,
  through the coordinating session, 2026-12-13), overriding "out".** Why:
  the hosted site needs them for every multi-key batch (articles with slugs
  and index sets, sessions and users, the bundle import, the write lease's
  owner check in the same step); its stopgap `redis.transactions: false`
  goes once 0.3.0 is live. The stop-all window is unchanged; CHANGELOG and
  README say what 0.3.0 adds.

- **0.2.3 is dropped, and releases need a reason (the maintainer,
  2026-12-13, through the coordinating session).** "Drop is completely."
  Its tag came off both servers; no tag replaces it. "In general, there
  should only ever be a release if we have new functionality or something
  needs it", amended: "Or, if there's software in the wild and it's a bug
  fix - but not 10 patch versions for ten bugs - one patch version for 10
  bugs." Each 0.2.3 and 0.2.4 item goes into 0.3.0 only if something in
  0.3.0 needs it; "Mimir 0.3.0 needs to be worth the release": cut once,
  complete. Why: no pointless releases.

- **Tir Admin plugin (the maintainer, 2026-12-13)**: it comes after 0.3.0,
  because persistent storage for the hosted site is ASAP (superseded
  2026-12-23: it ships in 0.3.0; the rest of this entry stands). Its HTTP comes
  from Dannan's HTTP server, under the stack's no-duplication rule. The
  admin API's auth is a port: Dannan's minimal token adapter by default,
  Lugh's in the optional Lugh plugin, so the core stays Lugh-free (refined
  by the maintainer's shared-shape rulings relayed 2026-12-13: auth is
  always plugin-based, Lugh is just a plugin; Dannan 0.16.0's kit). The JS toolchain (npm, Vite, React, tir-admin-ui at
  a tag) is accepted as a dependency, for `admin/` only; CLAUDE.md's
  dependency list is updated when the work starts. The coordinating session
  would have placed it beside or after 0.2.4; the maintainer's later slot
  stands.

- **The six network orders wait for Dannan 0.16.0 (the coordinating session,
  2026-12-13; 0.2.3 since dropped):** 0.2.3 was to ship with the orders the existing beds can force (1,
  4, 10's first half, 11, 12, 14). Orders 2, 3, 5, 6, 7 and 8 need an accept's
  answers, or a prepare, held while other messages pass. Dannan's `SimNetwork`
  can only block whole links. Dannan adds hold and release by message type in
  0.16.0, first in that release. Reason: each of the six rules already has a
  test that goes red without it, and the live nodes need the catch-up fix.
  The six and the seeds loop's removal come in the first release after 0.3.0.
- **How 0.2.3 answers reads while a node catches up (2026-12-11):**
  - A read naming keys, `SORT` without `STORE` and the read-only script
    commands that declare keys included, goes through `read_strictly`.
  - Where it cannot, the answer is an error starting `LOADING`: the commands
    that read the whole view, `SORT` with a `BY` or `GET` pattern (the keys it
    reads are not known before the list is), an EXEC that reads and does not
    write, and a command inside a script that reads a key the script did not
    declare. Why refuse a reading EXEC whole: confirming its keys across
    databases is a second path for a state that lasts about a minute.
  - The check inside scripts is in `run_locked`, the one place every script's
    command passes, and only when not running by agreement.
  - A strict blocking read that finds nothing is parked on its keys under the
    lock that installed what the majority holds, so no write falls between;
    its timeout is read from its arguments before the read is sent.
    A timeout that fires while the majority is asked waits for its answer, as a
    blocking pop's does for its attempt.
  - `SORT` without `STORE` is confirmed on a `CLIENT STRICT` connection too: it
    reads, and ruling 37 covers every read that names its keys. `MEMORY USAGE`
    is refused, not confirmed: its key is not one the command table gives.
- **A keyspace event is never doubled but can be missing, and the README will
  say so in 0.2.3 (2026-12-11).** Why: only the node that took a write
  announces it, once it knows it committed; if it stops first or never learns,
  the write stands unannounced. Read in the code, not run. The gap is not
  closed in 0.2.3: nothing in the stack reads the events (the coordinating
  session). `LLMS.yaml` says the same, and that an event reaches subscribers on
  every node.
- **From 0.2.3 both architectures' packages are built against the same Dannan,
  and the package step fails when they differ (the coordinating session,
  2026-12-11).** Why: 0.2.2's amd64 package asks for libdannan0.14 >= 0.14.2
  and its arm64 one for >= 0.14.1. Both install, so 0.2.2 is not rebuilt, but
  on an amd64 node it brings Dannan 0.14.2 with it.
- **Each named order takes out Mimir's own rule, never Dannan's (the
  coordinating session, 2026-12-11).** Why: otherwise the test proves Dannan's
  code a second time. An order that is red on the code as it is goes to the
  coordinating session before any mend.
- **Release packages are built from the tag, never taken from the gate
  (2026-12-11).** Why: their version comes from `git describe`, so the gate's
  were named 0.2.1+git10.g124c8d1. An earlier decision to reuse them was wrong.
- **No shard moves without Dannan's mend, 0.14.3 or 0.15.0 (the coordinating
  session, 2026-12-11).** Why: a move on a node with signed `char` loses keys
  holding a byte of 0x80 or more. It binds the work on members joining or
  retiring.
- **Each gate from 0.2.3 has one run built with `-fsigned-char` (the
  coordinating session, 2026-12-11),** on a build server. Why: arm64 Linux has
  an unsigned `char`, so no gate so far could show such a fault.
- **No repetition in tests (the maintainer, 2026-12-11, verbatim):** "Remind
  all agents that bullshit brute force 1000 run testing is poor engineering
  and will not be tolerated." A test runs once; a fault is found by reading
  and shown by a test that forces it. Ours that repeat: the two `ClusterSim`
  linearizability tests loop over five seeds (`cluster_sim_test.cpp:318` and
  325) and take more from `MIMIR_SIM_SEEDS`. One seed is not the mend
  (the coordinating session): it is still a random order. Each order the seeds
  were meant to meet (an answer lost and the write tried again, a node that
  stops between accept and answer, two writers on one key, a read beside a
  write, a partition that heals) gets its own test that forces it, red once
  with its rule taken out; only what is Mimir's own, since Dannan does the
  protocol's. The list is
  `TODO/2026-12-11-named-orders.md`, reviewed and accepted. The seeded
  tests stay until the named ones cover them; then their names hold the named
  cases and the variable goes. Fuzzing once per release stays.
- **At the repin to Dannan 0.15.0, `nodes().clock_in_bounds()` takes the place
  of `hlc().issuing()` (2026-12-11),** not in 0.2.2. Why: in 0.14.x the two
  answer the same, and a change would have made the finished steps stale.
- **Installing 0.2.1 (the maintainer, 2026-12-11, through the question
  tool):** now, with the site stopped on each node, not after 0.2.3; the
  exports all deleted 7 days after the last node is done. Why now: 0.2.0's
  fault can lose the only copy.
- **live-b's package was installed from a checked copy (2026-12-11).** Why:
  its router did not resolve the repository's name, and the node's network
  settings are not Mimir's to change (mended the same day, at the
  maintainer's word: apt works there now). The file is the one apt verified on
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
  placement by transfer lands (in Dannan 0.15.0 as Admission); until then a cluster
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
  number tile with a sparkline and the monospace editor: Mimir asks for them
  in tir-admin-ui when the plugin's design note is written.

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
  `decided` for a merging write, asked when it starts); 5 struck (DurableStore
  supersedes it); 6, eviction, then the Lugh plugin.
- The dashboard: now the Tir Admin plugin (see the plugin split above).
- AthenaSIP's redis:// driver: `lease` and `counter_add` run today; the
  call index and the presence scripts wait on the atomic commit
  (`Differential.AthenaSipScripts`). Re-pin, with the next build of
  feature/durable-store: AthenaSIP (01dea4c, 2026-12-23) replaced
  presence_put and presence_delete with one compare-and-set, presence_change
  (SHA1 3064af74483b92d5325cb75bd9d0b0d80d1cf7c1, 301 bytes, every key in
  KEYS, 1 to 5 of them; its docs/redis-scripts.md). Add it with its cases
  (a put, a move between indexes, a stale expected value returning what is
  held, a delete); the two old bodies stay as coverage (a test is never
  deleted), described as AthenaSIP's former scripts.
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
  wait --any` in the background, never polling. No preferred server. The
  build servers are node-a, node-b (down since 2026-12-18) and node-c; the
  server that was the M4 baseline's third founder left on 2026-12-20, for
  good, and is never used.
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
