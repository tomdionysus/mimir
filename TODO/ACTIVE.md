# Mimir - Active Work

Last updated: 2026-12-13. `COMPLETED.md` is the record, with gate counts. The
design is `TODO/2026-11-15-mimir-design.md`: the maintainer's rulings (1 to
45), the two classes of command, agreement in Dannan, durability, and the
order of the stages. The audits of 2026-12-07 (crypto, IoC, linking, and the
plan against its dependencies) are `TODO/2026-12-07-audits.md`.

## Resume here

- **The live nodes, read 2026-12-13 09:38Z (reads only, the hold lifted):**
  all three run 0.2.1 and hold the same 133 keys (a digest of each key's
  name, type, value and TTL, `build/export/digest_store.py`, copied to a
  temporary directory on each node, run and removed). live-b and live-c
  rebooted 2026-12-12 at 17:20Z and 17:23Z and caught up from live-a within a
  minute each. The maintainer says the fault is the memory-only risk, not a
  symptom (2026-12-13). The cluster is a star: live-b and live-c each connect
  only to live-a. Since 2026-12-12 the nodes reboot for updates at 03:00,
  03:30 and 04:00 Europe/London: while live-a reboots there is no majority,
  so writes fail; if live-a stays down, the next two reboots lose the store.
  The maintainer (2026-12-13, through the coordinating session): keep the
  automatic reboots as they are, no guard; the risk stands until 0.3.0. What
  a full mesh needs was sent to the coordinating session, which puts it to the
  maintainer, who said yes (2026-12-13): they set the two forwards (TCP
  16379 at live-b's and live-c's routers, limited to peer addresses where the
  router allows); Mimir does the rest by the staged route. First to the
  coordinating session: each node's config change, the order, the way back,
  and Dannan's answer on whether a node redials a peer whose advertised
  address changed without its own restart. Then, once the forwards are
  confirmed: test each from the peers with a temporary listener; change and
  restart one node at a time, never 02:45-04:30 London and never with apt or
  dpkg running; before the next, that node caught up, DBSIZE and digests equal
  on all three, and links to both others (`ss`, inbound_capable=true). Done
  when every pair is linked and the digests are equal.
  route. tomcully.com's session: the site waits for 0.2.3 to close the
  catch-up window, no `CLIENT STRICT ON` (the maintainer's decision); its lock
  (`SET NX PX`, released by a script) holds across nodes.
- **The named orders for 0.2.3** (`TODO/2026-12-11-named-orders.md`):
  - The six forced already: each red with its rule out (node-c, 2026-12-13
    09:44-09:47Z).
  - Orders 1, 4, 10 (first half), 11 and 12 are written in
    `command_applied_once_test.cpp` (worktree `build/wt-0.2.3`, uncommitted),
    on its `Two` bed. Each is green on the code as it is and red with its rule
    out (2026-12-13, about 09:55Z). The variants are in `build/mutants/1`
    (no record lookup), `7` (a deleted key's record cleared) and `8` (the
    expiry on the live clock). The coordinating session accepted the results.
  - Order 14 (`AWriteTriedAgainRaisesOneEvent`): the told-flag case, kept by
    the coordinating session's condition, asserts :5 with one event. The real
    unknown case (taken, then forgotten after b's write 121 s on, stepped)
    raises nothing on a, and b raises its own `incrby` (Valkey's event for
    INCR). Its EVAL form loads the body first: EVAL shares its body by a
    SCRIPT LOAD of its own after the write, which otherwise changes the store
    after the snapshot. Green as it is and red with variant 9 (node-c,
    2026-12-13 10:03Z). All six orders are committed as 08fab36 on
    `feature/catch-up-reads`. The coordinating session accepted order 14 and
    asked for one more assertion: in the EVAL case the script cache holds the
    body exactly once after the retry.
  - The assertion is done: green once on node-c, committed as 718eda1. The
    input-handling read and the need_whole reading went to the coordinating
    session, which accepted both (held accepts included).
  - **In progress, the park() mend (the coordinating session, 2026-12-13: in
    0.2.3, before the gate).** `server.cpp` park() casts a double count of
    seconds to steady_clock nanoseconds. block_timeout allows up to
    LLONG_MAX/1000 s, so the cast overflows (undefined; it saturates on
    aarch64). The mend:
    1. Server takes `const dannan::contract::TimeSource&`. The root passes
       `steady_time_source()`, as it passes `system_wall_clock()`.
    2. park() waits with Dannan's `TimeWait`, not a raw asio timer.
    3. Before any cast, the double is checked against the largest whole-second
       count the clock can still reach from now(). At or above it means no
       timeout. No arbitrary cut: a 400-day BLPOP waits 400 days. The parse
       bounds stay as Valkey's.
    4. `LocalAgreements` gets a `votes` switch.
    5. server_test, on a `SteppedTime`: park for LLONG_MAX/1000 s, step a year,
       still parked (a push wakes it with the element). Repeat at the boundary
       count. Do the same for XREADGROUP BLOCK, and XREAD BLOCK on a node that
       is catching up. Also 400 days stepped 399 (parked) and 401 (answered
       null).
    6. Red run: that test built with `-fsanitize=float-cast-overflow`, the
       clamp taken out (a variant). Then green with it, once each.
    Written, uncommitted in `build/wt-0.2.3`: `timeout_at(now, seconds)` in
    server.h (zero or less, or at or past the clock's whole-second reach
    from now, is no timeout), park() on TimeWait, the root on
    `steady_time_source()`, the 0.05 s test stepped, and the two new tests
    `ATimeoutPastWhatTheClockCanCountNeverRunsOut` and
    `ALongTimeoutRunsItsFullLength`. Each covers BLPOP, XREADGROUP, and
    XREAD on a node that is catching up. Red (UBSan: "9.22337e+24 is outside the range of representable
    values of type 'long int'", variant 10) and green (Server.* 18/18,
    mimir-node built) on node-c, 2026-12-13 10:15-10:25Z; committed on
    `feature/catch-up-reads`. The runs were (`build/orders-out6.sh`: UBSan float-cast-overflow, a
    build of its own in /t/build-ci/ubsan, variant 10 = the reach check out,
    log /root/mimir-work/park1.log, claim park1). Then: commit on
    `feature/catch-up-reads`; report to the coordinating session, naming
    MigrateClient's own raw steady_timer (server.cpp, a pre-existing IoC
    breach, not mended here); the gate once with the -fsigned-char run.
    The parked wait is a condition, not a poll: `TellingTime` in
    server_test wraps the SteppedTime and signals on reads and watches (the
    coordinating session asks Dannan for a watcher-added signal in
    SteppedTime 0.16.0, after which it can go).
- **0.2.3 released on GitHub (2026-12-13):** the gate passed once, every
  step (COMPLETED.md); squashed onto develop as 51df872, main fast-forwarded,
  annotated tag 0.2.3, all pushed to origin (not the forge: its hold). Then
  5e18bc2 on develop: `deb.yml` takes a `dannan` input, installs exactly it,
  and fails if the package's Depends asks for another; docs/packaging.md says
  so. Packages, both against Dannan 0.14.2 (what the live nodes run):
  arm64 on node-b (claim `pkg`, `build/pkg-0.2.3-arm64.sh`, log and debs in
  `/root/mimir-work/pkg-0.2.3/`, `done` when finished); amd64 GitHub run
  49116847610 (the maintainer approved this one run). arm64's first build passed
  (490 passed, 34 skipped, Depends right) but lost its debs: node-b's docker
  remaps users and `out` was not opened (`chmod a+rwX`); the wrapper now
  opens it and the build runs once more. amd64's run has finished. Next: check both
  sha256s and Depends, stage all four unsigned in
  `../tomcully-apt/incoming/mimir/0.2.3/`, record in COMPLETED.md, and send
  the coordinating session the sha256s, the package-build test counts and
  the input-handling read (park()'s timeout, the catching-up reads; the
  cluster record's decoder is unchanged since 0.2.2, `mimir/cluster/`
  untouched, and was fuzzed again). For 0.2.4: move the one-Dannan check
  into `tools/ci.sh package` so the arm64 side needs no wrapper.
- **Post-quantum direction (the maintainer, 2026-12-13, through the
  coordinating session):** everything with both ends ours goes
  post-quantum-only in the next minor release (X25519MLKEM768 or ML-KEM,
  ML-DSA, through Dannan's ports), certificates we run go to ML-DSA, each
  fallback a named Relaxation (WARN on use, a setting that refuses it, a
  retirement step). The inventory was accepted for 0.3.0 as written
  (2026-12-13): every relaxation refused by default, retired in 0.4.0;
  MigrateClient's raw timer mended in the same change, with its fake in a
  test; the registrar's TLS client is the claim board's work, in the
  coordinating session's plan; mimir.service stays reserved to it.
- **0.3.0's design, may start; builds wait.** It depends on (1) Dannan
  0.15.0 being served from apt (signed, not yet copied; build nothing
  against it until the coordinating session says so) and (2) Dagda's
  DurableStore release (v2, after 0.8.6), which persistence needs. Dannan's
  answer on the client TLS port: 0.15.0's listener does all of it, and Mimir
  sets nothing on the OpenSSL context. `TlsPolicy::tuning.groups` has no default:
  Mimir's root passes the Suite's `crypto::TlsAlgorithms` groups
  ("X25519MLKEM768") and signature_algorithms explicitly (empty fails the
  build); any classical group
  needs `tuning.classical.groups`, a `crypto::Relaxation`, which Mimir names
  "mimir.resp.classical_groups". Left unset it is refused, and Dannan WARNs on
  each classical handshake itself, so Mimir writes no second WARN.
  The Suite's signature algorithms are "mldsa65". The certificate is an ML-DSA-65
  leaf through `CertificatePaths`, made with openssl 3.5 until 0.16.0's
  dannan-ca issues listener certificates. `Stream::group()` gives the
  negotiated group for INFO.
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
  after 0.3.0, as 0.4.0; one shape shared by every Tir project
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
- **For 0.2.4, the unit waits for clock sync** (Dagda, through the
  coordinating session, 2026-12-13): the packaged unit gets
  `Wants=time-sync.target` and `After=time-sync.target` (Wants, not
  Requires: if sync never comes the node still starts, and its clock-offset
  refusal guards it). The package enables no wait service; docs/packaging.md
  says to enable chrony-wait.service (chrony) or
  systemd-time-wait-sync.service (timesyncd). The package step reads the
  ordering back with `systemctl show`. Live nodes take it at the next
  deploy, not before.
- **For 0.2.4, polls to move onto conditions** (the coordinating session,
  2026-12-13): `ServerBed::wait_until` (server_test.cpp, a 1 ms sleep up to
  5000 times) waits for connections to close, in ~ServerBed after
  close_all() and in `CloseAllFinishesEveryConnection`. Give the Server a
  closed-connections signal and remove wait_until.
  - Then 0.2.3's gate once on Dannan 0.14.1 (with one `-fsigned-char` run). 0.2.3's notes say that Mimir sends whole
    values only and its changes are repeatable, so Dannan's need_whole fault
    (0.10.0 to 0.14.2) cannot reach it, and that Mimir takes the mend at 0.15.0.
  - Orders 2, 3, 5, 6, 7 and 8 are owed to 0.2.4, on Dannan 0.16.0's hold by
    message type on `SimNetwork` (see Decisions, 2026-12-13). The seeds loop
    stays in `cluster_sim_test.cpp` until then.
- **0.3.0's store:** Dagda's DurableStore contract, version 2, is in
  `../dagda/build/durable-contract.md` (read only). It takes the node's Suite,
  is built on Dannan 0.15.0, and comes after Dagda 0.8.6. Set
  `max_value_bytes` to 256 MiB and size `max_queued_bytes` to the nodes'
  memory (up to 3 x max_value_bytes at work). Set `fresh` only from Mimir's
  own record of founding the space or of a new node id.
- **Mesh, in progress (go from the coordinating session, 2026-12-13;
  classical-encrypted Dannan links accepted until 0.3.0):** before, 133 keys
  and one digest (d23cf490...) on all three, every peer reaching every other on
  16379. live-b: `advertise:` added (backup `config.yaml.pre-mesh-2026-12-13`
  beside it), restarted 13:45:15Z; live-c dialled it at once; afterwards 133
  keys, the same digest on all three; one WARN (bbr unavailable, as before).
  Next: live-c the same way, then the links and digests on all three, and the
  results per node to the coordinating session. Way back per node: restore
  the backup, restart that node. `build/mesh-digest.sh` prints the digests.
- **Released:** 0.2.1 (2026-12-11, `main` at 6aeeec5), the recovery fix, on
  apt for arm64 and amd64, signed by the maintainer. All three live nodes run
  it since 2026-12-11, 11:58Z (the record is in COMPLETED.md).
- **On 2026-12-18, after 12:10Z: delete every export** in `build/export/`
  (`tomcully-*.json`), the maintainer's decision of 2026-12-11, and tell them.
  Then there is no backup until 0.3.0; a fresh one is asked for again.
- **0.2.2 waits for the maintainer to sign and publish it,** which waits for the
  live nodes' swap; the coordinating session asks the maintainer then. Tagged 2026-12-11,
  `develop` and `main` at ea34039, on GitHub and the forge.
  All four packages are staged unsigned; the record is in COMPLETED.md. Then:
  1. Delete `feature/applied-once` from the forge when its hold ends; it is
     checked, bundled and gone from GitHub.
  2. Which version goes live next the coordinating session settles; the
     install needs the maintainer's word.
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
  - 0.2.3's branch is `feature/catch-up-reads`, on ea34039, local, in
    `build/wt-0.2.3`. Its five tests in `cluster_space_test.cpp` were run once
    on 3263131 (node-c, 2026-12-11) and all five failed as they should: a node
    catching up answered nil, 0 and empty lists from its own view, with a
    majority or without one, and a strict `XREAD BLOCK` was answered at once
    with no bytes. The fix is written and formatted there (documents with it), with two more
    tests in `command_agreement_test.cpp`: a strict blocking read's timeout,
    and what a node catching up refuses. Both were seen failing for those
    reasons on ea34039's `database.cpp` and `database.h`, once, on node-b,
    2026-12-11. On the fix, `ClusterDatabase.*:CommandAgreement.*` passed
    once, 51 of 51, on node-c, 2026-12-13. Next, in order: each of the six
    orders forced already, once with its rule out
    (`TODO/2026-12-11-named-orders.md` names the change for each); the orders
    to write; the gate. node-c has the release build of the tree before the
    fix (`build/dev-run.sh`).
  - To be shown by a test after 0.2.3, read in the code and not reproduced: in
    an EXEC that writes, `DBSIZE`, `KEYS`, `SCAN` and `RANDOMKEY` run on the
    agreement's own keyspace (`Database::run_locked`), which holds only the keys
    the transaction names, so they answer for those keys alone. Older than
    0.2.2, and the same on every node.
  - GitHub CI on develop and main, which must pass (the maintainer, through
    the coordinating session; its order is `build/github-ci-order.md`).
    Drafted, not run: `build/github-ci/ci.yml`. Run its commands in a
    debian:trixie container on a claimed build server, then land it on
    develop, watch the first run and report. Change the comment in
    `tools/ci.sh` that says there is no hosted CI, and take the current major
    versions of the checkout and upload actions, in `deb.yml` too (v4 of both
    warn about Node.js 20).
  - amd64 packages of every release (the same; `build/intel-packages-order.md`):
    0.2.0 and 0.2.1 are on apt, 0.2.2 is staged. Each release's run of the
    workflow is asked of the maintainer. README and
    docs/packaging.md were checked against that: right as they are.
- **No push to the forge** until the coordinating session lifts the hold. It
  released one push, made 2026-12-11, 14:51Z: `develop`, `main`,
  `feature/checkpoints` (5143933) and the tag 0.2.2. When the hold ends: push
  what GitHub has since gained, compare the two with `git ls-remote`, and
  delete `feature/applied-once` there. GitHub goes on as usual.
- **No live node is restarted or upgraded without the maintainer's word**,
  and never two at once. If one restarts by itself, tell the coordinating
  session at once and compare that node's keys with the other two before any
  repair is written. Caught up is `INFO persistence` with exactly
  `mimir_catching_up:0`; 53 s on the live nodes.
  live-b and live-c reach each other only by a connection set up through
  live-a, the one node reachable from outside: before live-a stops, `ss` must
  show it established. live-b resolves names through a public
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

- **Version steps wait for the coordinating session's yes (the maintainer,
  2026-12-13, through it: "less version churn").** No tag, version bump,
  release, package build or staging, or announcement without asking it first
  and having a fresh yes, even for versions already planned or approved.
  Feature branches, develop, gates and test runs go on as usual. When a
  version seems due, say what it carries and why it cannot fold into a later
  one. 0.2.4 is not planned as a release: its items fold into 0.3.0. 0.2.3's
  staged packages stay as they are, and the coordinating session sends the
  signing alerts.

- **Tir Admin plugin (the maintainer, 2026-12-13)**: it comes after 0.3.0,
  because persistent storage for the hosted site is ASAP. Its HTTP comes
  from Dannan's HTTP server, under the stack's no-duplication rule. The
  admin API's auth is a port: Dannan's minimal token adapter by default,
  Lugh's in the optional Lugh plugin, so the core stays Lugh-free (refined
  by the maintainer's shared-shape rulings relayed 2026-12-13: auth is
  always plugin-based, Lugh is just a plugin; Dannan 0.16.0's kit). The JS toolchain (npm, Vite, React, tir-admin-ui at
  a tag) is accepted as a dependency, for `admin/` only; CLAUDE.md's
  dependency list is updated when the work starts. The coordinating session
  would have placed it beside or after 0.2.4; the maintainer's later slot
  stands.

- **The six network orders wait for 0.2.4 (the coordinating session,
  2026-12-13):** 0.2.3 ships with the orders the existing beds can force (1,
  4, 10's first half, 11, 12, 14). Orders 2, 3, 5, 6, 7 and 8 need an accept's
  answers, or a prepare, held while other messages pass. Dannan's `SimNetwork`
  can only block whole links. Dannan adds hold and release by message type in
  0.16.0, first in that release. Reason: each of the six rules already has a
  test that goes red without it, and the live nodes need the catch-up fix.
  0.2.3's notes name the six as owed. The seeds loop goes in 0.2.4.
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
  number tile with a sparkline and the monospace editor: Mimir asks for them
  in tir-admin-ui when 0.4.0's design note is written.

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
- The dashboard: now 0.4.0's Tir Admin plugin (see the plugin split above).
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
