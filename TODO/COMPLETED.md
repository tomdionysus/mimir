# Mimir - Completed

The record, newest first. Each entry says what landed, with its gate counts.

## 2026-12-26: the port's adapter, and one branch again (feature/cluster-model 20e20e6)

ClusterStanding (feature/cluster-port 30f60b2) reads a node's standing from
Dannan's contract 2 and Dagda's catalogue, version 10. mimir-node does not
link it before the repin. The port, the adapter and the merged string are now
merged into feature/cluster-model.

Gate (fakes of both contracts, not a real cluster): scratch run on node-d,
red 15 of 15 on a naive copy, red on exactly the two AsItStarts tests on a
copy that reads before it subscribes, green 15 of 15; as the branch builds it
on node-b, 15 of 15 and the 4 IoC checks. Both builds defined a constant that
Dagda's contract head still names and Dannan's has removed. Not run: the whole
suite on the merged branch, sanitizers, client tests, the differential gate.

## 2026-12-26: a plain string key's merge (feature/merged-writes 8c94591)

The merged write path's first slice: the value alone (mimir/keyspace/
merged_string), used by no node yet. A copy reads as its writes replayed in
stamp order, so copies that took the same writes read and encode the same.

Gate (node-d, 2 cores, Dannan 0.16.0's candidate): red with writes applied as
they arrive, 21 of 21; green 21 of 21, 20,000 random histories among them; the
whole suite once, 580 passed, 0 failed, 35 skipped, 14 disabled. Not built or
run: the fuzz target. Not run: sanitizers, client tests, the differential gate.

## 2026-12-26: a node's standing is asked before it answers (feature/cluster-port 580f02d)

The cluster port's first slice. A database takes a Standing (founded, stores
lost, its data arrived, shards behind, a shard formed again). Not founded and
stores lost refuse by name; data not yet here answers TRYAGAIN, never a false
"not found"; a read of a shard behind is answered and counted
(`mimir_reads_behind`); a shard formed again breaks its watches and has the
oldest pop of each key ask again. No node is given a Standing yet: only the
tests use it.

Gate (node-b, 2 cores, Dannan 0.16.0's candidate): red with the standing not
asked, 20 of 25; red on a database that refuses, counts and breaks too much,
10 of 25, the other 5 among them; green 25 of 25; the whole suite once, 584
passed, 0 failed, 35 skipped, 14 disabled. Not run: sanitizers, client tests,
the differential gate.

## 2026-12-26: a refused decision is answered by its named reason (feature/cluster-model 893e67b)

The agreement can say why it refused (Agreements::Refused). A state that ends by
itself is answered TRYAGAIN, the others CLUSTERDOWN, and an outcome not known is
never TRYAGAIN. No client sees a change until Dannan's contract names reasons.

- Three tests, each seen red: two against the code before, the third on a
  hand-broken copy. The first green run failed, and found a real fault: a
  batched write lost its refusal's name, so single-key writes said CLUSTERDOWN.
- Whole suite, native Release build on node-a, once on the mended code: 559
  passed, none failed, 35 skipped (the differential, not asked for), 14
  disabled.
- Not run: sanitizers, the client tests, the differential.

## 2026-12-25: expiry's timer a component, and its drain test red (feature/durable-store 740dbec, 4ff579e)

The node program's expiry loop is now mimir/command/expiry.h, given its
executor and time by the root; behaviour is unchanged (100 ms, 200 keys a
database). On it, the write-path redesign's first red test: a backlog of 40,000
expired keys must be down to a tenth after 100 stepped turns under steady load.

- The drain test is red on today's turn: 21,430 left against 4,000. Committed
  DISABLED_, for the redesign to enable.
- Three tests beside it (a turn each period, no turn once stopped, a real node
  removing an expired key), each seen red on a hand-broken component. The first
  break crashed before the stop test ran, so that one was run again alone with
  only stop() broken.
- Whole suite, native Release build on node-b, once: 556 passed, none failed,
  35 skipped (the differential, not asked for), 14 disabled. On a real node the
  expiry test and a lone node's restart passed.
- Not run: the rest of the client tests, sanitizers, the differential.

## 2026-12-25: catch-up and repair in batches (feature/durable-store a2b62d4)

A node restarted without its kept store read each shard in one call given 10 s,
and a repair read a shard's damaged records the same way: a shard that needed
longer, or held more than 4096 names, never finished. Both now read at most 256
names a call, halved after a failure, doubled after a success, each batch kept.
A record still not decoding goes behind the rest of its shard's, and only a
batch that repaired none waits.

- Each new test seen red on the code before its mend: a shard whose values take
  15 s to arrive, and one of 4196 names (both "node 2 never caught up"); one
  keep of 300 names where 256 is the most; 4196 damaged records in one shard,
  not recovered in 30 s.
- Whole suite, native Release build on node-d: 554 passed, none failed, 35
  skipped (the differential, not asked for), 13 disabled.
- An earlier run on node-b had 553 passed and 1 failed. Two tests were wrong
  and were corrected; the product code did not change between the runs. The
  slow-shard test passed on the old code: Dannan fetches each value in its own
  message and simulated links share nothing, so a byte rate never adds up over
  many small values. It now holds the values' answers and lets one through each
  100 ms. The repair test named many registers in one change(), which takes one.
- Not run: sanitizers, the differential.

## 2026-12-25: the admin branch's client tests and differential gate (feature/admin-api 2d9567d)

A native Release build on node-b, then each once:

- Client tests whole: 34 ran, 34 passed, none skipped (NodeAdmin 11,
  ClientGate 7, ClientShutdown 1, ClientFailover 1, NodeSettings 5, NodeTls 9).
- Differential against Valkey 8.1.1: 185 differing replies on one node and on
  three, the base in every class (117 ruling 35 refusals, 29 events of a
  refused command, 32 checks of a refused write, 5 undeclared script keys, 2
  anything else). 18 of 36 cases hold a difference.
- Not run: sanitizers, and the package step on the admin pair and the plugin.
- Raw output: build/gate-results/2026-12-25-admin-gate (untracked).

## 2026-12-25: Valkey's SET rate at 1 to 16 MiB, for Dagda's large objects

Valkey 8.1.1 on node-c, one connection over loopback, 1 GiB of values over 8
keys a cell, a fresh server each, NVMe ext4, one run. SETs a second (p50 ms):

| Value | no append-only file | everysec | always |
|---|---|---|---|
| 1 MiB | 1,101 (0.87) | 233 (2.4) | 88 (10.0) |
| 2 MiB | 531 (1.8) | 121 (4.6) | 36 (26.2) |
| 4 MiB | 266 (3.6) | 44 (11.2) | 17 (60.2) |
| 8 MiB | 80 (11.9) | 18 (38.1) | 17 (55.4) |
| 16 MiB | 37 (26.5) | 9.1 (80.1) | 9.4 (101.6) |

Two other sessions held a core each on the machine, so the disk and memory
were shared. `always` moved 69 to 88 MiB/s up to 4 MiB and 138 to 151 above,
and 4 MiB is no faster than 8: not explained, and with one run a cell it may
be the others' load. Figures to size a design by, not a gate.
Raw output: build/gate-results/2026-12-25-valkey-large.out (untracked).

## 2026-12-25: the built screens tested on a real node (feature/admin-api)

- admin/test/node.test.ts: five cases in Chromium against the mimir-node that
  MIMIR_NODE names, skipped without it. 30 of 30 plugin tests passed on node-d
  (25 before), typecheck and build clean.
- Two runs before that had 28 of 29: the settings case's locator could match no
  row, then it did not allow for step-up. The node was right both times.
- By default a token from the settings changes no setting: the node answers
  `step_up_required` and the console is asked. With `admin.step_up.acr: []` the
  change is made and a client sees it. Both are cases; the README says so.
- Each case seen red once by its own breakage, not kept (the commit's message
  has them).

## 2026-12-25: the Keys screen looks past empty pages (feature/admin-api, after 48bf1d1)

- At most 50 pages a click, 20 ms apart, stopping at the first with a key.
- Red on the screen as it was: 2 of 2 failed (no row without a click; 1 page
  asked for, 50 wanted). Green on node-c: typecheck and build clean, 25 tests
  passed (24 before), against the stand-in node.

## 2026-12-25: the key page's bound lowered, its tests seen red (feature/admin-api db463aa and the commit after it)

- Two tests added: a walk while keys come and go, and the page's default and
  most. A page now examines 1,000 keys, not 10,000.
- Red, each on code broken by hand and not kept: the cursor one past its
  position (both walk tests missed keys); the default and the ceiling ignored
  (1,000 for 100, 1,500 for 1,000); the examined bound ignored (1 page for at
  least 3).
- Green on node-d: 17 of 17 key browser tests (16 AdminKeys, 1 CommandBrowse).
  The suite was not run again.
- Timed on a real node (node-d, 200,000 keys, one SET writer, a costly glob
  that matches none), typical and longest SET in ms. Pages without a pause: 8.4
  and 29.1 at 10,000; 1.0 and 12.6 at 1,000. Alone: 0.23 and 4.4, 0.21 and 2.4.
  The 1,000 figures are the second run, with the machine claimed whole; the
  first shared it and is not used. The table is in README.
- One SET took 72 ms beside pages of 1,000 listed keys, one every 200 ms; the
  same case at 10,000 had 8.7 at most. Seen once, not explained.

## 2026-12-25: the key browser (feature/admin-api 3db6094)

- GET /api/v1/keys and /api/v1/keys/{id}, under mimir:data.read, and the
  plugin's Keys screen over them.
- Red, with the routes left out: 13 of the 14 AdminKeys tests failed; the
  other tests the id alone.
- Gate, once, Release, native, on node-d: 721 ran, 685 passed, 1 failed, 35
  skipped (705 before, 16 added). The one failure was the new test's own
  mistake (SADD answers how many were added, not the set's size). Corrected,
  and the 15 key browser tests run again: 15 passed. Only that test file
  changed, so the suite was not run again.
- The real node's admin tests: 11 of 11, one now asking for the keys route.
- The plugin: typecheck and build clean, 24 tests passed (21 before), against
  a stand-in node.
- An earlier run stopped at a compiler warning in the new test file.

## 2026-12-25: the node serves the admin screens (feature/admin-api 9d1a76b)

- admin.plugin names the screens' directory; the package installs them at the
  default. The default missing is logged and the API runs alone; a named
  directory without screens, or a manifest that is refused, stops the start.
- Gate, once, Release, native, on node-d: 705 ran, 670 passed, 0 failed, 35
  skipped (699 before, one race test and five here added); the real node's
  admin tests 11 of 11, two of them new. The new tests were not seen red.
- The real node served a stand-in module, not the built one. The package,
  MIMIR_ADMIN_SCREENS and ci.sh's new steps have not been run. The branch
  still owes its client tests whole, the differential gate and sanitizers.
- The first run failed at staging, before any build: a file list sent over
  ssh with its line breaks.

## 2026-12-25: the admin deadline race forced (feature/admin-api a8fd98f)

- The clock passing the route's deadline (30 s) and the connection's idle
  bound (31 s) in one step could end the connection before the 503 was
  written; a change left undecided then kept the server from stopping. The
  mend is in 346f251; AdminBed::advance_held now makes the race at will.
- Red, with the mends undone: both named tests hung, stopped at 30 s. Green:
  both passed, once. Only those two were run; the whole suite with them is in
  the next gate, the node serving the screens.

## 2026-12-25: the Tir Admin plugin's first cut (feature/admin-api b1c72fa)

- admin/: the overview with the live readings, Info, Clients, Slow log,
  Config, the Redis users and refusals, and Dannan's screens, on the shared
  screen library. Built to one module of 491 kB (128 kB compressed) and its
  manifest.
- Typechecked and built, 21 tests passed, 0 failed, once, in Chromium. The
  tests and the screens were written together and the tests were not seen
  failing first; they drive a stand-in for the node, not a node. No node has
  served it yet.

## 2026-12-25: the admin API served (feature/admin-api 5964785, 244fb85, 4670c0a, 346f251)

- The listener in the root, on `admin.listen.port`; the lists `keyspace`,
  `clients`, `config`, `slowlog`, `acl/users` and `acl/log`; the changes (PUT
  and DELETE of a user, PATCH of a setting, client kill, two log resets); the
  event stream. `persistence` waits for feature/durable-store.
- Red, with the routes, the wiring, the stream settings and the two
  later-change checks taken out: 39 of 41 new suite tests and 8 of 9 client
  tests failed as meant. The other three assert that something is absent, so
  they pass without the code. Green, once: the suite 699 ran, 664 passed, 0 failed,
  35 skipped (the differential tests); the admin and TLS client tests 18 of
  18. The other client tests were not run.
- Two earlier runs did not finish: one did not compile, and in the next a
  test hung and another crashed. Both were the tests' faults: one advanced
  the clock to the second at which the server also closes the connection, so
  the answer raced the close; one read the last line of an empty log. Mended,
  the same tests passed.
- Committed in four, not the five planned: the reads are one commit, and the
  changes and the event stream another, as the saved states divide them. Only
  the last of the first three (4670c0a) is the code that was built and tested.
- The package (346f251): the listener on at loopback, a self-signed P-256
  pair made once by the postinst, `openssl` a dependency. The certificate's
  recipe was run by hand on a build server and verified; the package has not
  been built or installed.
- Not run: the differential gate, sanitizers (owed once on the whole branch).

## 2026-12-24: INFO's TLS groups, the admin settings, the info route (feature/admin-api e4df010, 26f2cb0, f15a24d)

- libhiredis-dev 1.2.0-6+b3 and valkey-server 8.1.1 are on all four build
  servers, for the real-client and differential gates.
- `INFO clients` has `mimir_tls_groups`, the open TLS connections by key
  exchange group.
- The admin API's settings are read and checked; `GET /api/v1/info` answers
  INFO as JSON through `Database::info`. Neither is served yet: the listener
  comes next.
- Red, without the code: 18 of 18 new suite tests failed as meant, and the
  client tests failed as meant. Green, once, on the three together: the
  suite 623 passed, 0 failed, 35 skipped (the differential tests); the client
  tests 23 of 23. The three commits were not built one by one.
- Not run: the differential gate, sanitizers (owed once on the whole branch).

## 2026-12-24: the TLS port post-quantum by default (feature/admin-api 60a8262)

- On this branch's Dannan pin a node given `tls.port` could not start: the
  listener refuses a TLS context that names no groups or signature
  algorithms. 0.2.1 and 0.2.2 do not have the fault, by reading (Dannan
  0.14.1; the lists became required in 0.15.0).
- The port takes X25519MLKEM768 and ML-DSA-65; three relaxations, refused by
  default, allow what is classical (Decisions, the TLS policy).
- Red, on the old code: 8 of 8 failed as meant. On the mended code: the
  suite 641 ran, 606 passed, 0 failed, 35 skipped; the client tests 22 ran,
  21 passed. The one failure was the test's reader, not the node: openssl
  writes what it receives past its own buffered output, so "+PONG" landed in
  the middle of a line. The helper mended, the eight TLS tests ran again: 8
  of 8. The other client tests were not run again.
- Not run: the differential gate, sanitizers (owed once on the whole branch).

## 2026-12-24: CLIENT REPLY SKIP over a held command and MIGRATE (admin step 0)

feature/admin-api 6f5786a. Found by reading, not reported by a client.

- A command held to run again (CLIENT PAUSE, an EVALSHA looked up in the
  cluster, a SUBSCRIBE waiting for its routes) spent the skip on being held,
  and was answered when it ran; CLIENT CACHING was spent the same way. A held
  command now spends neither. The tests hold the pause; the other two take
  the same path and have no test of their own.
- MIGRATE's reply, which comes after its target's, heeded only REPLY OFF. It
  now heeds what stood when it began.
- Red, on node-a, on the old code: 3 ran, 3 failed as meant. The whole
  suite, once, on the mended code: 641 ran, 606 passed, 0 failed, 35 skipped
  (Differential), 13 disabled: the 603 before and three new tests.
- Not run: the client tests, the differential gate, sanitizers (owed once on
  the whole branch).

## 2026-12-24: COMMANDLOG's large-request and large-reply logs (admin step 0)

feature/admin-api 3775e4d.

- Both logs were always empty. They now keep the commands whose request or
  reply is at least the log's threshold in bytes on the wire, by the rules a
  probe of valkey-server 8.1.1 gave: a request is its bytes as an array, or
  an inline command's words; in EXEC each command has EXEC's request and all
  EXEC has answered so far; a script's calls have the script's request; a
  push to the command's own connection counts; a reply not sent counts
  nothing; refused before running is not logged; a blocked or paused command
  is logged once, when answered. Secrets are redacted.
- Known and left: MIGRATE with keys to move is logged with a reply of 0
  bytes, as it is answered after its run is told. It matters only at a
  threshold of a few bytes.
- Red, on node-a: 12 ran, 12 failed for want of entries. One read 70 bytes
  where 68 come, a fault of the test's own, mended before the green run.
- The whole suite, once, natively on node-c: 638 ran, 603 passed, 0 failed,
  35 skipped (Differential), 13 disabled: the 591 before and twelve new tests.
- Not run: the client tests, the differential gate, sanitizers (owed once on
  the whole branch).

## 2026-12-24: INFO and CLIENT INFO as values, on the first native build (admin step 0)

feature/admin-api 17c1ebf.

- What INFO and CLIENT INFO answer is gathered as named figures and rendered
  as Valkey's text after, for the admin API to read without parsing text. The
  text is unchanged: two tests hold the whole of it.
- Red, on the old code and a stub: 6 ran, the two whole-text tests passed and
  the other four failed, as meant.
- The first green build stopped on GCC 14's maybe-uninitialized warning over a
  moved Info::Value; each figure is now made in place.
- The whole suite, once, built on the server itself with no container: 626
  ran, 591 passed, 0 failed, 35 skipped (Differential), 13 disabled: the 585
  before and six new tests.
- Not run: the client tests, the differential gate, sanitizers (owed once on
  the whole branch).

## 2026-12-24: secret arguments marked, and RANDOMKEY past expired keys (admin step 0)

feature/admin-api 99f7efc and 9708741, one gate for the two.

- RANDOMKEY gave up after a bounded number of tries, so it could answer nil
  past many expired keys while a live one was there. It now goes on until it
  finds one or none is left. The hosted site never calls it (its develop,
  searched 2026-12-24).
- Spec::secret says which of a command's arguments are secret; AUTH, ACL,
  HELLO and MIGRATE carry it, and MONITOR and the slow log hide by it.
- Red without the marks and the mend: 9 ran, 6 failed, the six expected.
- The whole suite, once: 620 ran, 585 passed, 0 failed, 35 skipped
  (Differential), 13 disabled: the 583 before and two new tests.
- Not run: the client tests, the differential gate, sanitizers (owed once on
  the whole branch).

## 2026-12-24: the keyspace counters, active expiry and MEMORY USAGE (admin step 0)

feature/admin-api e2aa411, 31f751f and 535ec79, one gate for the three.

- Active expiry: a step compared the keys it had visited with a size that
  shrank as it removed them, so it stopped about halfway (53 of 100 removed
  with room for 1,000). No expired key was ever served. Found by the
  counters' test.
- INFO: keyspace_hits, keyspace_misses, expired_keys, evicted_keys (always 0)
  and the four acl_access_denied counts, by the rules probed on Valkey 8.1.1.
- MEMORY USAGE names its key: refused by name in a writing EXEC or a script
  that does not hold it (it answered nil), confirmed with a majority when
  strict or catching up; no hit, miss or keymiss event, as Valkey.
- Red first: the four counter tests, the expiry test, MemoryUsageNamesItsKey
  and the catching-up test each failed without its code.
- The whole suite, once, over all three: 618 ran, 583 passed, 0 failed, 35
  skipped (Differential), 13 disabled: the 577 before and six new tests.
- Not run: the client tests, the differential gate, sanitizers (owed once on
  the whole branch).

## 2026-12-24: the counted reads name their keys

feature/admin-api b4ade33. ZUNION, ZINTER, ZDIFF, ZINTERCARD and SINTERCARD
had no key finder, so inside a writing EXEC or a script a key nothing else
named was read as missing, with no error; a strict connection's read was not
confirmed with a majority; and a node catching up answered from its own view.
A transaction that writes one key and reads another with them is now refused
under ruling 35, as with GET, until transact(). 0.2.1 and 0.2.2 keep the
fault (Decisions: "Only in 0.3.0").

- Red without the mend: 4 ran, 3 failed. Client tracking was never at fault
  (it finds keys by the ACL's specs); that test stays as a guard.
- Green with it: 4 of 4. The whole suite, once: 577 passed, 0 failed, 35
  skipped (Differential), 13 disabled: the 574 before and three new tests.
- Not run: the client tests, the differential gate, sanitizers. They are
  owed once, on the whole of feature/admin-api, before 0.3.0 is put to the
  maintainer.

## 2026-12-24: protocol errors and the latency percentiles (admin step 0)

feature/admin-api 71b0f78 and 6b59f59. A protocol error counts by name and in
total_error_replies, and as no command. latency-tracking-info-percentiles
can be set: percentiles from 0 to 100, or none.

- Red first: Server.AProtocolErrorIsCountedAsAnErrorOfNoCommand and
  CommandServer.LatencyPercentilesAreSet.
- The whole suite, once, for everything since 9d37ef0: 609 ran, 574 passed,
  0 failed, 35 skipped (Differential), 13 disabled. That is the 568 before
  and the six tests added since.
- Not run: the client tests, the differential gate, sanitizers.

## 2026-12-24: errors nested in a script's reply are counted (admin step 0)

feature/admin-api 13b02e5. Each error a script puts inside its reply counts
by name and in total_error_replies; its command's failed_calls rises by one
for all of those together, and by one more for each error a called command
had counted already, as Valkey 8.1.1 counts them.

- CommandStats.ErrorsNestedInAScriptsReply seen red, then green in a run of
  CommandStats, CommandScripting and CommandFunctions: 50 of 50.
- The whole suite ran later with the two changes above. Not run:
  sanitizers.

## 2026-12-24: a script's returned table can no longer stop a node

feature/admin-api 1ab7b1c. The table a script returned was read through its
metatable, outside any protected call, and with no bound on nesting. It is
now read raw, `err` and `ok` count only as strings, and past Lua's stack the
innermost place answers `ERR reached lua stack limit`, as Valkey 8.1.1 does.

- Red on the old code: a returned table whose metatable raises ended the
  test process (a Lua PANIC); one that holds itself had not answered after
  about 31 minutes at full CPU, and was killed; a number in `err` or `ok`
  was taken for an error or a status.
- Green: CommandScripting and CommandFunctions, 39 of 39.
- 0.2.2 has the same reads and no bound, by comparing its code; not run
  against it.
- The whole suite ran later, with the protocol errors above. Not run:
  sanitizers.

## 2026-12-24: INFO counts commands and errors (admin step 0)

feature/admin-api 9d37ef0. INFO gains commandstats, errorstats and
latencystats, and its stats section total_commands_processed,
total_error_replies and unexpected_error_replies, counted as Valkey 8.1.1
counts them; CONFIG RESETSTAT clears them.

- Seen red first: 11 failed, the 17 others passed.
- First run of the code: 42 ran, 40 passed, 2 failed. A bare `CONFIG` was
  not counted as refused (code mended); the percentile test ran on the
  real clock (test moved to the stepped one).
- Rerun of CommandServer, CommandStats and CommandBlocking: 42 of 42.
- The whole suite, once, the BLMOVE mend below included: 568 passed, 0
  failed, 35 skipped (Differential), 13 disabled.
- Not run: the client tests, the differential gate, sanitizers.

## 2026-12-24: a waiting BLMOVE answers its destination's type error

feature/admin-api 27d7062. A parked BLMOVE or BRPOPLPUSH whose source is
pushed to while its destination holds another type never answered; Valkey
8.1.1 answers WRONGTYPE. A woken command run by agreement that answered
-WRONGTYPE always stayed blocked: right for an awaited key of another
type, wrong for the destination. It now ends with the error when its
source is a list, which keeps its element.

- Seen red by the counters' ABlockingCommandCountsWhenItEnds; its own test
  is CommandBlocking.AMoveOntoAnotherTypeEndsTheWaitWithItsError.
- CommandBlocking once: 13 of 13. The whole suite ran with the counters,
  above.

## 2026-12-24: the slow log, and a command's own run time (admin step 0)

feature/admin-api. SLOWLOG and COMMANDLOG slow keep real entries, per
node, in memory and bounded; LATENCY HISTOGRAM and the log measure a
command's own run, its handler in an agreement included and the wait
left out; a run made again counts what it called once; MONITOR and the
log hide what Valkey 8.1.1's slow log hides.

- Red as predicted: 12 of 12 failed on the old code.
- The whole suite, once: 590 ran, 550 passed, 35 skipped
  (Differential), 5 failed, all in CommandServer and all wrong
  expectations, no code changed for them:
  - HDR steps read 33 and 528 us where the tests said 32 and 512
    (the step at 33,023 ns; the recorded Valkey probe shows 16 and 66);
  - a CONFIG SET of a slow-log setting is the node's own and needs no
    agreement, so it runs 3 us on the tests' clock, not 6;
  - the entries test used AUTH without `auth.plaintext`.
- Corrected, then CommandServer once: 17 of 17. The rest of the suite
  was not run again: only that test file changed.
- Not run: the client tests, the differential gate, sanitizers.

## 2026-12-24: INFO shows the store, and SAVE answers as Valkey

feature/durable-store 81d8a55. INFO persistence has `mimir_view_whole`,
`mimir_store`, `mimir_store_failed` and the store's figures; SAVE,
BGSAVE, BGREWRITEAOF and SHUTDOWN SAVE succeed on a node that keeps its
data on disk (the maintainer's ruling, "Answer as Valkey"), and are
refused on one that keeps nothing or whose store has stopped. The reply
lines are Valkey 8.1.1's, probed.

- Red as predicted: the three new unit tests and
  PersistenceAndReplicationTakeMimirsMeaning on the old code, and
  NodeRestart.InfoShowsTheStoreANodeKeeps.
- Green, once: mimir_tests 585 ran, 550 passed, 35 skipped, none
  failed, 13 disabled; client tests 31 of 31.
- Not run: the differential gate, whose Mimir keeps no state, so only
  the refusal's text changed there; sanitizers, before the squash.
- Owed: LASTSAVE gives the node's start time until Dagda's figures carry
  the last sync (ACTIVE).

## 2026-12-24: the node keeps its votes in Dagda's store (6c items 3 and 4)

feature/durable-store, c015d5f, pushed. A node with cluster.state makes
Dagda's DurableStore in its state directory (`acceptors`), sealed under
its node-local key, on one disk thread that outlives the node; a node
without keeps MemoryStore. node_restart_test.cpp stops or kills real
mimir-node processes, whole clusters and a lone node, and starts them on
the same state.

Gate, on node-c: red on the committed root, 3 of 4 NodeRestart failed as
predicted (both whole-cluster restarts refused writes while catching up;
the lone node had lost everything), the one-node-down case passed there.
Green: the client tests whole, 30 of 30 (26 old, 4 new). Differential:
185 differing replies on one node and on three, the same as the baseline.
Not run: sanitizers (before the squash), the package build. mimir_tests
was not run again (Decisions, 2026-12-24).

The first run's restart tests did not compile, and dev16-client.sh went
on to run the old binary; it now exits 4 when a build fails.

## 2026-12-24: a restarted node fills its view by a majority read (6c item 2)

feature/durable-store, 3946b62, pushed. A node whose DurableStore kept
its state is ready() at once; before this, nothing filled its view, which
then read as whole and empty (a plain GET answered nil for a key that
exists, DBSIZE 0). Agreements::recover now takes that node too: every
shard is unsure until its names (the store's own and those of enough
peers to meet every majority the node was not in) have been read at a
majority by Agreement::read, in batches of up to 256 names, and what the
read decided is in the view. Nothing is installed in the store (catch_up
would write over an accept taken since). The simulated host calls recover
for every node that started before.

- Red: 6b's suite run on a build server, the three new ClusterDurable
  tests failing against the old fill (582 ran, 544 passed, 35 skipped, 3
  failed).
- Green, run once, two cores: format exit 0 (no change to the three
  files); mimir_tests 582 ran, 547 passed, 35 skipped, none failed, 13
  disabled. The three: ANodeThatRestartsWithItsStoreAnswersPlainReadsFromIt,
  PlainReadsFindEveryKeyAfterARestartOfTheWholeCluster,
  ANodeThatMissedWritesWhileDownAnswersWithThemAfterItsRestart.
- Not run: the client tests and the differential (the node's root is
  unchanged by this commit; they run with items 3 and 4), sanitizers
  (before the squash).

## 2026-12-24: a node that keeps state needs key custody (6b)

feature/durable-store, b1ebe79.

- `mimir-node --init-state` makes the node's key custody beside its id,
  from the root the configuration names (cluster.custody.credential or
  cluster.custody.passphrase_env); for a credential it prints the root
  alone on stdout. A state that already holds an id gains custody
  without being made new and keeps its clock ceiling (Mimir's carry,
  which comes out at the repin to Dannan 0.16.0).
- A node with cluster.state and no custody, or no custody source,
  refuses to start and names --init-state; a custody source with no
  state is refused; a node with no state keeps nothing and needs none.
- The package: the service loads the credential mimir-custody, the
  configuration names it, postinst makes /etc/credstore.encrypted when
  the host has none and tells a fresh install to make custody; purge
  removes the sealed credential. A fresh install starts only after
  --init-state. README, mimir-node(1), docs/packaging.md and the
  changelog say how.
- Tests: twelve NodeCustody client tests on the real binary
  (node_custody_test.cpp, the NodeRun fixture in node_run.h shared
  with node_settings_test.cpp); the client test cluster and
  tools/differential.sh make each node's custody first.
- Gate, once, on node-c (d16/S6b.log, DIFF6b.log): red on the node
  before the change, 11 of 12 failed (only
  ANodeThatKeepsNoStateNeedsNoCustody passes there; the plan's "10 of
  12" was a miscount, its own list named one passing test); green 12
  of 12; mimir_client_tests 26 passed (14 and the twelve);
  mimir_tests 582 ran, 544 passed, 35 skipped, 3 failed, 13 disabled:
  the three are 6c's new ClusterDurable tests, in the tree for their
  red run and not in this commit, so the committed count stays 579;
  differential 185 differing replies on one node and on three.
- Not run: sanitizers (at the feature's end), tools/ci.sh package
  with the new postinst (at the release).

## 2026-12-23: the node's cluster settings through Dannan's reader (6a)

feature/durable-store, f7a7347, 04327f9, ef4954f.

- mimir-node takes every cluster.* setting through Dannan's node
  configuration reader: cluster.listen.address, cluster.listen.port,
  cluster.listen.advertise, --cluster-bootstrap, a flag and a
  MIMIR_CLUSTER_ variable for each key. The names before 0.3.0 are
  refused, each naming its replacement. The test cluster, the
  differential gate's script, the packaged configuration, the README, the
  manual page and the packaging notes (an "Upgrading to 0.3.0" table)
  follow.
- Red, node-c, once: the five NodeSettings client tests against the
  unchanged tools/mimir_node.cpp, 5 failed. Green, once: 5 passed.
- mimir_client_tests once: 14 passed (9 and the 5 new). mimir_tests once:
  579 ran, 544 passed, 35 skipped (Differential), 0 failed, 13 disabled;
  578 before, plus the new Differential case.
- clang-format 19 rewrapped one string in tools/mimir_node.cpp after
  those runs (line wrapping only, diffed); the differential build
  compiled the formatted file.
- AthenaSIP's presence compare-and-set (SHA1 3064af74..., its
  docs/redis-scripts.md) pinned as Differential.AthenaSipPresenceChange:
  the record alone answers as Valkey 8.1.1 does (a put, a stale
  expectation, a change, a delete, a delete of nothing); with two and
  four index keys its four calls are refused by ruling 35.
- Differential set once against Valkey 8.1.1, one node and three: 185
  differing replies = 117 ruling 35 refusals, 29 events of a refused
  command, 32 checks of a refused write, 5 undeclared script keys, 2
  anything else. 174 before (113, 29, 25, 5, 2); the 11 more are the new
  case's four refused calls and the seven reads that check them. This
  was also the first run of tools/differential.sh on the new flags.

## 2026-12-23: M4 rerun, baseline against bench-3b

Three founders (node-a, node-b, node-c), 3 cores each, MemoryStore,
valkey-benchmark INCR -c 50 -P 1 on loopback beside each node; results in
build/gate-results/2026-12-23-m4-base and -3b (scratch). Requests a second:

| Case | Baseline (cd5d06a) | bench-3b (0316fc5 + b1507e1) |
|---|---|---|
| one node, many keys | 1,437 | 1,649 |
| one node, one key, 3,000 | refused at 184 | 8,242, count 3,000 |
| three nodes, many keys | 1,828 (345 + 718 + 765) | 1,227 (263 + 471 + 493) |
| three nodes, one key, 12,000 | refused at 359 | 6,520 (740 + 1,561 + 4,219), count 12,000 on each |
| Valkey 8, node-c alone | 72,464 / 76,923 | 76,628 / 71,429 |

The 1,024-operation refusal is gone and every count is exact. Many keys
from three nodes fell by a third: item 5, not yet explained. node-a is
the slowest client in both runs.

## 2026-12-23: acceptors on Dagda's DurableStore, simulated (feature/durable-store)

a458c35. Mimir finds Dagda, pinned to develop 087326d6f built against
Mimir's Dannan pin (until Dagda 0.10.0); only the tests link it. The
simulated cluster's root gives each node a MemoryStore or a DurableStore on
a sim::Disk of its own, kept across restarts, and can restart the whole
cluster. Tests: ClusterDurable.ANodeThatRestartsWithItsStoreVotesAtOnce and
EveryKeySurvivesARestartOfTheWholeCluster, both red on MemoryStore (ready
false; the cluster never voted again), green on DurableStore. Gate on
node-c: format-ok, 578 run (591 listed, 13 disabled), 0 failed; the
summary lines were cut by a tail, the count taken from --gtest_list_tests.

## 2026-12-23: 3b, one hot key under load (feature/durable-store)

- e97cf9d moves the simulated cluster into mimir/test/sim_cluster.h.
- 0316fc5: a batch is emptied at its final outcome (the maintainer,
  2026-12-23), so its writes are finished at once; Dannan keeps a finished
  change's closures to its deadline, which held 11,042 Proposals after 2 s of
  load and capped one hot key near 3,300 writes a second. INFO Stats gains
  mimir_batched_changes and mimir_batched_writes. ClusterLimits: the window
  test (mimir-max-applied 1024, 1,100 writes) and the thousands-a-second
  test, DISABLED_ until Dannan's fair rounds (42 refused, every client of
  nodes 1 and 2: the reservation of the committing node wins the tie).
- Gates on node-c: reds proved (batching off: 5,060 writes, 4 refused;
  forgetting off: the window test; counters still: the INFO test; forget at
  the outcome with the batch kept: "a late try was applied twice"). Suite
  once: format-ok, 540 passed, 1 failed (the guard the ruling changed), 13
  disabled; after the amendment CommandAppliedOnce, CommandBatch and
  ClusterLimits: 49 passed.
- Reported: both findings to Dannan and the coordinating session; 3.2, 3.3
  and 3b accepted by the coordinating session.

## 2026-12-22: a pipeline's run of writes in one round (m4-write-rate 3.3)

feature/durable-store 2c17fe5, on node-c (mimir-dev:trixie, -j2).

- A connection reads ahead while consecutive commands are plain writes of
  one key in one database (Database::batch_key: a write, one key, not
  blocking, not a script, flush, SWAPDB, MOVE, COPY or MIGRATE, not in
  MULTI, not held by CLIENT PAUSE). It holds the key's line (hold and
  release; a held line proposes nothing), executes the run so it queues as
  one batch, and answers the run's replies in order once all are in. A
  command that does not join, or a protocol error met reading ahead,
  follows the run's replies; a member CLIENT PAUSE holds in a race is put
  back to run after the run. Rounds are counted at the database, since a
  pipeline may arrive in several reads.
- Five tests. Under a hand break (hold() doing nothing),
  APipelineOfWritesToOneKeyIsOneRound failed; four passed as guards:
  AHeldRunWaitsForTheBatchInFlight (unheld, the ten queue behind the
  change in flight anyway; it guards that a hold does not stop or split
  that batch), OnlyAPlainWriteOfOneKeyJoinsARun, and the Server tests
  APipelinedRunOfWritesIsAnsweredInOrder and
  AProtocolErrorBehindARunIsAnsweredAfterIt.
- Suite: format-ok; 573 ran, 539 passed, 34 skipped (Differential), 12
  disabled, 0 failed (was 568 and 534; five tests added).

## 2026-12-22: per-register batching (m4-write-rate 3.2)

feature/durable-store d3de667, on node-c (mimir-dev:trixie, -j2).

- Each node keeps one change per key in flight; plain single-key writes that
  arrive meanwhile queue and go together in the next change, up to 256
  writes or 1 MiB of arguments (a larger write goes alone; nothing is
  refused). A batch is fixed when first proposed and retried whole; each
  write keeps its own reply, error and serial. A queued write past its 15 s
  window is refused unsent. Not batched yet: EXEC, scripts, blocking pops,
  flushes, SWAPDB, MOVE, COPY, MIGRATE.
- Ten CommandBatch tests. On the code before (1ec98a1), seven failed; three
  passed there as guards of per-write behaviour batching must keep
  (EachWriteInABatchRaisesTheSerial, WritesToOtherKeysAreNotHeld, and
  ABatchWhoseOutcomeStaysUnknownTellsEachWrite, whose replies are the same
  unbatched).
- ARecordLongerThanTheBoundIsStillRead (a record longer than
  mimir-max-applied is read; only growing it is refused) guards existing
  behaviour: it passed on 1ec98a1 and failed under a hand break (decode
  refusing a record over two operations), reverted.
- Suite: format-ok; 568 ran, 534 passed, 34 skipped (Differential), 12
  disabled, 0 failed (was 557 and 523; eleven tests added).

## 2026-12-22: forget_finished's tests, a ledger fix, and mimir-max-applied

feature/durable-store 1ec98a1, on node-c (mimir-dev:trixie, -j2).

- The five other tests of m4-write-rate section 6 (3.1). On the code before
  (30bf235's parent): ARecordKeepsOnlyItsNodesOpenOperations and
  AnOrphanedEpochsOperationsAgeOutByTheHorizon failed; the three guards
  (AnOpenOperationIsNeverForgottenByItsOwnNode,
  ANodeNeverForgetsAnotherNodesOperation,
  ForgettingFinishedOperationsLeavesNoDropRecord) passed there and all four
  of the break run failed under a deliberate break (every record cleared and
  counted a drop), reverted.
- The suite with them found a defect in 30bf235: Finished::forget pruned the
  ledger by the horizon before erasing, so a key written again after 120 s
  counted its node's own last write as a drop (bar set from it). Fixed:
  erase, then prune. AnOrphanedEpochs... was its red (bar 10 ms off).
- 3.4: the bound is the cluster-wide setting mimir-max-applied, default
  16,384, 2 to 65,536; decode accepts 65,536 whatever the setting; each
  "too many ... in flight" refusal names it and its value. Red on the code
  before: ARecordHoldsAtMostTheLimitGiven, ARecordDecodesUpToTheCeiling,
  TheBoundOnARecordIsASettingItsRefusalNames and
  ARecordAnOlderNodeFilledIsReadAndWritten (changed: it sets the bound to
  0.2.1's 1,024 first, and its refusal text names the setting).
- Suite: format-ok; 557 ran, 523 passed, 34 skipped (Differential), 12
  disabled, 0 failed (was 549 and 515; eight tests added).

## 2026-12-22: forget_finished, the interim to Dannan 0.17.0 (handoff)

- Resumed on the maintainer's "resume all" (relayed). AppliedWindow was
  checked and not taken: Dannan's agreement admits no clock stamp for
  prepare, accept or commit, so without 0.17.0's count of drops a first try
  can be answered unknown (Decisions). The pin stays efd28c4f.
- 30bf235 on feature/durable-store: a node drops its own finished operations
  (proposal let go by its last holder) from the records it writes; not a
  drop. Design: TODO/2026-12-10-repeated-write-design.md, 0.3.0 section.
  README's limit and resend paragraphs updated.
- Red on node-c on the code before: write 1,025 refused; record kept 3
  operations where 1. Guard red once by a temporary forget at the reply,
  reverted. Full suite once on node-c: 549 ran, 515 passed, 34 skipped
  (Differential, no Valkey), 12 disabled, 0 failed (547 and 513 before, the
  two new tests). A first red run on node-a was lost when it went down.
- Nothing held on the board.

## 2026-12-15: the M4 MemoryStore baseline (handoff)

- Ran once at 05:26Z on node-b, node-c and node-d (node-a down), cd5d06a,
  Dannan efd28c4f, image mimir-dev:bench c0d72ced on all three; eth0 1000,
  1000 and 100 Mbit; node on cores 0-1, valkey-benchmark 8.1.1 on core 2.
  INCR -c 50 -P 1. Many keys: 1047.7 rps on one node (p50 48.8, p99 62.9 ms),
  2141 rps over three at once. One key: about 10 rps, then CLUSTERDOWN
  (counter 41); three at once about 3.5 rps each (counter 356 on all three).
  Valkey 8.1.1: 78431 and 76923 rps. Logs and RESULT.md in
  build/gate-results/2026-12-15-m4/. A first attempt stopped before any node
  started (node-b and node-c remap user namespaces; --userns host added).
- Accepted by the coordinating session; the hot key is a liveness fault.
  Next: per-register batching under its conditions (ACTIVE.md), then the
  one-key rerun on the same set, then the guarded EXEC; and a perf profile of
  the many-keys rate, reported, not fixed.
- Suite and Differential counts unchanged since cd5d06a (547 ran, 513
  passed, 34 skipped, 12 disabled; Differential 174 on one node and three).
  Nothing held on the board; no containers left on the Pis.

## 2026-12-15: Mimir onto Dannan's Registers

- **a2d24e1 (feature/durable-store): the Dannan commit pinned in a tracked
  file**, MIMIR_DANNAN_COMMIT in CMakeLists.txt; tools/ci.sh refuses a
  source tree at another commit.

- **2026-12-15, cd5d06a (feature/durable-store): the strict-read guard
  and the Differential's knock-on isolation.** Guard
  ClusterAppliedOnce.AnUnknownWriteIsSettledByAStrictReadNotAnEmptyChange
  red once against its named break (build/guard-break.py; the earlier
  greens were a break that never applied, its anchor line occurring
  twice), green on real code. Suite once on node-c: 547 ran, 513 passed,
  34 skipped, 12 disabled (546/512 plus the guard). Differential set
  against Valkey 8.1.1, counted per failure: 174 = 113 ruling 35
  refusals, 29 events of a refused command, 25 checks of a refused write,
  5 undeclared script keys, 2 anything else (ZRANK after ZMPOP, AthenaSip's
  SMEMBERS after EVAL; neither write's last call was refused), the same on
  one node and three. Base, 0.2.2 recounted per block: 238 = 151, 5, 82.
  No command differs that did not in 0.2.2, nor more often; the 64 gone are
  34 SetUp FLUSHALLs, 29 refused multi-key setups now seeded per key, 2
  random SPOPs. Runs: one node once; three nodes three times, each for a
  stated reason (two unmarked SORT STORE checks and an undeclared-key
  EVAL's events found, then SetUp's empty-database check caught the
  readiness probe's last DEL not yet seen by node 0, fixed in
  tools/differential.sh by waiting for every node's view). Logs and the
  per-failure lists: build/gate-results/2026-12-15-knockons/ and
  build/gate-results/2026-12-15-guard/.
- **2026-12-15, 377d706 (feature/durable-store): repinned to Dannan
  develop efd28c4f** (0.16.0 A: the AppliedWindow, one-slot guards). Suite
  once on node-c: 546 ran, 512 passed, 34 skipped (the Differential set
  runs apart), 12 disabled, as on 6f089d69. The notification script's SPOP
  pops its own set (its s hung on a refused SMOVE, so the pick was random).
  Differential set once against Valkey 8.1.1: 236 differing replies on one
  node and on three (165 ruling 35, 4 undeclared script keys, 67 others),
  down from 237 and 238 by that case's reply and events alone (the logs
  diffed). Accepted by the coordinating session's plan.
- **2026-12-15, 34374de (feature/durable-store): a read-only EXEC's
  watches checked against a majority.** Such an EXEC reads every watched
  key from a majority (any database) before its queue: nil unless each
  serial equals the WATCH's and no later local version; the majority's
  record installed under the same lock as the reads; an expiry since
  WATCH still aborts. Red on node-b: ClusterDatabase.
  AReadOnlyExecSeesAWatchedKeyChangedOnAnotherNode and
  AReadOnlyExecOnALaggingReplicaAnswersNoStaleValue each answered the
  stale 1. A first green run caught CommandTransactions.
  UnwatchAndFlushAndExpiry (existed taken from contains(), which hides an
  expired key), fixed before the commit. Green, whole suite once on node-b
  against Dannan develop 6f089d69: 546 ran, 512 passed, 34 skipped
  (Differential), 12 disabled. Differential set against Valkey 8.1.1: one
  node 237, three nodes 238 (165 ruling 35, 4 undeclared script keys);
  against 2b2cd42's logs only the random SPOP s moved. Accepted by the
  coordinating session.
- **2026-12-15, the Differential set on 2b2cd42** (node-b, Valkey 8.1.1
  from Debian in the container, Dannan develop 6f089d69): one node 238
  differing replies (165 ruling 35, 4 undeclared script keys), three
  nodes 237; reply logs diffed against 0.2.3's gate: identical on one
  node, on three only the random SPOP s differs. Parity unchanged.
- **2026-12-15, 2b2cd42 (feature/durable-store): Mimir's writes and reads
  onto Dannan's Registers.** slot_of_name from the composition root;
  notices to serving sets; recovery on genesis until M5 (b); Dannan pin
  0.16.0. Red: ClusterSpace.AWriteToAShardMovedOffTheGenesisSetCommitsOnItsNewSet
  answered -CLUSTERDOWN. Green on node-b, Dannan develop 6f089d69: whole
  suite 544 ran, 510 passed, 34 skipped (Differential), 12 disabled; four
  DISABLED_ WATCH cases c to f seen red (c, d, f refused as multi-key
  writes; e exposed the read-only EXEC defect).


## 2026-12-14: M5 step (a), test client deadlines, the MIGRATE bug test

- feature/durable-store 45ef919: every read of the server and
  differential test clients has a five-second deadline on asio's clock
  (SO_RCVTIMEO does not bound asio's blocking read; a short reply hung
  the suite for three hours on node-a).
- 3262099, M5 step (a): a strict connection's KEYS, SCAN, DBSIZE and
  RANDOMKEY refused as a gap until Dannan's slot listing; `databases` 16
  by default; `Keyspace::slot_size` and `scan(..., until)`. Tests
  assuming one database rewritten to the ruling (MIGRATE, SELECT, COPY
  ... DB, CONFIG GET databases). Red on node-b: 4 failed, 49 passed.
  Green, whole suite on node-b: 508 passed, 1 failed (CommandGeneric.Copy,
  fixed; CommandGeneric.* and CommandConnection.* then 18/18), 34
  skipped (Differential, no Valkey), 8 disabled.
- 319675e: ClusterMigrate.DISABLED_MigrateAnswersAnErrorWhenRemovingTheMovedKeyFails,
  red on node-b with disabled tests run (answered +OK). M3 fixes it.
- All pushed to both remotes.

## 2026-12-14: section 7 named a gap; the tests that wait on transact()

- feature/durable-store 8368cef: docs/overview.md for sections 7 and 6.
- 37dab2f: section 7's refusal names a gap, not behaviour ("ERR Mimir
  does not yet support reading the whole keyspace inside a transaction
  that writes"), in database.cpp and the command_agreement test; the
  overview lists it under "Not yet", LLMS.yaml as a constraint.
- 42cb9e2: cluster_space_test.cpp gains `apart_from(key)` (a key in
  another shard) and the multi-shard tests, DISABLED_ until transact():
  AnExecOverKeysOfSeveralShardsCommitsWhole,
  AWrongTypeInsideAnExecOverSeveralShardsKeepsTheRest,
  AScriptOverSeveralShardsCommitsWholeOrNothing; live:
  AnExecAbortOverSeveralShardsWritesNothing. Red on node-b with disabled
  tests run: 3 failed (ruling 35's "several" refusal), 60 passed.
- 948afd0: M5 2.10's tests in command_agreement_test.cpp, DISABLED_ until
  the overlay: DbsizeInsideAWritingExecCountsItsOwnCreate,
  KeysInsideAWritingExecLeavesOutItsOwnDelete,
  ScanInsideAWritingExecSeesItsOwnCreate,
  AStrictDbsizeInsideAWritingExecCountsItsOwnCreate; live:
  AStrictWholeKeyspaceReadInsideAWritingExecIsNotYetSupported. Red with
  disabled tests run: 7 failed, 61 passed.
- All pushed to both remotes and accepted by the coordinating session.

## 2026-12-14: transactions addendum, sections 7 and 6

- feature/durable-store 3171e5f, pushed to both remotes. Section 7: an
  EXEC that writes and queues DBSIZE, KEYS, SCAN or RANDOMKEY is refused
  whole (`ERR Mimir cannot read the whole keyspace inside a transaction
  that writes`) and discarded; a reading EXEC answers them as before
  (Database::cluster_refusal_locked). Test
  CommandAgreement.AWholeKeyspaceReadInsideAWritingExecIsRefused, seen
  red (each read answered from the view, the write went through). The
  plain-EVAL case of CommandGeneric.PttlInsideAReadOnlyScript landed with
  it. Gate on node-b: CommandAgreement.* and CommandGeneric.*, 47/47.
- feature/durable-store 5ad9475, pushed to both remotes. Section 6: a
  commit notice carrying an intent (readable or not) leaves the view as it
  was and holds the key strict; filling the view from the store gives an
  intent's key its kept value, holds it strict and logs an unreadable
  intent; Dannan's reserved transaction-record names are skipped. None is
  counted, kept aside or repaired. A key is settled by a value newer than
  its intent's version (notice, read or change); key_settled() is false
  for a held key in any database. No Mimir key can take the reserved
  prefix (databases stop at 1024; the prefix needs db 0xFF00). Tests
  ClusterDatabase.AnIntentOrATransactionRecordInTheStoreIsNoDamage and
  ClusterDatabase.ANoticeOfAnIntentKeepsTheViewAndReadsTheKeyStrictly,
  both seen red (recovery hung on repair; notices refused). The test
  store now damages several names with given bytes and can plant a name.
  Gate on node-b: ClusterDatabase.* and CommandAgreement.*, 59/59.
- docs/overview.md says both.

## 2026-12-14: git identity rewritten to the public address

- The maintainer's order: every commit's author and committer, and every
  annotated tag's tagger, moved from the gmail address to the maintainer's public address (there were no placeholder names). git filter-repo
  --mailmap in a mirror clone: 409 commits rewritten, every branch and tag
  checked for an identical tree and commit count before the push.
- Pushed to origin and forge with --force-with-lease on each old SHA:
  develop, main, feature/catch-up-reads, feature/checkpoints,
  feature/durable-store, tags 0.1.0, 0.1.1, 0.2.0, 0.2.1, 0.2.2 (same
  trees, so the released source is unchanged; the hashes changed). 0.2.3
  is rewritten locally and stays unpushed (dropped).
- Backup of the old history: ../backups/2026-12-14-mimir-before-email.bundle
  (verified). Map: build/rewrite/mimir.git/filter-repo/commit-map. Left on
  the old history, local only: the shared stash entry and the scratch
  worktree build/wt-0.2.2 (detached at a commit on no branch).
  GitHub's refs/pull refs keep the old commits.

## 2026-12-14: MIMIR DAMAGED, and PTTL inside a script

- feature/durable-store bf41a3b, pushed to both remotes. A record refused
  as damaged at restart keeps its bytes in memory, never served; `MIMIR
  DAMAGED` (`@admin @dangerous`) lists shard, db, key, name, length, why
  and the first bytes. CONFIG settings `mimir-damaged-records-kept` (16)
  and `mimir-damaged-record-bytes` (1048576, a memory value); the excess
  is logged and counted (`mimir_store_damaged_records_not_kept` in INFO
  persistence). MIMIR HELP gains DAMAGED.
- A test pins PTTL inside a read-only one-key script (GET and PTTL:
  [nil, -2], [v, -1], [v, ms left]), asked by the hosted site for its sign-in
  back-off; it passed on the old code, as told to that session.
- Gates on node-b, once each: red 99 passed, 3 failed (the two new
  cluster tests and the MIMIR HELP test); green 102/102 (filter
  `Cluster*:*Recovery*:*Agreement*:CommandGeneric.*`, 55 compiles).

## 2026-12-13: the store repair

- A damaged stored record is repaired from a majority before the node votes
  (acc839a, feature/durable-store). The view's fill leaves out a record
  that does not decode; repair() catches up its names with Dannan's
  catch_up, reloads and decodes them, then the node votes. Past
  store_repair_wait (60 s) a repair not done is logged as ERROR at every
  try, named in INFO persistence (mimir_store_repair_failed) and retried
  each store_repair_wait, the node abstaining meanwhile. INFO persistence
  counts mimir_store_damaged_records and mimir_store_repairs. The
  coordinating session confirmed the reading of the bound.
- Tests ADamagedRecordInTheStoreIsRepairedFromAMajority and
  ARepairThatCannotFinishKeepsTheNodeAbstainingAndIsSaid replace the
  step-2 test. Seen red on node-b (both on the missing INFO lines).
- Finding: recovery's catch-up writes every name the others hold whole
  before the fill, so damage present at restart is healed there; the first
  test therefore models a store that misses one write.
- Gate: the cluster suites once on node-b, mimir-dev:trixie (now Dannan
  0.15.0), -j2: 87 ran, 87 passed.
- LOADING names a failed repair (e2bff4a): while a repair is past its
  bound, a refused read says "could not repair (shards N)" and points at
  the log. Seen red on node-b; then the cluster suites once: 87 ran, 87
  passed.

## 2026-12-13: Dannan 0.15.0, the IoC check, the four gap designs, LLMS.yaml

- The move to Dannan 0.15.0 (4e69440, feature/durable-store). The root
  builds one dannan::Ports: environment, crypto suite, file system and both
  clocks. The Database takes an injected Entropy (DatabaseSettings::entropy);
  ACL GENPASS draws from it. The fixtures run on RootPorts and a written
  cluster key. The docs and debian/control name 0.15.0.
- The IoC check (0f00f0b): IocCheck, 4 tests, green.
- Gate: the full suite once on node-a, mimir-dev:trixie, -j2. 531 ran, 497
  passed, 34 Differential skipped, 0 failed. The +5 over 526 is IocCheck (4)
  and the channel-bound test.
- LLMS.yaml (1ac125d): the audit's 0.2.x gaps listed as constraints; lower
  layers' bounds named as theirs; the capability goal; the sign-in rule.
  The coordinating session accepted it.
- Designs M2, M3, M4 and M5 are in build/designs/ and were sent to the
  coordinating session. The maintainer ruled: ruling 36 is rescinded, and
  the overlay applies inside a writing EXEC (ACTIVE.md, Decisions). The
  Dannan asks wait on the coordinating session.
- Cluster priority (the coordinating session): critical path, Mimir third.

## 2026-12-13: the IoC fixes, the pub/sub bound, the capability audit

On `feature/durable-store`, pushed to both remotes:
- 311c727: Database and Fanout take their time source from the root; the
  gathers use Dannan's Mutex. Seen red by the IoC check (12 hits); node-a,
  Cluster/Command/Server/IocCheck 399 ran, 398 passed, the one failure the
  check itself on the two randomness callers that move to Dannan 0.15.0's
  Entropy port. The check (`mimir/test/ioc_check_test.cpp`) stays
  uncommitted until then.
- 199415e: a channel over Dannan's 4096-byte topic bound is refused by
  SUBSCRIBE, PSUBSCRIBE, SSUBSCRIBE, PUBLISH and SPUBLISH, naming Dannan
  0.16.0; Dannan's throw used to escape SUBSCRIBE (seen red). node-a,
  Cluster/Command/PubSub/Server 396 ran, 396 passed.
On `feature/checkpoints`: the capability principle and Dannan 0.16.0's
ruling in Decisions; the transactions addendum's limits rewritten. The
audit (`build/cap-audit-2026-12-13.md`, D1-D4 Dannan's, M1-M14 Mimir's)
went to the coordinating session; its ruling is open. CLAUDE.md gained the
principle (local, ignored). Open: events_uncarried into INFO.

## 2026-12-13: 0.3.0 step 1, step 2's first half, the transactions addendum

On `feature/durable-store` (worktree `build/wt-durable`), pushed to both
remotes:
- f75c97c, step 1: Space serves the AcceptorStore the root hands it.
  Cluster 51/51; full suite 525 ran, 491 passed, 34 skipped, 0 failed (node-a).
- 248f67d: the dropped 0.2.3 folded into 0.3.0's changelog.
- b4e1298, step 2's first half: a stored record that does not decode is
  refused, its shard logged and kept unsure, named reads strict, whole-view
  reads LOADING. Test ADamagedRecordInTheStoreIsReadFromAMajority seen red.
  Cluster 52/52; full suite 526 ran, 492 passed, 34 skipped, 0 failed (node-a).
On `feature/checkpoints`: the scope ruling, atomic multi-key writes ruled in,
the addendum `TODO/2026-12-13-0.3.0-transactions.md` (3a6c6cd, accepted:
EXEC and multi-key EVAL through transact(), its limits, active repair of a
damaged shard), and the "0.4.0" labels removed (only the version in work
has a number). Open: Dannan's answer on a damaged acceptor; the hosted site's
bundle-import measurement; the 0.2.3 tag deleted on both servers, the
served amd64 index still the maintainer's to clean.

## 2026-12-13: the site's store client against LOADING

The coordinating session asked for this; it is not on the live nodes. The
site's tree was read only. Its unchanged `src/store/redis_store.cpp` was built
with `build/site-loading/loading_test.cpp` against a fake RESP3 node and run
once on node-d. The fake answers -LOADING (0.2.3) or empty (0.2.1).
- With LOADING: every read fails at once, about 0 ms against a 2000 ms
  deadline, with no retry, and the connection is kept. The page layer
  answers 503 `store_unavailable`, no-store; a page already cached is still
  served.
- With an empty keyspace (0.2.1): each read is a success with nothing, so
  the site shows not found or empty.
- 12 of 14 checks passed (first reported as 16 of 18, a miscount). The 2
  failures were a wrong check of my own: the site's setup sends two HELLOs per
  connection. The corrected check was run once on node-d at the
  coordinating session's request: 14 of 14 passed, HELLO 2 in both modes,
  exit 0. An earlier build hung in the fake's destructor (a blocking
  accept is not woken by close()); that was fixed first.
- Nothing changes in Mimir. A Retry-After and LOADING/CLUSTERDOWN as "not
  ready" belong to the site's repository; reported.

## 2026-12-13: the live mesh

The coordinating session gave the go, and accepted classical-encrypted
Dannan links until 0.3.0. Ilmarinen was told first; board notes were posted
before and after.
- Before (13:44Z): 133 keys and one digest (d23cf490..., `build/mesh-digest.sh`)
  on all three; every peer reached every other's 16379; no apt or dpkg
  running.
- live-b: `advertise:` added (backup `config.yaml.pre-mesh-2026-12-13`
  beside it), restarted 13:45:15Z, caught up 13:46:53Z.
- live-c: the same, restarted 13:50:06Z, caught up 13:51:45Z. It dialled
  both peers at once.
- live-a: not touched.
- After (13:52Z): 133 keys, the same digest on all three; every pair linked
  (2 sockets each, control and data lanes); NRestarts 0. One WARN on each
  restarted node: bbr unavailable, as before (accepted).
- Finding: 0.2.1 answers a restarted node's local reads from an empty
  keyspace for about 100 s while it catches up (live-c showed 0 keys at
  13:51). Nothing was lost; the digest is unchanged. 0.2.3 answers LOADING
  instead. Reported to the coordinating session, with the roll of 0.2.3 as
  the recommendation.
- Way back, per node: restore the backup and restart that one node.

## 2026-12-13: 0.2.3 released on GitHub, packages staged

- Squashed onto develop as 51df872 (tree identical to c82ffbb on
  `feature/catch-up-reads`); main fast-forwarded; annotated tag 0.2.3; all
  pushed to origin, not to the forge (its hold).
- 5e18bc2 on develop: `deb.yml` takes a `dannan` input, installs exactly it,
  and fails if the package's Depends asks for another; docs/packaging.md
  says so.
- Packages from the tag (51df8723), both against Dannan 0.14.2, Depends
  `libdannan0.14 (>= 0.14.2)` checked:
  - arm64 on node-b (`build/pkg-0.2.3-arm64.sh`): 524 tests, 490 passed, 34
    skipped. The first build passed the same but lost its debs: node-b's
    docker remaps users and `out` was not opened; the wrapper now runs
    `chmod a+rwX` on it, and the second build gave the same counts.
  - amd64, GitHub run 49116847610 (the maintainer approved it), checked out
    at refs/tags/0.2.3, HEAD 51df8723: 524 tests, 490 passed, 34 skipped.
  - sha256: mimir arm64 7bce7e63...c98769, dbgsym arm64 26307989...bf8a8,
    mimir amd64 0228107b...6c9d4, dbgsym amd64 644f44f8...207f6.
- Staged unsigned in `../<the apt repository>/incoming/mimir/0.2.3/`. The
  coordinating session matched the sha256s, accepted the provenance, the
  counts and the input read, and sent the signing alert.
- What came before the gate (the named orders 1, 4, 10, 11, 12 and 14, the
  park() mend with its red UBSan run and green run, the catch-up reads) is
  in the gate's entry below and in `build/resume-old-2026-12-13.md`.

## 2026-12-13: 0.2.3's gate, each step once

At 978c9be on `feature/catch-up-reads` (the catch-up reads, the park()
timeout mend, the signed-char CI step), Dannan 0.14.1 from source, three
lanes run once, `build/gate-0.2.3.sh`, logs in
`/root/mimir-work/gate-0.2.3/logs` on each host. Every step exited 0.

- Lane a, node-a, -j2: release 490 passed, 34 skipped (0.2.2: 475, 34),
  no warnings; the differential on 1 and 3 nodes, 1 case passed and 34
  failed with 238 differing replies (165 under ruling 35, 4 undeclared
  script keys), identical to 0.2.2's but for the random `SPOP s` on 3
  nodes; check, 126 files; clang 490/34; tidy, 87 files; signed-char (new:
  Dannan and Mimir with -fsigned-char) 490/34, 814 s.
- Lane c, node-c, -j2: asan 490/34, no reports, 3378 s; fuzz, four
  targets 301 s each, 8.4M, 11.4M, 2.8M and 5.9M runs, no crash, leak or
  timeout.
- Lane b, node-b, -j1: tsan 490/34, no reports, 4544 s; client 9 passed;
  client-asan 9 passed; package built, installed, ran and purged.
- The park() red and green, node-c, once each, UBSan float-cast-overflow:
  without the reach check, red ("9.22337e+24 is outside the range of
  representable values of type 'long int'"); with it, Server.* 18 of 18.
- 0.2.2 as served from the apt repository, checked on both architectures:
  InRelease verified with no warning, all four sha256s match the staged
  files, dependencies resolve to libdannan0.14 0.14.2.

## 2026-12-11: 0.2.2 released on GitHub

- `develop` and `main` at ea34039, the annotated tag 0.2.2 on it, on GitHub,
  and on the forge since 14:51Z. 9ad1a50 and 124c8d1 landed as
  commits of their own (1d5102d, 8c6560e), the rest squashed. The tree is the
  gate's, 124c8d1, but for two lines in `LLMS.yaml`, which the coordinating
  session read and cleared before the tag.

- The arm64 packages, built from the tag on node-b (ea34039): the package step
  passed in 225 s, lintian clean, installed, checked (`mimir-node 0.2.2`) and
  purged. sha256:
  - `mimir_0.2.2_arm64.deb`
    7f92d8e8ffd631a6d0d736a45f4ae3ca6e946442da1988b13795a633079d0c99
  - `mimir-dbgsym_0.2.2_arm64.deb`
    3323c588e4e8a790cca5fb00f9ad748d68caf89eda8a54848f826a0829ad7c8b
- The amd64 packages, GitHub run 48797717433, the one run approved, from the tag
  (ea34039): 475 passed and 34 skipped (the differential tests, which need a
  Valkey server), none failed, as on arm64; lintian clean, installed, checked
  and purged. sha256, the same in the run's log and here:
  - `mimir_0.2.2_amd64.deb`
    3d77b0b9f6c2c3ac5618c3063a12048218f0e218053e948c8365040123eb4894
  - `mimir-dbgsym_0.2.2_amd64.deb`
    a2565ff8b9eb80a5dc2937d8833b79964f384a58f7d17d50fd1de7fe780e97a5
- All four staged unsigned in the apt incoming folder, for the maintainer to
  sign and publish.
- `feature/applied-once` (124c8d1), squashed into the release: compared with
  ea34039, the one file that differs is `LLMS.yaml`, where the release is the
  later. Bundled whole in `build/branch-bundles/` (not tracked), then deleted
  from GitHub and locally; the forge's copy goes when its hold ends.

## 2026-12-11: Dannan's signed char fault does not reach Mimir

Dannan 0.9.0 to 0.14.2, where `char` is signed (x86-64, macOS): a move of a
slot between replica sets commits names holding a byte of 0x80 or more as
absent. By reading, nothing run:

- The comparison is in `Attempt::transfer_accept` alone, reached only by a
  transfer. Plain changes, reads, founding and the catch-up do not use it.
- A transfer begins only in `Agreement::transfer`, whose one caller is
  `Registers::found_on`. Mimir uses neither: it calls `serve`, `found`,
  `change`, `read` and `catch_up`, always on the genesis set. A node finishes
  a move another began, but no node begins one. 0.2.0 and 0.2.1 were read
  too and name neither; Dannan's agreement code is the same in 0.14.1 and
  0.14.2, the versions the packages allow. A cluster's members are fixed, so
  no operator can cause a move.
- Shards' names are the database number and the user's key as it is, any byte.
  So a later version that moves shards would be exposed without the mend.
- In Mimir's own code the slot hash, the shard index, the glob patterns, the
  key hash, crc64, LZF both ways, the whole RDB reader, the HyperLogLog code,
  the Lua struct library, the geohash, MONITOR's quoting and the inline parser
  were read: each byte compared, shifted, widened or used as an index is
  unsigned first, or is tested only for equality or a range of ASCII.

## 2026-12-11: 0.2.2's gate, each step once

In throwaway trixie containers on the build servers, Dannan 0.14.1. The first
three at 151a14b; the rest at 124c8d1, which differs only in `tools/ci.sh`,
one name in a test, and `deb.yml`.

| Step | Where | Result |
|---|---|---|
| fuzz, four targets, 300 s each | node-c | 31.0 million runs, no crash |
| release suite | node-a | 475 passed, 34 skipped, no warnings |
| differential against Valkey | node-a | reply by reply 0.2.1's on one node (238 differing) and on three (237: the random `SPOP s` agreed by chance) |
| check | node-a | passed, 126 files |
| clang | node-a | 475 passed, 34 skipped |
| tidy | node-a | passed, 87 files |
| tsan | node-b | 475 passed, 34 skipped, no reports |
| asan with ubsan | node-c | 475 passed, 34 skipped, no errors |
| client | node-b | 9 passed |
| client-asan | node-b | 9 passed |

The package step (node-b): lintian clean, installed, ran (`mimir-node 0.2.2`)
and purged. The 34 skipped are the
differential's, run apart. One asan run was stopped while it built, to yield
cores, and has no result. GCC warns twice under asan, from its own `<regex>`
in Dannan's `upnp.cpp`.

## 2026-12-11: 0.2.1 installed on the three live nodes

One node at a time, live-c, live-b, live-a, 11:31Z to 11:58Z, with the hosted
site stopped on each while it was upgraded, as the maintainer approved.

- Caught up 52 to 53 s after each install (the rehearsal's 22 to 26 s).
- 131 keys, every value equal on all three before and after each node. A test
  key written through each reached all three, and was deleted.
- The site was down for about a minute and a half on each node in turn; its
  checks the same on all three afterwards.
- Ten minutes of logs after each: no restart, no new line.
- apt changed mimir alone; Dannan stays at 0.14.1.
- Not foreseen: live-b's router did not resolve the apt repository's name
  (installed from live-c's copy, its sha256 equal to the signed index's; the
  node's resolver was changed afterwards, so apt works there now); and
  live-b and live-c connect to each other only through live-a's help, so their
  connection was checked before live-a stopped.

## 2026-12-11: the install of 0.2.1 rehearsed a second time

Three systemd containers on node-a, 125 test keys, writes, locks and reads
throughout. Passed, each part once. The hosted site, the live network and the
live disks were not part of it.

- 0.2.0 to 0.2.1, node by node: caught up 22.0, 25.8 and 25.3 s after apt
  began; every key equal on all three after each; 7,449 pushes and 6,545
  increments acknowledged, none lost or applied twice; 0.7 s at most without
  an answered write.
- Plain reads on the restarting node answered nil wrongly 592 to 746 times,
  over 0.6 to 1.0 s; strict reads never.
- Locks with PX: 4,587 taken, 224 asked for at a node catching up (218 taken,
  6 busy), no two holders at once.
- A node with no network: stopped at 180 s; 1,772 writes through the others
  meanwhile, the slowest 0.01 s; its network back, caught up in 2.5 s.
- One node back to 0.2.0: its log said it votes 10 s after apt began.
- All keys deleted, then restored from an export: equal on all three.
- Script and log: `build/rehearsal-0.2.1/` (`run2.log`).

## 2026-12-11: the install of 0.2.1 rehearsed on a throwaway cluster

- node-a, three trixie containers with systemd, the packages on apt, the live
  cluster's shape (Dannan 0.14.1, 256 shards, 125 invented keys), nine clients
  writing through all three nodes; each node upgraded in turn.
- Each node caught up 22 to 26 s after apt began. The 125 keys equal on every
  node before, after each upgrade and at the end. Of 7,222 pushes and 6,337
  increments acknowledged, none lost and none applied twice, on any node; 8
  more had an unknown outcome. 4,446 locks taken, never two holders.
- Longest time without an answered write: 1.1 s on the node restarted, 0.2 s
  on the others.
- The first run is discarded: the container image's `policy-rc.d` refused the
  service's restart, so the nodes went on running 0.2.0. The live nodes do not
  have that file. The script now fails when the service is not restarted.
- Not shown: delay between sites, and plain reads on a node catching up.
- Script and logs: `build/rehearsal-0.2.1/`.

## 2026-12-11: 0.2.2's fix passes its tests and the whole suite

- node-a, release: the 54 tests of `CommandAppliedOnce`, `ClusterRecovery`,
  `ClusterRegister`, `ClusterSpace` and `ClusterDatabase` pass.
- `ABarFarAheadBlocksNoNewWrite` and `ATryNewerThanWhatWasDroppedGoesOn`,
  which pass on 0.2.1's code, were seen failing on a build that takes either
  sign of a drop, the count or the bar, for both; the other 17 passed on it.
- The whole suite: 474 passed and 1 failed,
  `CommandServer.LatencyHistogramAsValkeysTracking`, a defect of the fix (its
  new clock reading was inside the timed span). Fixed in 151a14b, and the
  suite again for that change: 475 passed, 34 skipped.

## 2026-12-11: 0.2.2's tests seen failing on 0.2.1's code

- On node-a at eede81d (`feature/applied-once`), once, Release: the 19
  `CommandAppliedOnce` tests and the 4 `ClusterRecovery` tests. 15 failed, 8
  passed, each as predicted before the run.
- Failed: `ClusterRecovery.ARestartedNodeHoldsWhatARecordHasDropped` and 14 of
  `CommandAppliedOnce`, among them a write applied twice after its node slept,
  was paused, or had a clock further out than the window.
- Passed, as this code already does what they ask: a held operation answering
  late, a bar far ahead blocking no new write, a try newer than what was
  dropped, the long blocking pop, a script's record without a bar, and the 3
  older recovery tests.
- No deployed Mimir uses a Dagda store (checked read-only, 2026-12-11): the
  live nodes run 0.2.0, whose package does not depend on Dagda.

## 2026-12-11: 0.2.1 released, its packages built and staged

- `develop` and `main` at 6aeeec5, the annotated tag 0.2.1 on it, all three on
  GitHub and the forge. The commit before it took the plan (9ebb6c6), which
  `LLMS.yaml` points readers to.
- `LLMS.yaml` read whole against the code, the documents and the packages,
  corrected, and passed by the format's 0.7.0 checker; its links answer.
- arm64, from the tag on node-a: passed, no lintian errors, installed, ran
  (`mimir-node 0.2.1`) and purged cleanly.
- amd64, GitHub run 48682502624 at 6aeeec5: passed, once.
- Staged in the apt incoming folder, unsigned, not published; sha256:

```
d6e5ba60bf3988d7e7492fc28e14a2b60a9698991789f50f8a4c20a7445f04a7  mimir_0.2.1_arm64.deb
7c30c8b5d85d322cb7c9c798e7842d4296a29364c9a932fd97e240093d25e9ed  mimir-dbgsym_0.2.1_arm64.deb
fe9690fc4fb7d54ddf124c2f2a8428769e55985e96599521c4c00f74258644ad  mimir_0.2.1_amd64.deb
ed238eb4700eca87ad37cf9aed141d9f71542ea22ffd9b28175799df51b56153  mimir-dbgsym_0.2.1_amd64.deb
```

- `feature/recovery-0.2.1`, tip 8e4c02c30970d010dafe7914b9a0cb183f49772f,
  squashed as 6aeeec5 with exactly its files (checked), then deleted by name
  from GitHub, the forge and the local repository. A bundle of it is in
  `build/branch-bundles/` (ignored by git).
- Handoff: 0.2.2 is next; the plan's "Resume here" says where it stands.

## 2026-12-11: 0.2.1's gate passed, each step once, at e280e6e

Logs are in `build/gate-results/` (ignored by git). The documents committed
after e280e6e change no code, so nothing is rerun for them.

| Step | Where | Result |
|---|---|---|
| check | node-a | passed |
| release suite | node-a | 448 passed, 34 skipped (the differential's, run apart) |
| differential against Valkey 8.1.1 | node-a | 238 differing replies on one node and on three, reply by reply 0.2.0's but for the random `SPOP s`; the script prints FAILED for 34 cases and exits 0, so the comparison is the gate |
| clang | node-c | 448 passed, 34 skipped, no warnings |
| ASan and UBSan | node-c | 448 passed, 34 skipped, no reports |
| TSan | node-c | 448 passed, 34 skipped, no reports |
| fuzzing, three targets, 300 s each | node-c | 27.9 million runs, no crash |
| client tests, three nodes | node-a | 9 passed, no warnings |
| client tests, every node under ASan and UBSan | node-a | 9 passed, no reports |

## The hand install removed from the build servers (2026-12-10)

`/opt/mimir` (the hand install of 2026-11-16, 4.7 MB each, its old unit and
settings kept beside it) removed from node-a, node-b and node-c at the
maintainer's word, with no copy kept. Checked on each machine just before: no
process, open file, link, unit or scheduled job named it. `mimir.service` kept
its PID on all three.

## 2026-12-10: squashed branches deleted from both servers

Each had exactly the files of its squash commit (checked), and was deleted by
name from GitHub, the forge and the local repository:

- `feature/dannan-0.14.1`, tip 3f328f9265e00337c7bb32eec63606e1ee12f20b, one
  commit, squashed as 88f2449.
- `feature/release-0.2.0`, tip c9923beb80260df3340addc3f825114b81e23e8f, 13
  commits, squashed as f376aa3 (0.2.0).

## 2026-12-10: 0.2.0's amd64 packages built and staged

- GitHub run 48629847500, once, at the 0.2.0 tag (f376aa3), Dannan 0.14.1:
  444 passed, 34 skipped (the differential's cases), the same counts as
  arm64. lintian, install, check and purge passed.
- Against the published arm64 package: the same file list; the dependencies
  differ only in libgcc-s1's minimum version.
- `mimir` and `mimir-dbgsym` are in the apt staging folder, unsigned, not
  published. The arm64 files there were not touched.

## 2026-12-10: 0.2.1's recovery tests fail on 0.2.0 and pass with the fix

- node-a, once, 0.2.0's code with only the tests added (f8ead7b), Release,
  Dannan 0.14.1: 3 tests run, 3 failed, each for its reason. A write one peer
  missed was forgotten by the restarted node: a second `SET NX` answered OK
  and a strict GET read the second value. A name a peer had only promised was
  unknown to the restarted node. It voted 1.3 s after its restart.
- node-a, once, with the fix (73550b4), Release, the whole suite: 448 passed
  (0.2.0's 444 and four new), 34 skipped, the differential's cases. The rest
  of the gate has not run.
- The fix (73550b4). A restarted node waits
  12 s (the longest proposer is a catch-up's own read at 10 s, and a margin),
  then for each shard asks n - n/2 of the other genesis nodes, one after the
  other so the gathering needs no lock, for every name they have voted on,
  promises and deletions included (the store's `load`, through a deferred
  handler). It reads the union at a majority with `catch_up`, and only then
  votes. A peer that fails starts the shard again a second later from the
  next one. `loading` stays 0 in INFO, since clients hold back all commands
  on it and the node still serves them through the others.
- With three nodes the promise-only case cannot come from a ready proposer,
  which accepts its own write first; with five it can.

## The recovery defect proven (2026-12-10, feature/checkpoints)

One run on node-a (Release, Dannan 0.14.1) of one new test, three simulated
nodes: a `SET NX` committed on node 2 and one peer while the other was cut
off; healed; node 2 alone restarted. It caught up without the key, then, with
the only other holder cut off, answered a second `SET NX` OK, and a strict
GET gave the second value. Of the two keys, each missed by a different peer,
one failed, as expected: one peer is asked. 0.2.0's recovery code is the same
by comparison; the run on 0.2.0 itself is still to come, as is the fix.

## Large values measured on a real network (2026-12-10)

Three nodes on loopback in one container on node-a (two cores, 10 GB), a
release binary of 2026-12-08, Dannan 0.14.1; `build/value-probe.sh`, `-2` and
`-3`, one run each. Nothing was changed.

- Random bytes: 8 MiB stored in 0.6 s. 64, 100, 121, 200, 257 and 512 MiB all
  refused, "CLUSTERDOWN not committed within the deadline", after 19 to 33 s;
  strict reads then found none of them. Nothing between 8 and 64 MiB was tried.
- The writing node's peak memory grew to 1.3 GiB by the 64 MiB write, 2.1 GiB
  by 121 MiB and 4.9 GiB by 512 MiB. The live nodes' cap is 1 GiB.
- Small writes through another node went on during each large one: none
  refused, the slowest 210 ms. Heartbeats were not measured.
- One repeated byte: every size to 512 MiB was stored (12.4 s for 512), with
  the peers' peak near 50 MiB, so it was presumably compressed on the way;
  that run says nothing about large values in general.
- The writer killed with -9 at once after the answer: every value it had
  acknowledged, 1 KiB to 8 MiB, was read strictly from the other two.
- A node restarted over a shard of sixteen 10 MiB values (one repeated byte)
  caught up in 3 s.
- Plain reads on another node miss a value over 64 KiB until a strict read or
  a later commit, as `notice_record_limit` says by design.

## Checkpoints stopped, two restore defects proven (2026-12-10, feature/checkpoints)

The maintainer holds 0.3.0 for Dagda's durable store, so checkpoints are not
released and the work stops here. Its last run, two new tests on node-a
(Release, Dannan 0.14.1, Dagda 0.8.2), failed both as written to: two nodes
restarted beside a running third had not restored 120 s after the third was
restarted as well, and two restored nodes were voting while the third still
merged. The fix is written and stashed, never built. Not done: a last
checkpoint at a clean stop, the full gate, sanitizers.

## One large shard no longer stops a node's checkpoints (2026-12-10, feature/checkpoints)

Proven first: with one shard over 16 MiB, Dagda 0.8.2 refused the object
("DATA object exceeds configured extent size"), nothing of the turn was named,
and the shard stayed marked, so every later turn would fail too. Now that
shard is left out and counted, and the rest are kept. SAVE, BGSAVE,
BGREWRITEAOF and SHUTDOWN SAVE say that Mimir has no RDB or AOF and
checkpoints by itself. Development runs on node-a, Release, Dannan 0.14.1: the
two new tests failed without the fix; with it, ClusterCheckpointer 9 of 9,
ClusterDagdaCheckpointStore 5 of 5, CommandIntrospection 19 of 19 and
CommandServer 13 of 13. No full gate and no sanitizers yet: they come once,
before the squash.

## 2026-12-10: DurableStore brought forward to Dagda; checkpoints kept as the stopgap

- The maintainer: "You need to implement the Dagda based store, not just
  silly checkpoints, ASAP"; asked how, "Dagda builds it next" and "Ship 0.3.0
  as the stopgap". Dagda was asked and starts once 0.8.3 is staged, the API
  shape to Mimir first. Mimir answered its questions: one name is one key held
  whole, capped at 256 MiB by the ruling of 2026-12-08, which is above the
  design's 16 MiB frame (Dagda to propose a route); live load well under 100
  keeps a second; one store per space beside Mimir's own Dagda Node; Dannan
  0.14.1.
- The build servers rebooted at about 15:48Z; mimir.service came back on
  node-a to node-c. The fifth build server has no mimir.service; the
  coordinating session was told.
- The hosted site's export, read-only from live-a: 125 keys (73 strings, 34
  sets, 18 sorted sets), each with DUMP and PTTL, kept in `build/export/`.
- No builds or gates ran this session; the counts stand as below.

## 2026-12-08: checkpoints to Dagda, and the restore from them (feature/checkpoints, in progress)

For 0.3.0, on the maintainer's "It needs done, now" (design
`TODO/2026-12-08-checkpoints.md`). On the branch so far:

- The codec, `checkpoint_decode` fuzz target (206aa6d); the Checkpointer
  and the `CheckpointStore` port; the Dagda adapter (85599da); the root and
  the package (850cb0d): `persist.*`, custody sealed by postinst and loaded
  by the unit, Mimir's own Dagda domain, INFO's Persistence lines. 37 tests
  on node-a; a one-node smoke wrote 257 checkpoints, no failure.
- The restore (this session): the port's `converge()` and `read_shard()`,
  with the adapter (Dagda's fresh `caught_up` with a majority of the
  genesis set's peers compared, then `list_at` at that head);
  `merge_checkpoints` and `Restorer`; `Agreements::recover(done, restore)`,
  which probes every other genesis member with `shard_names` and restores
  only when every one refuses `not_ready`; the root wiring; shared fakes in
  `mimir/test/checkpoint_fakes.h`. Gate on node-a, run once:
  `ClusterCheckpoint*:ClusterDagda*:ClusterRestor*:ClusterSim*:ClusterSpace*`,
  40 tests pass (10 new Restorer, 1 new adapter). A one-node smoke: five
  strings and a hash written, the node stopped and started, every value
  read back after "restored 7 names from checkpoints".
- Left: design tests 1 and 3 to 8 on SimNodes (the probe in `recover()` is
  covered only by them and the smoke), memory under the 1 GiB cap, the
  release and the upgrade of live-a to live-c (ACTIVE.md).

## 2026-12-08: the 0.2.0 gate, the dependency audit, and a cluster on live-a to live-c

- Released 0.2.0 (feature/release-0.2.0, squashed as f376aa3; main fast
  forwarded; tag 0.2.0; origin then forge).
  - The debs were built from the tag on node-a: package exit 0, lintian
    clean. mimir_0.2.0_arm64.deb sha256 190db780...b9368; the dbgsym
    6d27a53d...bd31d7.
  - The maintainer signed and uploaded them.
- The fuzz failure's cause was proven by `build/fuzz-probe.sh`.
  - With GCC compiling Dannan's C files under ASan, libdannan needs GCC's
    libasan beside clang's runtime. With CC=clang, it does not.
  - Fixed in `tools/ci.sh`. Fuzz at 02a6c48 ran 300 s per target with no
    crash: resp_request 11,875,586 runs, resp_reply 22,853,653,
    rdb_restore 3,952,863.
- The three nodes moved from the test install to 0.2.0 by apt, one at a
  time, each caught up before the next.
  - All three kept 122 keys. MIMIR NODES lists all three on each node.
  - A write on live-b read back on live-c and live-a.
- The gate at 041a0c1, run once on node-b in debian:trixie containers:
  - check: clean.
  - release: 444 passed, 34 skipped (the differential's cases, run apart).
  - Differential: 237 differing replies on one node and 238 on three. That
    is the baseline: 165 refusals under ruling 35, 4 under ruling 36, the
    rest random choices.
  - clang, ASan+UBSan and TSan: 444 each.
  - client and client under ASan: 9/9 each.
  - tidy: exit 0. package: exit 0, lintian clean.
  - fuzz: exit 1, its targets refusing two ASan runtimes (fixed above).
- node-b went down mid-gate and was power-cycled by the maintainer. Its
  journal is not persistent, so the cause is unknown. The unfinished steps
  reran in containers capped at 7 GB; the peak was 5.8 GB at about 60 C,
  never throttled.
- The audit of Dannan and Dagda: `TODO/2026-12-08-dependency-audit.md`; its
  rulings are under Decisions.
- The cluster: three founders, one shared cluster key, 256 shards.
  - Clients use 127.0.0.1:6390 on every node.
  - live-a listens on 0.0.0.0:16379, forwarded at its site, and advertises
    its public name. live-b and live-c bootstrap to it; their own 16379 is
    not forwarded.
  - Each node has a drop-in, MemoryHigh=768M and MemoryMax=1G.
  - dannan-tools is still 0.12.4 everywhere, with no hold. Macha's custody
    drop-in is unchanged on live-a and live-b; live-c has none. live-c's
    existing mimir user (983) was reused.
  - Proof: both outer nodes founded with the record committed, and MIMIR
    NODES lists all three. A write on live-b reads back on live-c and live-a,
    and a write on live-c reads back on live-b. A lock taken with
    SET NX EX on live-b is refused to live-c (nil). A multi-key DEL is
    refused under ruling 35, as designed. The probe keys were deleted.
  - live-b and live-c reach each other directly, not by relay: a TCP
    simultaneous open brokered through live-a, with the same ports seen
    at both ends.

## 2026-12-07: Dannan 0.14.1 from its debs, then stopped (feature/dannan-0.14.1, squashed)

- The maintainer's word, relayed by the coordinating session: sync, update
  the dependencies, then stop. Plan cut and the audits written
  (`TODO/2026-12-07-audits.md`); the forge remote set up and pushed.
- CMake finds Dannan by `find_package` at `MIMIR_DANNAN_VERSION` (a cache
  variable, 0.14.1) and Boost 1.92.0 exactly, as Dannan's config does, in
  place of the 1.83 pin. The FetchContent fallback, `ci.sh`'s clone of
  Dannan and the hosted CI (`ci.yml`, `codeql.yml`, dependabot) are gone.
  Sanitizer and fuzz steps build Dannan instrumented from a local tree
  (`MIMIR_DANNAN_SOURCE`, checked against the pinned version) until its
  sanitized debs ship. debian/control needs libdannan-dev 0.14.1 (below
  0.15) and dannan-boost1.92-dev. Docs on arm64 only, the apt install, no
  hosted CI.
- What the repin broke, and its cause: Dannan's `agree::version_of(Ballot)`
  (the same 40-byte encoding, made at Mimir's request) made Mimir's own copy
  ambiguous. Mimir's copy is removed; `version_text` converts Dannan's bytes
  to the record's string.
- Gate, once, on a build server (-j2, nice 19, a throwaway trixie container,
  libdannan-dev 0.14.1 and dannan-boost1.92-dev 1.92.0 from the stack's apt
  repository): the first run stopped on the ambiguity; after the fix, a
  clean release build with warnings as errors and 478 tests, 444 passed and
  34 skipped (the differential cases, which need a Valkey server), the same
  444 as before. No sanitizers, by the coordinating session's order: owed
  on resume. mimir.service untouched.

## 2026-11-23: Mimir on Dannan's simulated nodes under faults (feature/sim-faults, squashed)

- `mimir/test/cluster_sim_test.cpp`: Mimir's database on five of Dannan's
  SimNodes in one seeded world (Space, Agreements and Database per node, as
  mimir-node assembles them), clients on every node running INCRBY, a lock
  (SET NX and a release by script) and GETs under CLIENT STRICT ON, while
  messages are lost (1 in 12), duplicated (1 in 12) and delayed (up to
  20 ms), with node restarts (each losing its in-memory acceptors, so
  catching up before it votes) or a split of 2 and 3 that heals. Dannan's
  `check_linearizable` reads each history against a model of the commands;
  five seeds per test, `MIMIR_SIM_SEEDS` for more by hand. A mutant reading
  without CLIENT STRICT ON fails both tests (no order explains a stale GET),
  so the gate has teeth. Mimir's notice types are not registered on the
  simulated nodes (SimNodes starts a node before its host; routes freeze at
  start): harmless there, and Dannan adds a `prepare` hook in 0.12.0.
- Found by it and fixed: a node stopping failed an agreement run after its
  database had gone, and the outcome was delivered to it (a crash in
  Database::decided); mimir-node destroys its database before its node too.
  cluster::Agreements now shares an open flag with every callback it gives
  Dannan (speculation, completion, read, recovery), closed by the
  database's destructor and its own: after it, a speculation leaves its
  register as it is and an outcome is dropped.
- Found by the check step: the AthenaSIP differential cases had gone to
  develop without clang-format (formatted; the bytes sent are the same).
- Gate, once, on node-a (-j2, nice 19, one container, a claim per step) at
  6d5f3b1: check clean; release 444 (both ClusterSim tests passing); the
  differential 238 differing replies on one node and on three, every
  cluster taking writes; ASan with UBSan 444, no report; clang 444; the
  client gate 9/9 and under ASan 9/9, no node report; TSan 444, no report
  (its first attempt could not fetch Dannan for DNS, and was run again).
  Fuzz not run: no parser changed.
- Meanwhile, from the other sessions (ACTIVE.md has each): Dannan's
  node-program helper reviewed (Mimir's five needs sent); DNS is the
  system resolver's, Dannan 0.13.0's client later, and no project depends
  on Manannan; Dagda 0.4.0 packaged and D6 public; no preferred build
  server (the maintainer, 2026-11-23).

## 2026-11-23: The differential gate against a cluster of three

- `tools/differential.sh` with `MIMIR_DIFF_NODES=n`: each case against a
  fresh cluster of n founders on loopback (built as the client gate's
  Cluster fixture builds one), each case talking to the next node in turn;
  ready when a write through every node commits (in database 15, written
  and deleted). The gate's release step runs it on one node and on three.
- Run once on node-a (-j2, nice 19) at a2e48e3: release 442; on one node
  238 differing replies, on three 237, reply for reply the same but for
  random choices (RANDOMKEY's pick, the known random SPOP, which accounts
  for 238 against 237). All 35 cases ran (12, 12 and 11 on nodes 0 to 2),
  every cluster took writes. No command answers differently on a cluster
  of three.

## 2026-11-23: AthenaSIP's driver scripts in the differential gate

- `Differential.AthenaSipScripts`: the five scripts of AthenaSIP's redis://
  driver, byte for byte from its `docs/redis-scripts.md` (each body's SHA1
  pinned, SCRIPT LOAD checked on both servers), against Valkey 8.1.1 and
  Mimir. The lease (taken, renewed, refused), the counter (with and without
  a window, over a non-number), the call index on one key and the presence
  delete of nothing all match. As expected: the call index on two keys is
  refused (ruling 35), and so is presence_put even for a new record, since
  its SADD names an index key the script does not declare.
- Run once on node-a (-j2, nice 19) at a5a0b8d: release 442; the
  differential 237 differing replies, the 233 before and these four (two
  ruling 35 refusals counted, the SMEMBERS that follows one, the
  undeclared key).

## 2026-11-23: CONFIG SET cluster-wide, with Valkey's encodings (feature/config-cluster, squashed)

- The maintainer, 2026-11-23: the behaviour settings are cluster-wide, by
  agreement on a system register (as ACL users and function libraries):
  notify-keyspace-events, the encoding thresholds (*-max-listpack-*,
  set-max-intset-entries, hll-sparse-max-bytes, stream-node-max-*),
  lua-time-limit and busy-reply-threshold. Per node: latency-tracking,
  slowlog-*, hz, timeout, maxclients. A CONFIG SET naming both kinds checks
  all, commits the cluster-wide ones and keeps the rest here; inside MULTI a
  cluster-wide one is refused.
- The maintainer, 2026-11-23: the thresholds take effect with exact, sticky
  encodings. Each probed from Valkey 8.1.1 (`build/enc-probe*.sh`, not in
  git) and tested first:
  - Hashes: hash-max-listpack-entries' default corrected to 512 (Mimir had
    128); converted before a write by argument length or new-field count,
    never back.
  - Sets: intset, listpack, hashtable, one way.
  - Sorted sets: only a new member converts; stores take the encoding by size.
  - Lists: Valkey's quicklist node model, nodes following history (pushes
    into the end node or a new one, plain nodes for large elements, splits
    and merges for LINSERT and LSET, back to a listpack only as one node
    within half the limit); DUMP writes the nodes, byte for byte as probed;
    the cluster's records carry the one bit DUMP cannot (a quicklist of one
    node).
  - A client's RESTORE loads by size, as Valkey's; the records' own restore
    keeps the encoding as it was.
  - HLL's sparse limit and the stream node limits from the agreed settings.
  - CONFIG SET of the numeric settings refused in Valkey's words; memory
    units; lua-time-limit and busy-reply-threshold one setting.
- Found by the differential gate and fixed, test first: the agreed settings
  were built from CONFIG GET's answer, which drops n beside A (as Valkey's
  does), so every node lost the new-key events; the settings now carry each
  class by its letter. Found by the clang gate: the limits read in a lambda
  the thread-safety analysis could not see under the lock (fixed with a
  helper; a reference was not enough).
- Gate, once (a claim per step, -j2, nice 19, one container): node-d at
  2183eb7: check clean; release 442; the differential 233 differing
  replies, case for case 0.1.1's, the known random SPOP now matching. node-d
  stopped answering during ASan (beside another session's ASan build on its
  3 GB; noted on the board, its power is the maintainer's call), so the rest
  ran on node-c from a fresh setup at 2183eb7: ASan with UBSan 442, no
  report; TSan 442, no report; the client gate 9/9 and under ASan 9/9; fuzz
  300 s per target, no crash (resp_request 7,931,188 runs, resp_reply
  17,592,086, rdb_restore 2,396,988); clang at 8fdcc6d 442.
- AthenaSIP's driver audit arrived meanwhile (ACTIVE.md, "Waiting on
  others"): its scripts become differential cases next.

## 2026-11-23: Release 0.1.1: the Valkey gaps

- `feature/valkey-gaps`, squashed onto develop as `33329c1`, then 0.1.1 cut
  from it (the maintainer, 2026-11-22: the gaps next, then release 0.1.1).
  Each gap probed from Valkey 8.1.1 (`build/gap-probe-*.sh`, not in git) and
  tested first:
  - XINFO STREAM key FULL [COUNT n], and XINFO STREAM's other forms refused
    in Valkey's words (a syntax error before).
  - redis.setresp(3) taking effect: RESP3 replies to a script's calls,
    converted to Lua by Valkey's rules, and a script's RESP3 tables and
    booleans written back, byte for byte as probed. resp::Reply gained
    RESP3's big number.
  - PFDEBUG GETREG, DECODE, ENCODING and TODENSE (DECODE's text matched
    Mimir's sparse form on the first run).
  - Stream nodes closed at 4,096 bytes as well as 100 entries; deleted
    entries kept in their nodes, so DUMP of a stream with deletions is
    Valkey's byte for byte (three probed payloads). The first green run
    showed the need: each write by agreement rebuilds the stream from its
    DUMP payload, which had dropped deleted entries' bytes.
  - LATENCY HISTOGRAM, behind latency-tracking (the maintainer: make it
    configurable): on by default as Valkey's, the node's latency.tracking
    or MIMIR_LATENCY_TRACKING at start, CONFIG SET while running.
- Red runs: XINFO FULL (every form), setresp (34 failing checks), PFDEBUG
  (2 tests), stream nodes (every sequence); latency's test needed the new
  settings to compile. Wrong tests corrected: two scripts that wrote keys
  they did not declare (Mimir refuses that).
- Gate, once, on node-d (arm64, -j1, nice 19, one container, a claim per
  step) at 9617bcb: check clean; release 432; the differential 234 differing
  replies, case for case 0.1.0's but one, the known random SPOP in
  NotificationsCollections (Mimir refuses the multi-key SMOVE before it,
  ruling 35); ASan with UBSan 432, no report; TSan 432, no report; the client
  gate 9/9, and 9/9 under ASan with no node report. clang refused
  LATENCY's handler for want of the lock annotation every handler carries:
  fixed at 3901a04 (an annotation, no code change), then clang 432 and fuzz
  300 s per target with no crash (resp_request 10,409,538 runs, resp_reply
  18,875,203, rdb_restore 4,032,458). The package step at the release
  commit 8743e47 (node-a, -j2): Dannan's packages at its tag and Mimir's
  built, lintian clean (it fails on a warning), installed (user, the site's
  files and modes, `mimir-node 0.1.1`) and purged clean.

## 2026-11-22: Coverage to 97.9% of lines, and the differences it found (feature/coverage, squashed)

- Later batches on the branch: cluster tests on real Dannan nodes (strict
  reads, malformed commit notices and catch-up requests, a several-key
  change refused, a subscriber that returns), server tests over a socket
  (a blocking timeout, a paused write resumed, CLIENT KILL in both forms,
  MIGRATE with AUTH and to targets that close, stay silent or answer
  garbage), and the rest of the reachable edges of the scripting, server,
  connection, type, SORT, ACL and agreement paths.
- Found and fixed, each test first: a write to a register that holds no
  record answered "committed, but its reply cannot be read" (now
  CLUSTERDOWN with the reason); after EXEC a transaction's SELECT was lost,
  and a failed SELECT in the queue moved the keys after it to a database
  that does not exist; a woken XREAD read only the ready key where Valkey
  reruns it over every stream it names (WRONGTYPE for one of another
  type). Each probed from Valkey 8.1.1. Valkey also reruns a woken BLPOP
  over its keys in order, as Mimir's re-proposal does, so the ready-key
  branches of the blocking pops and XREADGROUP were dead and were removed.
- Measured at ab811c4 (coverage build, node-d): 97.9% of lines (11,159 of
  11,399), 99.1% of functions, 414 tests; later commits add tests only and
  the fixes above. What is left is mostly a switch's `default:` and a
  function's closing brace that gcov counts against code tests pass
  through, and defensive branches no input reaches.
- Red runs: the register refusal 1; the transaction SELECT 1, then the
  failed SELECT 1 (found by the extended test); the woken XREAD 1 (both of
  its checks). Two wrong tests corrected (a SELECT 1 with one database, a
  GEOSEARCH below its arity).
- Gate, once, at 01f56dc on node-d (arm64, -j1, nice 19, one container,
  each step its own claim): check clean; ASan with UBSan 425 of 425 (the
  differential tests skip: no Valkey server in the step), no reports, 60
  min; TSan 425 of 425, no reports, 26 min; the client gate under ASan 9 of
  9, no reports; fuzz, 300 s each, no crash: resp_request 7,822,784 runs,
  resp_reply 13,828,801, rdb_restore 2,869,939. The maintainer ruled the
  Valkey gaps (ACTIVE.md item 1 now) next, with no release first.

## 2026-11-22: Coverage, first two batches (feature/coverage)

- The merged feature branches (hiredis-gate, memory-store, packaging) were
  checked to hold nothing develop lacks and deleted, locally and on the
  remote.
- On `feature/coverage`, pushed: tests for rdb.cpp, sorted sets, stream
  groups and streams, the server and connection commands, ACL, Lua's
  struct library and helpers, geo, SORT, HyperLogLog, the request parser's
  inline form, the reply reader, the keyspace's expiry, pub/sub and the
  command table. Every expected answer was probed from Valkey 8.1.1 in a
  container on a build server (`build/cov-probe*.sh`,
  `build/rdb-reference*.sh`, not in git).
- The probes found eighteen differences from Valkey, each fixed with a
  failing test first: a list element over 8,192 bytes DUMPed packed where
  Valkey gives it a plain node; a ziplist string header 0x81..0xBF refused
  where Valkey reads it; ZRANK's arity error; ZREVRANGE ... LIMIT and
  ZRANGEBYLEX ... WITHSCORES errors; XGROUP SETID's unknown-subcommand
  error; SLOWLOG GET's count check; OBJECT HELP's text; CLIENT LIST ID and
  CLIENT KILL's filters (TYPE, LADDR, MAXAGE, SKIPME yes|no); COMMAND LIST
  FILTERBY; redis.call's two argument errors; XSETID below the deleted
  maximum; a HyperLogLog estimate rounded through a double as hllCount
  does. Removed as unreachable: the ACL handler's connection closing (an
  ACL change runs only by agreement; install_acl_locked closes at commit),
  PubSub::count_of, and the live MOVE, COPY and SWAPDB paths. Still open,
  each Valkey's behaviour Mimir lacks: `ACTIVE.md`, "Found by the probes".
- Red runs: the RDB tests failed 2 (the plain node, the 0x81 header); the
  next batch 10, of which 9 were the fixed differences and one a wrong
  test (a write queued in MULTI under a write pause is itself held, as
  Valkey holds it), corrected; the third batch 1 (XSETID); the HLL test 1
  (the estimate's rounding).
- Gate, once, on node-d (arm64, release, -j1, in the kept development
  image): 395 of 395 tests; clang-format 19 clean over the tree. No
  sanitizers yet: they run once when the feature is complete, before its
  squash. Hosted CI and Codecov see it only on develop.

## 2026-11-21: Release 0.1.0: packaging, Dannan 0.10.1 and Dannan's store

- Built on `feature/packaging` and `feature/memory-store` (off it), each
  squashed onto develop as its own commit, then develop merged to main and
  tagged 0.1.0.
- Packaging: debian/ (one package, `mimir`; libmimir static), the packaged
  settings and unit in packaging/, mimir-node(1), docs/packaging.md and
  docs/overview.md, tools/build-deb.sh, the README rewritten for
  installation and use, and `tools/ci.sh package` (Dannan's packages at the
  pinned tag, Mimir's built, linted, installed, checked and purged) as a
  hosted CI job on x86-64 and arm64.
- Dannan 0.10.1: SHA-1 and hex from Dannan (Mimir no longer links OpenSSL
  itself), durable_sync_directory, mimir-node's posted teardown turns
  deleted, and the sanitizer builds pass DANNAN_SANITIZE and check
  libdannan's symbols with nm. `tools/ci.sh fuzz`.
- Mimir's acceptor store replaced by Dannan's MemoryStore; catch-up pages
  by the last name given (each_held), so a name removed between pages
  cannot be skipped. New case: ACatchUpOverManyPagesGathersEveryName.
- The gate, once, on a build server (node-a, 2026-11-21), in a
  debian:trixie container pinned to the two claimed cores, on
  feature/memory-store 89f2ddd: check passed; release 365; the differential
  233 differing replies (163 ruling 35 refusals, 4 undeclared script keys,
  the rest cases whose setup used a refused command, as before); clang 365;
  client 9/9; ASan 365; TSan 365; client-asan 9/9 with no node report;
  fuzz 300 s per target (resp_request 11,680,216 runs, resp_reply
  17,019,734, rdb_restore 3,747,210), no finding; package and lintian clean.
  libdannan.so.0.10.1 carried __asan_ (asan, client-asan, fuzz) and
  __tsan_ (tsan).
- Faults the gate found:
  - The first run (dad2300) stopped on a g++ -Wshadow error in the new
    shard-names handler (clang passed 365); fixed in 89f2ddd and the whole
    gate run again.
  - Installing the deb was never checked: compat 13 does not run
    dh_installsysusers, so the package made no mimir user and its postinst
    failed (`chown: invalid user`, shown on the gate's deb in a container).
    debian/rules now calls it, and the package step installs, checks the
    user, the files' owners and modes and the binary, and purges. Rerun on
    0978845: green, the user made, `mimir-node 0.1.0`, the purge clean.
  - The gate script's DEB_BUILD_OPTIONS lost its parallel= to a missing
    space, so the first package build ran make -j4, held to the two claimed
    cores by the container's CPU set; the rerun ran -j2.
- Before it, superseded and not counted: a partial gate on Dannan 0.10.0
  (feature/packaging 0ebf4ad and 59b407b, 2026-11-20): check passed,
  release 364, the differential's 233, clang 364, client 9/9; the package
  step was OOM-killed building Dannan's packages at -j4 in a 1.5 GB
  container, since 0.10.0's install-debs dropped the caller's parallel=
  (reported; fixed in 0.10.1). The maintainer then chose to wait for 0.10.1
  ("I would say wait"), so 0.1.0 ships on Dannan's store.
- The repin, read against Dannan 0.10.0's and 0.10.1's changelogs and their
  "Adopting" notes. Adopted: identity::sha1 and encoding::hex,
  durable_sync_directory, MemoryStore with each_held (asked of Dannan,
  shaped with it: a stopping visitor and an `after` name), the teardown's
  posted turns deleted, install-debs in the package step, DANNAN_SANITIZE.
  Kept: `valid_hash` (acl.cpp) checks lower-case hex by hand, as Valkey
  requires, which a decoder does not. Not adopted, with why:
  Completion<T>/Outcome<T> (every callback changes: a feature of its own);
  SwappableSink (the sink is made before the first line); RetryPolicy's
  unbounded form, RandomId and dannan::testing (no use: RANDOMKEY's source
  is not a secret, the fuzz targets are libFuzzer's); Prefix::parse (no
  prefixes parsed); test::RecordingSink (no test captures log lines). The
  0.10.1 stop fix concerns a node schedule Mimir does not use.
- The registrar on the four build servers moved to the 0.1.0 package the
  same day (ACTIVE.md, "Running").

## 2026-11-20: The real-client gate: hiredis against a three-node cluster (ruling 44)

- Built on `feature/hiredis-gate`, squashed onto develop.
- `mimir_client_tests` (`-DMIMIR_BUILD_CLIENT_TESTS=ON`, Debian's
  libhiredis-dev, test-only, never linked into mimir-node) starts three
  mimir-node processes on loopback, every one a founder, through Dannan's
  ChildProcess, TempDir and free_port fixtures, and drives them with hiredis:
  - HELLO 3's map, and CLIENT SETINFO shown by CLIENT INFO;
  - 200 pipelined writes answered in order, then read on both other nodes
    under CLIENT STRICT ON (ruling 37);
  - RESP3 maps, sets and doubles;
  - PUBLISH on one node pushed to a RESP3 subscriber on another, and to a
    RESP2 subscriber in subscribed mode, which refuses GET;
  - MIMIR NODES naming all three, one of them self (ruling 40);
  - WRONGTYPE, an unknown command and ruling 35's refusal as errors;
  - a client whose node is killed (SIGKILL) reconnecting to another, which
    reads its write and takes a new one, read on the third;
  - every node stopped by SIGTERM exiting 0 and saying `stopped`.
- `tools/ci.sh client`, and a `client` job in hosted CI.
- Two faults the gate found, fixed with a failing test first:
  - SUBSCRIBE was confirmed before the other nodes routed its channels, so
    a PUBLISH made just after it elsewhere could go nowhere (the gap noted
    when the fan-out was built). A SUBSCRIBE whose names are not yet routed
    now waits for the fan-out's push to be acknowledged (or its two-second
    deadline), then runs again, as an EVALSHA waits for its script
    (PubSub::prepare, Fanout::prepare). Test:
    ClusterDatabase.APublishMadeAfterSubscribeIsConfirmedReachesTheSubscriberFromAnyNode,
    red on the old code (five of five publishes lost), green after.
  - mimir-node freed its agreement space while its database's agreements
    still held it, so every node read freed memory as it stopped (ASan, all
    three nodes). The database and its agreements now go first, after one
    posted turn on each io thread. Test:
    ClientShutdown.EveryNodeStoppedBySigtermExitsCleanly, red under ASan,
    green after.
- mimir-node `--init-state`: a cluster of several founders names each in
  every founder's genesis, so each id is made first. It makes the state and
  the id, prints `{"event":"initialised","id":"..."}`, and leaves a
  `never-started` marker: that state votes as new on its first start alone,
  the marker removed durably before the node can vote. Before this, a
  multi-founder cluster could not be started from the command line (a state
  with an id counted as restarted, and founders that all catch up first
  never vote). The four-node registrar migration needs it too.
- Gate on node-a (arm64), once: release 364 passed and the client gate 9 of
  9; ASan/UBSan 364 passed; TSan 364 passed; ASan/UBSan client gate 8 of 9.
  The one is a use-after-free inside Dannan 0.9.2 at a node's stop (a store
  completion reaching Core::note after ~Node), with a leak from the same
  lifetime fault: both Dannan's, fixed on its fix/agreement-lifetime for
  0.10.0 (evidence sent to Dannan). The release gate on 0.10.0 must be clean.
  Also on 2026-11-20:
  clang-tidy's bugprone-use-after-move over all 84 translation units and
  Mimir's headers found 0, and runs in CI as the `tidy` job, warnings as
  errors.

## 2026-11-20: One path: every write by agreement, on every node (the maintainer: no single-node case)

- The maintainer, 2026-11-20: "there shall be NO special case code for a single node."
  Built on `feature/one-path`, squashed onto develop.
- mimir-node: a lone node no longer votes at once after a restart; every
  node that restarts catches up first.
- `command::Agreements` gained change_keys (several keys at once) and
  several_keys(), the cluster's capability. cluster::Agreements answers
  false and refuses, until Dannan's atomic commit across replica sets
  (item 26); the database refuses a multi-key write with ruling 35's words
  where the cluster cannot take it. That is a capability of the cluster, not
  a node's.
- Database: agreements are required; the no-cluster execute path is gone.
  A write names its keys (names_locked):
  - MOVE's and COPY ... DB's other database;
  - every key of this node's view for FLUSHALL, FLUSHDB and SWAPDB;
  - an EXEC's queue and watches across SELECT;
  - a script's declared keys;
  - SORT ... STORE's pattern keys.
  It is speculated over a scratch keyspace per database holding only those
  keys (speculate_keys). db_locked and swap_locked answer the scratch while
  speculating. SORT without STORE runs on the view as a read.
- MIGRATE removes each moved key by a conditional agreement (only while it
  holds what moved), and answers once the removals are decided.
- Fixed on the way, each found by a test that now passes through agreement:
  - ZUNIONSTORE, ZINTERSTORE and ZDIFFSTORE named only their destination
    (the table now names their sources);
  - CLIENT REPLY OFF and SKIP did not silence a reply given later by
    agreement;
  - CLIENT UNBLOCK could not end a pop parked by agreement;
  - a transaction's reads were not tracked for its caller;
  - a woken pop on a key now of another type answered WRONGTYPE (it now
    waits on, and is retried only when a key it waits on is written again,
    by version);
  - a large hash, set or sorted set lost its SCAN numbers when a committed
    value was installed (each now adopts the numbers of the value it
    replaces, ruling 30);
  - restoring a key into a speculation announced it "new".
- Tests: every command test runs through agreement on an in-process cluster
  of one that commits several keys at once (`test/fixtures/
  local_agreements.h`; Bed drives it and reruns a postponed command). No
  test was deleted. Five script tests now declare the keys they write
  (ruling 36). Beds that waited for an immediate reply now wait for the
  agreement.
- Gate on node-c (-j1): release 363 passed; ASan 363 and TSan 363,
  no sanitizer report. Differential 233, unchanged in total. 163 replies now
  carry ruling 35's words (from 157), since the sorted-set STOREs now name
  all their keys and are refused as multi-key writes by mimir-node's
  cluster, instead of running wrongly on their destination alone.

## 2026-11-20: MIMIR NODES lists every node's client address (ruling 40)

- The first feature built on a branch (`feature/node-list`) and squashed
  onto develop, under the maintainer's rules of 2026-11-20.
- Each node advertises its name and where it takes clients in its Dannan
  record (advert `mimir.client`: name, host, port, TLS port). Space::
  client_addresses() reads every active node's, this one first; a peer's
  advert is untrusted bytes, and one that does not read is left out.
  mimir-node advertises the listening host, or, when that is a wildcard,
  the cluster's advertised host, or else the address peers dial.
- MIMIR NODES answers each node's id, name, host, port, tls-port and self.
  MIMIR HELP lists it. Every node answers the same list: no special node.
- Mimir's own commands and subcommands now have ACL rows (client|strict,
  mimir, mimir|help, mimir|nodes): a command with no row is never refused
  by ACL, so CLIENT STRICT could not be refused until now.
- Test: ClusterSpace.EveryNodeListsWhereEveryNodeTakesClients (three real
  nodes; the command's reply; an unknown subcommand; a user refused it).
- Ruling 42 (what Mimir calls itself) was checked: HELLO, INFO and
  SERVER_NAME already answer as it says. Nothing to change.
- Gate on node-c (-j1): release 363 passed; differential 233,
  unchanged. Before the squash, ASan and TSan once each: 363 passed under
  each, no sanitizer report.

## 2026-11-20: The varying differential count explained

- The maintainer (2026-11-20): flaky tests are not tolerated. NotificationsCollections
  differed by 29 or 30 replies from run to run. Five runs of that case
  alone, each on a fresh node, gave 29, 30, 29, 29, 30. The varying reply
  is `SPOP s`. In Valkey, `SMOVE s s2 b` leaves `s` holding only "c", so
  its pop is fixed. Mimir refuses that SMOVE (ruling 35), so `s` holds "b"
  and "c", and the pop picks at random (seeded by the operation id).
- A knock-on of a known refusal, not a defect. It goes when multi-key
  writes land (Dannan 0.10.0). No unit test varies.

## 2026-11-20: Pub/sub by prefix (the stack plan's item 7)

- `0ff90ef`. Each node subscribes on Dannan's `mimir.pubsub` notify channel
  by topic prefix instead of to everything:
  - a channel's or shard channel's prefix is its topic ("c:news",
    "s:news");
  - a pattern's is "c:" and its literal part before the first glob
    character ("news.*" gives "c:news.", "*" gives "c:").
- The node keeps a minimal set (no prefix that another covers), so a topic
  matches one subscription at most and is never delivered twice. Dannan
  also folds covered prefixes in its advert.
- PubSub::set_interest tells the fan-out, under the hub's lock, when a name
  gains its first subscriber or loses its last. The fan-out's lock comes
  after the hub's.
- The interest is pushed to every active peer at once (Dannan's subscribe
  with a deadline). A publish made on another node before the push arrives
  goes nowhere (at most once). Valkey's guarantee would need SUBSCRIBE's
  confirmation held until the push is acknowledged, as Lir holds SUBACK. Not
  done; recorded as a gap.
- Tests:
  - ClusterFanout.ANodeWantsThePrefixesItsSubscriptionsNeed;
  - ClusterDatabase.APublishAndANotificationReachEveryNodesSubscribers now
    publishes until heard, since interest is no longer everywhere at once.
- Gate on node-c (-j2): release 362 passed. The cluster and pub/sub
  tests were repeated three times, all passing, because the change is
  timing-sensitive. Differential: 234, matching an earlier run case for
  case (NotificationsCollections varies by one).

## 2026-11-20: Dannan 0.9.2, and the stack audits

- Pin moved from 0.9.1 to 0.9.2, so the stack is on one version. 0.9.2's
  fix is that a node now sends its record to each peer it meets first, so
  an advert set at start reaches peers met later (Mimir's `mimir` capability
  advert is one). The ABI is 0.9.0's. No command path changed, so the
  differential was not rerun. Gate on node-c (-j2, a full rebuild):
  release 361 passed.
- The maintainer asked the stack for two audits, negotiated through the stack's coordinating
  session (`../stack-coordinator/TODO/2026-11-20-cluster-stack-placement.md`):
  duplicated functionality (`TODO/2026-11-20-duplication-audit.md`) and
  special roles and nodes (`TODO/2026-11-20-no-special-node-audit.md`).
  Mimir's answers, given there:
  - catch-up, commit notices, exactly-once ids and ballot versions belong
    in Dannan's agreement;
  - an in-memory AcceptorStore goes in dannan::agree, and Mimir drops
    `mimir/cluster/store.*` when it lands;
  - SHA-1 belongs in Dannan's crypto;
  - pub/sub interest is Mimir subscribing by prefix on Dannan Channels;
  - Mimir needs no lock manager;
  - AUTH is throttled per client address, with the keyed bucket in Dannan;
  - the genesis set as every shard's replicas is the one special set, and
    keeping replica sets whole as nodes join and retire belongs in Dannan.
  Nothing moves until the plan converges and the maintainer decides.

## 2026-11-20: Stage 3: scripts and function libraries by agreement (ruling 39)

- `eb8eb94`. The cluster's own registers share database number 0xFFFF:
  "acl", "functions", and "script:<sha>".
- FUNCTION LOAD, DELETE, FLUSH and RESTORE run on a copy of the agreed
  libraries (none before the first), and the record is FUNCTION DUMP's
  payload of the result (Scripting::library_codes and replace_libraries,
  all or none). Every node's libraries become it at commit or notice.
- SCRIPT LOAD commits the body to its SHA's register. An EVAL's script is
  shared once per node in the background (no waiter).
- An EVALSHA whose SHA this node lacks is parked as postponed, reads that
  register at a majority, caches the body, and runs again. The session
  remembers the SHA so it looks only once. SCRIPT FLUSH clears this node's
  cache only, and a register last loaded before the flush is not brought
  back, so EVALSHA answers NOSCRIPT after a flush, as Valkey's does.
- Inside MULTI, FUNCTION's changes are refused in a cluster, as ACL's are.
- Tests: CommandAgreement.FunctionLibrariesChangeByAgreementAndReachEveryNode
  and ScriptsAreFoundAcrossTheCluster. The test fake counts the system
  registers' proposals apart from keys', so the older script tests still
  count only key proposals; the bed reruns a postponed command, as the
  connection does.
- Gate on node-c (-j2): release 361 passed. Differential, per
  case: 233 differing replies, unchanged.

## 2026-11-20: Stage 3: ACL users by agreement (ruling 27)

- `3dc0af4`. ACL SETUSER and DELUSER commit on one register of their own:
  database number 0xFFFF (no keyspace has it; there are at most 1024) and
  key "acl". Its record's payload is ACL LIST's lines, each length-prefixed
  (Acl::lines and Acl::replace_users, all or none).
- The change runs the ACL handler on a copy of the users as agreed, or,
  before the first change, as this node's settings seed them; meanwhile
  `acl_locked()` answers the copy and `sessions_locked()` none, so nothing
  is closed until the commit.
- On commit, and on each other node at its notice (or at catch-up), the
  node's users become the record (if newer), then it closes the
  connections of a user gone and the subscribers a narrowed user may no
  longer hear (`acl::refused_subscribers`, shared with the local path). The
  proposer's own connection, if closed, closes after its reply.
- Known gaps: inside MULTI they are refused in a cluster; nodes whose
  settings seed different users differ until the first change.
- Test: CommandAgreement.UsersChangeByAgreementAndReachEveryNode (a change
  committed and used here, the same users line for line on another node
  from the notice, a deleted user's connection closed there, a refused
  change and MULTI changing nothing).
- Gate on node-c (-j2): release 359 passed. Differential, per
  case: 233 differing replies; a first run showed 234, the extra one in
  NotificationsCollections, which varies from run to run.

## 2026-11-20: Stage 3: expiry by agreement

- `2d42f55`. When a node's view finds a key expired (a read, or active
  expiry), it announces "expired" to its own subscribers as before, in
  Valkey's order, and proposes the key's deletion: one proposal per key at
  a time, with no waiter.
- The deletion's change deletes only if the agreed record has expired by
  the proposal's issue time. A later expiry committed elsewhere wins: the
  change leaves the record alone, and its commit puts the key back in this
  node's view. The deletion counts as a write for WATCH (serial + 1) and is
  noted with its operation id, so a retry answers as the first attempt.
- A write that finds its key expired takes it out in its own agreement and
  proposes no separate deletion.
- A refused deletion leaves the record holding the key until a later write
  or expiry on some node finds it. Known edge: with clock skew, a node may
  announce "expired" for a key a later EXPIRE elsewhere then keeps.
- Tests: CommandAgreement.AnExpiredKeyIsDeletedByAgreement,
  AnExpiryGivenALaterOneElsewhereIsNotDeleted,
  AWriteToAnExpiredKeyTakesItOutItself; the bed can run on stepped wall
  time. They were written with the code, not run against the old code
  first.
- Gate on node-c (-j2): release 358 passed. Differential, per
  case: 233 differing replies, unchanged.

## 2026-11-20: Stage 3: strict reads (ruling 37)

- CLIENT STRICT ON|OFF (`fed764f`). On, a read that names keys, outside
  MULTI, reads each key from a majority (Agreements::read), installs what
  the majority holds into this node's view, then runs on it; without a
  majority it answers CLUSTERDOWN. A read naming no key (DBSIZE, SCAN) is
  served plain. CLIENT INFO and LIST show ` strict=1` only while it is on.
- Test: CommandAgreement.AStrictReadSeesWhatAMajorityHolds (a value
  committed elsewhere seen, several keys each read, refused without a
  majority, OFF again, a bad argument).
- `tools/differential.sh` (`17cf4d2`): the per-case differential, kept in
  the repository after the wipe took the build server's copy.
- The work tree was put back on node-c after the wipe: Dannan from
  `build/dannan-full-0.9.1.bundle`; liblua5.1-0-dev, lua-cjson-dev,
  lua-bitop-dev and valkey-server 8.1.1 installed (service disabled, a note
  on the board first).
- Gate on node-c (-j2): release 355 passed. Differential, per
  case: 233 differing replies, as before. The runner counts 157 replies
  carrying the ruling 35 refusal and 4 undeclared script keys; the rest
  follow from a refused setup command.

## 2026-11-19: Handoff, and the documents brought up to date

- Where it stands: `develop` at `903f59a`, pushed. Last gate, 2026-11-18 on
  node-a: release 354 passed; the per-case differential shows 233
  or 234 differences, all from rulings 35 and 36 and cases whose setup used
  a refused command. Hosted CI last read green at `494ff46`.
- Not landed: strict reads (ruling 37, CLIENT STRICT ON|OFF) are written
  and in the working tree, neither built nor tested. `ACTIVE.md`, "Resume
  here", lists the files and what is owed.
- Rulings this session: 32 (plain reads serve the last value known
  committed), 33 (keyspace-wide commands are cluster-wide), 34 (a lone node
  is a cluster of one), 35 (multi-key writes refused until Dannan 0.10.0),
  36 (a script writes only the key it declares), 37 (CLIENT STRICT). Hosted
  CI's sanitizer jobs were removed at the maintainer's word.
- The build servers were wiped to bare OS on 2026-11-18 (the maintainer, through the stack's coordinating
  session). mimir.service was kept and checked on all four afterwards:
  active, no restart, every library found, NOAUTH to an unauthenticated
  PING. Its dependency list given before the wipe left out the four Lua
  runtime libraries; the service failed on node-d until the stack's coordinating
  session reinstalled them. The list in `ACTIVE.md` is now complete.
  `/root/mimir-work` went, with the build trees and the per-case
  differential's runner.
- Documents: `ACTIVE.md` rewritten as the plan and the resume note; its
  history of the Dannan 0.9.0 reviews moved to the entry below; the design's
  stale statements corrected against the rulings; `README.md`,
  `CONTRIBUTING.md` and `CLAUDE.md` brought up to stage 3. No code changed,
  and nothing was built.

## 2026-11-16 to 2026-11-17: The Dannan 0.9.0 reviews

Moved from `ACTIVE.md` on 2026-11-19. What Mimir asked of Dannan's agreement
while it was built, and what Dannan took. The designs are in `../dannan/TODO/`.

- **Reconfiguration** (2026-11-15, the maintainer approved): agreement records are per
  slot and a change's names share one slot. change(), read(), forget() and
  catch_up() take the slot from the caller; with transfer(), settle, a
  slot-table fingerprint per request and hint(space, slot).
- **Value-less prepare** (Dannan `058a568`): Mimir chose value-less
  prepares, the reduction deciding from summaries and fetching only diverged
  names, over bringing every value back into prepares. A summary per name,
  64 bytes; value() may stay bytes (DUMP form). Dannan took all five points
  (`930b088`). The fetch answer carries `past`, and a store may always
  answer whole.
- **Deltas in keep()** (Dannan `ca7ad31`): deltas go into keep() (Held
  carries delta and base; Kept{kept, need_whole}), not a separate apply().
  Mimir's four points, taken: nothing is kept when need_whole is non-empty;
  a keep() already at the new ballot is not applied again; deltas and
  ballots are kept in one append; a delta the value cannot take answers
  need_whole.
- **The final AcceptorStore** (Dannan `1c624d3`): load(slot, names, every,
  values, done); keep(slot, held, done(Kept)); value(slot, name, ballot,
  since, done(optional<Fetched{bytes, past}>)). On cost, Mimir asked for a
  local-holder change, since a whole-bytes Change makes an agreement write
  to a large collection O(n) at the proposer. The maintainer moved it into 0.9.0; a
  fetch prefers self.
- **change_deltas**: DeltaChange(span<const Base>) -> Deltas. Mimir's three
  asks, taken: Deltas can decline (why "declined"); it carries the summary
  each delta yields, and a name with no summary takes no fast path;
  DeltaChange runs on the agreement's strand with no lock held. An identity
  change() catches up need_whole acceptors.
- **The agreement review** (Dannan `0702313`, which found a change can be
  applied twice and a multi-name change half taken). Mimir's answer: every
  change is repeatable through its own operation id and the recorded reply
  kept in the value; the reduction takes only merge ops; multi-name changes
  wait for the atomic commit, in a slot as across slots. Taken on Dannan's
  develop (`ea84a31`): change(), change_deltas() and forget() refuse more
  than one name; ancestry is optional, and Mimir keeps none; a repeatable
  change is re-run on the retry's own base.
- **The simulation seam** (Dannan `d50bb67`, `ccbe3f1`): the call seam
  suits Mimir, whose actors will drive Database::execute directly, its RESP
  listener and MIGRATE staying outside the world. Asked for and built:
  SimNodes(world, n, faults, skew_ms, drift_ppm); restart(i, Wipe::store |
  Wipe::identity | Wipe::nothing); SimNetwork::partition and heal();
  SimNodes::host(i, node, lost), where Mimir serves its space. The example
  is `SimNodes.AgreementOverRealMembershipStaysLinearizableUnderFaults`.
- **The 0.9.0 cut** (2026-11-17, develop `df4b2d8`, main `59b7abc`): Mimir
  agreed that the atomic commit across sets, the peer-witnessed high-water
  mark and the exported fuzz harness wait for 0.10.0, and uses neither
  DTLS/UDP nor loader promotion. Confirmed in the tag: change_deltas, the
  final AcceptorStore, the sim fixtures exported for linking
  (`dannan::sim_checkers`, headers under `dannan/test/fixtures/sim/`), and
  max_slots 8192.
- **The atomic commit across slots**: Mimir's proposal is
  `TODO/2026-11-15-cross-slot-commit-proposal.md`, reviewed by Kvasir, in
  Dannan's plan for 0.10.0.

## 2026-11-18: A node's own expiries and misses stay its own

- Found reading the fan-out: every node's view raises "expired" (lazy and
  active expiry) and "keymiss" for itself. Carried to every node, a
  subscriber would have heard one expiry once per node.
- Database::publish_events now delivers those two to this node's
  subscribers only (PubSub::deliver). A write's events are still raised by
  the committing node and carried everywhere.
- Test: ClusterDatabase.AnExpiryIsHeardOnceWhereverItIsFound (three nodes
  each find the key expired; a subscriber on one hears it once).
- Gate on node-a (-j1): release 354 passed. The test was not first
  run against the old code: the fault was found by reading.

## 2026-11-18: Stage 3, step 6 (first part): catch-up after a restart

- A member of a cluster of more than one that restarts without its
  acceptor state (in memory until Dagda) catches up before it votes, by
  cluster::Agreements::recover().
  - For each shard it asks a ready peer for the names held there: a new
    user type, 601 `mimir.shard_names`, paged at 1000 names, refused by a
    node still catching up itself.
  - Dannan's catch_up() then reads them at a majority and installs them.
  - Last, it fills its database's view from what it holds (by the commit
    hook, at each record's accepted ballot) and is set ready.
  - A shard that cannot be caught up yet is retried a second later, with
    the next peer.
- mimir-node runs it at start when its acceptors are not ready, and says
  `{"event":"caught_up"}`.
- Store::held(slot) lists a shard's names with their states.
- Test: ClusterDatabase.ANodeRestartedWithoutItsStateCatchesUpBeforeItVotes
  (20 keys written, one of three nodes restarted from its state directory
  with a new epoch: it does not vote, it catches up, serves every key, and
  takes writes again).
- Gate on node-a (-j1): release 353 passed; differential 234 (from
  233, within one run's variation; nothing in the command path changed).

## 2026-11-17: Stage 3, step 8d: pub/sub across the cluster

- `mimir/cluster/fanout.{h,cpp}`: Fanout opens Dannan's notify channel
  `mimir.pubsub` and subscribes this node to every topic.
  - PubSub hands it every local publication: PUBLISH, SPUBLISH, and
    keyspace notifications.
  - Other nodes deliver each to their own subscribers through
    PubSub::deliver, without carrying it on, and skip their own.
  - Each notification is raised once, by the committing node, under its
    own notify-keyspace-events.
- PubSub: publish/spublish deliver locally, then hand the fan-out the
  message once its lock is released. set_fanout and deliver were added.
- Per-channel interest (rather than every topic everywhere) is a later
  refinement.
- Test: ClusterDatabase.APublishAndANotificationReachEveryNodesSubscribers
  (three real nodes).
- Gate on node-a (-j2): release 352 passed; the per-case
  differential shows 233 differences.

## 2026-11-17: Stage 3, step 8c: scripts by agreement

- EVAL, EVALSHA and FCALL that declare one key (or the same key more than
  once) are proposed whole. The script runs speculatively against that key
  alone; a command inside it naming another key or database is refused
  ("names another").
- A script that declares no key runs here, on this node's committed view,
  and may only read. A keyed write inside it is refused ("must declare
  it").
- A script declaring several keys is refused (ruling 35).
- Known gaps:
  - a script that writes a key it did not declare is refused, where Valkey
    on one server runs it (Valkey's documentation asks scripts to declare
    every key);
  - a script that only reads, but declares its key, still counts as a write
    for WATCH;
  - SCRIPT LOAD and FUNCTION LOAD stay node-local, so an EVALSHA on another
    node may answer NOSCRIPT.
- Tests: CommandAgreement covers a script committed on its one key,
  another key refused inside it, several keys refused, and a script with no
  key reading here and refused a write.
- Gate on node-a (-j2): release 351 passed. The per-case
  differential shows 234 differences (from 347).
  - 143 are ruling 35 refusals.
  - 4 are undeclared-key script writes, as above.
  - The rest are knock-ons of those: a case's setup MSET, STORE, RENAME or
    BITOP was refused.

## 2026-11-17: Stage 3, step 8b: blocking pops by agreement

- A blocking write on one key is proposed like any write: BLPOP, BRPOP,
  BZPOPMIN/MAX, BLMPOP and BZMPOP with one key, and XREADGROUP on one
  stream.
- If its attempt finds nothing, the record is left as it was (nothing is
  noted), and the connection parks on the key with the command's own
  timeout. The timeout is read from its arguments; a bad one is refused
  before anything is proposed.
- A commit or notice that writes the key proposes the oldest parked pop
  again, under a fresh operation id, one at a time per key, so the order
  holds. A pop that finds nothing again goes back to waiting.
- A timeout during an attempt waits for its outcome: a popped element is
  delivered, and nothing found answers the timeout's reply.
- A connection that closes mid-attempt leaves the attempt to finish,
  answering nobody.
- CLIENT UNBLOCK leaves agreement waits alone.
- Inside MULTI a blocking command does not wait, as in Valkey.
- Blocking pops over several keys stay refused (ruling 35).
- Found by the differential: the first cut read the timeout from a run
  against an empty keyspace, where XREADGROUP fails with NOGROUP. It is now
  parsed from the arguments.
- Tests: CommandAgreement covers a pop served at once, a pop waiting for
  another connection's write, a timeout during an attempt waiting for the
  outcome, a parked pop timing out, and several keys refused.
- Gate on node-a (-j2): release 350 passed. The per-case
  differential shows 347 differences (from 376): 142 ruling 35, 112 step 8
  (scripts), and the rest their knock-ons.

## 2026-11-17: Stage 3, step 8a: transactions and WATCH over one key

- The record carries `serial`, the count of writes committed to the key.
  An error or an aborted EXEC does not count.
- WATCH in a cluster reads each key's record strictly (Agreements::read, a
  majority) and keeps its serial on the session (`watched_serials`);
  the connection waits for it.
- An EXEC whose writes and watches all name one key is proposed whole.
  - Its speculation runs the queue against the scratch keyspace: run_locked
    and look_up_keys use it, and publish_events, touch, track_reads and
    feed_monitors hold back.
  - The watch check compares the serials inside the agreed change, so an
    EXEC never commits over a write it did not see.
  - The connection's transaction ends when it is proposed.
- An EXEC that only reads runs locally.
- An EXEC naming several keys (or watching another), or one queuing a
  blocking command or a writing script, is refused.
- A result now says whether the write ran: a commit touches its key's
  watchers, trackers and waiters only if it did.
- Tests: CommandAgreement covers a transaction over one key committed whole
  (one proposal), a WATCH aborting after a write elsewhere, a WATCH letting
  the EXEC commit, and several keys refused.
- Gate on node-a (-j2; node-d went down at 22:37Z): release 346
  passed. The per-case differential shows 376 differences (from 380): 136
  ruling 35, 137 step 8 (blocking pops, scripts), and the rest their
  knock-ons.

## 2026-11-17: Stage 3, step 4: commit notices (ruling 32)

- cluster::Agreements sends a commit notice after each commit to the set's
  other active nodes (user type 600 `mimir.commit_notice`, registered before
  the node starts). It carries the database, the key, the version (the
  committing ballot as 40 bytes that order as ballots do) and the record
  when it is at most 64 KiB. The notice is best effort, and a lost one
  leaves a replica stale (ruling 5). The handler decodes untrusted bytes
  with bounds.
- Agreements::Outcome carries the version; Agreements::on_committed hands
  notices to the database.
- Database keeps per key the version its view holds. A commit, its own or
  a notice, is installed only if it is newer, so it is never older than
  what is held and never undone. A notice touches watchers, trackers and
  waiters as a local write does.
- Tests:
  - CommandAgreement: a notice served, an older notice ignored, a notice
    breaking WATCH;
  - ClusterDatabase, three real nodes on loopback with Databases: a write on
    one is read on the others, and 30 concurrent INCRs from all three apply
    once each, with 30 distinct replies.
- Gate on node-d (-j2): release 342 passed. The per-case
  differential shows 380 differences, all of step 3's kinds (from 381).

## 2026-11-17: Dannan 0.9.1

- Pin moved from 0.9.0 to 0.9.1: an advert change is now stamped above
  every copy of the node record already handed out (Lir's finding). Mimir's
  `mimir` capability advert relies on that.
- Gate on node-d (-j1): release 337 passed on 0.9.1. No command path
  changed, so the differential was not rerun.

## 2026-11-17: Stage 3, step 3: writes by agreement

- `mimir/command/agreements.h` is the Agreements interface the database
  proposes through; `mimir/cluster/agreements.{h,cpp}` implements it on
  Dannan's change(). Its operation ids are the node, the epoch and a count;
  every change is repeatable; the replicas are the genesis set for now.
- Database (DatabaseSettings::agreements):
  - A write naming one key parks its connection and is proposed.
  - The Change runs the command speculatively on a scratch keyspace
    restored from the record. Its clock is fixed at the issue time and its
    random source is seeded from the operation id, so attempts agree.
  - Notifications are captured into the result, not published.
  - An operation already applied answers its recorded result.
  - On commit, the record is installed into the live keyspace (this node's
    committed view), and touch, the notifications, invalidations and the
    wake follow. Unknown outcomes are proposed again until 15 s;
    refusals answer -CLUSTERDOWN.
  - Ruling 35: writes of several keys (MSET, RENAME, MOVE, COPY, SWAPDB,
    the flushes, the STOREs) are refused. Blocking commands, EVAL, EVALSHA
    and FCALL, and an EXEC with queued writes are refused until step 8.
  - CLIENT UNBLOCK leaves a proposal alone.
- mimir-node gives the database its Agreements, so a lone node writes
  through agreement too (ruling 34).
- Found by the differential through agreement, and fixed:
  - an "expired" was announced twice (now once, by the live keyspace, when
    the write looks its key up);
  - a restored stream started a new node instead of filling its last one,
    which changed approximate XTRIM (rdb restore; test
    KeyspaceRdb.ARestoredStreamFillsItsLastNode).
- Tests: CommandAgreement (8), with a register stand-in that can lose
  answers and refuse.
- Gate on node-d (-j1): release 337 passed.
- Differential through a lone node, each case on a fresh node (FLUSHALL is
  refused): 381 differing commands.
  - 135 are ruling 35 refusals, and 141 are step 8 refusals.
  - 105 follow from those refusals; each was read, and each depends on a
    refused setup command (MSET, a STORE, BITOP, SMOVE, EXEC or EVAL).
  - No other difference.
  - Known gap: Mimir's DUMP writes no deleted stream entries, so a stream
    whose last node had entries deleted refills it more than Valkey would.

## 2026-11-17: Stage 3, step 2: the node

- `mimir/cluster/space.{h,cpp}`: Space advertises `mimir`, serves the space
  from Store on Dannan's agreement, and founds every shard on the genesis set
  (found()). The shard count is the agreement table's slot count.
- `mimir-node` is a dannan::Node (ruling 34). Its settings are
  `cluster.{key,state,listen,port,advertise,bootstrap,genesis,shards,name,domain}`;
  the cluster port defaults to 16379 and the shard count to 256.
  - Without a state directory, the node is a throwaway cluster of one: a
    fresh key, a temporary state directory removed at exit, and the cluster
    port on loopback.
  - Without `genesis` or bootstrap peers, the node founds alone.
  - Its acceptors vote at once when its state is new, or when it is alone.
    A restarted member of a larger cluster waits for catch-up (step 6), and
    warns.
  - The io runs on two threads, and the node is stopped and destroyed while
    they still run.
  - The "listening" event now carries the node's id and cluster port, and
    "founded" is reported.
- Tests: ClusterSpace, one real node and three on loopback: they found, and
  agree from any node.
- Gate on node-d (-j1): release 328 passed; differential 33 of 33
  through the new node, which founded and stopped cleanly, leaving no
  temporary state. The registrar service was untouched. Hosted CI green at
  step 1 (`742bfe6`).

## 2026-11-17: Stage 3, step 1: the register and the acceptor store

- `mimir/cluster/register.{h,cpp}`:
  - a register's name is the database (two bytes) then the key;
  - a key's shard is its Valkey slot mapped onto the shard count in
    contiguous ranges, so a hash tag shares a shard;
  - the record (the DUMP payload, absolute expiry, and recent applied
    operations with their replies) is encoded with Dannan's codec and
    decoded as untrusted input;
  - an applied operation ages out at 120 s past a later one's issue time,
    and a write is refused rather than evict a live id (at most 1024);
  - the summary is SHA-256.
- `mimir/cluster/store.{h,cpp}`: Store, Dannan's AcceptorStore in memory.
  - Every completion is posted. load() can leave values out, and keep() is
    all or nothing.
  - Deltas are asked for whole until step 7, and value() answers by exact
    ballot.
  - Not ready until caught up, unless built ready.
- Tests: ClusterRegister (9) and ClusterStore (7, against real Dannan
  Agreements wired in process).
- Gate on node-d (-j1): release 326 passed (310 plus 16). No command
  path changed, so the differential was not rerun.

## 2026-11-17: Dannan 0.9.0

- Pin moved from 0.8.5 to 0.9.0: agreement (CASPaxos per slot,
  reconfiguration, fast path, value-less prepare, deltas, change_deltas),
  the simulation harness and its checkers, and the hybrid clock. Mimir
  compiled against it unchanged, since nothing of Mimir uses agreement yet.
- Gate on node-d (-j1, shared with Lugh): release 310 passed;
  differential 33 of 33, its node stopped by PID, node-d's service
  untouched.
- Reviews given to Dannan before the tag (recorded in ACTIVE.md):
  - value-less prepare and `past`;
  - deltas in keep();
  - the final AcceptorStore;
  - change_deltas (decline, summaries);
  - the applied-twice and half-taken findings (Mimir's changes are
    repeatable by operation id; multi-name changes go through item 7);
  - the simulation seam and Wipe::store;
  - the clock's ceiling without custody.

## 2026-11-16: Dannan 0.8.5

- Pin moved from 0.8.4 to 0.8.5 (ABI kept; a shared sign-in back-off, and a
  fix for a node destroyed after its io stopped; nothing Mimir uses).
- Gate on node-d: release 310 passed on Dannan 0.8.5; differential
  33 of 33, its node stopped by PID, node-d's service untouched.

## 2026-11-16: Dannan 0.8.4

- Pin moved from 0.8.3 to 0.8.4 (Dannan: 0.8.0's ABI kept; StartTLS without
  an answer, a stoppable change wait, a deferred-answer fix; nothing Mimir
  needs). The tag reached the build servers' Dannan checkouts by bundle (no GitHub
  credentials there), working trees untouched.
- Gate on node-d (`-j1`, beside Lir's build): release 310 passed,
  built on Dannan 0.8.4 (`_deps/dannan-src` describes 0.8.4); differential
  33 of 33.

## 2026-11-16: hosted CI back, and its two findings

- The repository public, GitHub runs the jobs again (they had stopped on a
  billing hold). The first runs found two faults the build servers' GCC gate cannot:
  clang's thread-safety analysis, a tracking lambda reading `_current`
  without the lock in view; ASan, the ACL test fixture welcoming a session
  then returning it by copy, so the database held a dead frame's address
  (production unaffected: a connection's session never moves). Fixed in
  `eb17618`; hosted CI green on all seven jobs there.

## 2026-11-16: MIGRATE (ruling 31)

- As Valkey 8.1.1 answers it (probed between two Valkeys): one key or KEYS,
  COPY, REPLACE, AUTH and AUTH2, NOKEY, the target's refusal relayed ("ERR
  Target instance replied with error: ..."), IOERR for a target that cannot
  be reached or does not answer in time, and Valkey's argument errors.
- Off the database's lock, unlike Valkey's, which stops every client while it
  talks to the target: the keys are read (DUMP and remaining life) under the
  lock, the connection parks with its pipeline behind it while it talks to
  the target through Dannan's StreamConnector (AUTH, SELECT, RESTORE per
  key, one write, replies read with a bounded reader), and the database then
  removes what the target took. A key changed meanwhile is kept and the reply
  says so, which Valkey, stopping the world, cannot meet. In a transaction or
  a script it is refused (it would have to hold every client).
- `mimir/resp/reply_reader`: a bounded reader of another server's replies,
  with its fuzz target (`resp_reply_fuzz`).
- Server takes the io context for its outbound connections.
- Checked live both ways with Valkey 8.1.1: Mimir to Valkey and Valkey to
  Mimir, lists, hashes, sets, sorted sets and a life, each restored whole.
- Gate on node-a: release 310 passed (3 new); differential 33 of 33;
  `resp_reply_fuzz` (clang 19, fuzzer and undefined: ASan cannot start on
  node-a's 39-bit address space) 12.5 million runs in 60 s, nothing found.

## 2026-11-16: ruling 31, Valkey's persistence and replication commands

- SHUTDOWN stops the node gracefully (its options parsed as Valkey's; no
  reply, the connection closed; ABORT finds no shutdown in progress); SAVE,
  BGSAVE and BGREWRITEAOF refused, persistence not available until Dagda;
  REPLICAOF, SLAVEOF, SYNC, PSYNC, REPLCONF and FAILOVER refused, Mimir
  replicating through its own cluster (REPLICAOF NO ONE answers OK);
  RESTORE-ASKING is RESTORE. Commands Valkey marks no_multi are refused
  inside MULTI. MIGRATE is owed.
- mimir-node: `notify.keyspace_events` (Valkey's letters) at start, for the
  registrar's readers; `tools/deploy/` holds the service unit and the
  registrar's configuration (users stay in secrets.yaml, never here).
- node-d hung (another session's sanitizer build); the gate ran on
  node-a, whose build tree is now `/root/mimir-work/mimir/build-ci`.
  The ACL table regenerated there from mimir-node's own COMMAND LIST: eleven
  rows added, the rest unchanged.
- Gate on node-a: release 307 passed (2 new); differential 33 of 33.

## 2026-11-16: client-side caching (CLIENT TRACKING)

- As Valkey 8 documents it and 8.1.1 answers it: a read-only command's keys
  (by Valkey's key specs) are remembered for a tracking connection, and a
  change to one (a write naming it, expiry, a flush) tells it once, then
  forgets; its own changes after its reply. BCAST by prefix (one message a
  prefix, prefixes in order), OPTIN and OPTOUT with CLIENT CACHING (for the
  next command, through a transaction), NOLOOP, REDIRECT (RESP2 through a
  subscribed connection as `__redis__:invalidate` messages), a broken
  redirection told and flagged; TRACKINGINFO, GETREDIR, and every refusal in
  Valkey's words. Transactions' and scripts' reads and writes count for their
  caller; RESET ends tracking.
- Mimir invalidates on any write command naming a key, where Valkey does on a
  real change: a write that changes nothing (SET NX refused) tells readers
  too. Harmless to a cache, and stated.
- The raw-byte probe of Valkey (36 exchanges) run against mimir-node: equal
  but for the server's name and client ids.
- Gate on node-d: release 305 passed (7 new); differential 33 of 33.

## 2026-11-16: CLIENT PAUSE and UNPAUSE

- As Valkey 8.1.1 behaves (probed by timing each command under a pause): WRITE
  holds what writes or may replicate (SET, PUBLISH, EVAL, PFCOUNT, an EXEC
  whose queue writes), ALL holds everything, UNPAUSE included; a later pause
  keeps the later end and the stricter mode; active expiry stops meanwhile.
- A held command parks unrun (a wait with no reply, not a blocked command, so
  CLIENT UNBLOCK does not end it); when the pause ends or is lifted, its
  connection runs it again.
- The same timing probe run against mimir-node matched Valkey's on every line.
- The differential's RESTORE case compared an exact PTTL across the two
  servers, which raced the clock under load (one failure, 5000 against 4999);
  it compares TTL now.
- Gate on node-d: release 298 passed (2 new); differential 33 of 33.

## 2026-11-15: the rest of Valkey's command list, as a standalone Valkey answers it

- Valkey 8.1.1's COMMAND LIST (379 commands and subcommands) checked against
  mimir-node: what it called unknown is now answered.
- HELP for every container, Valkey's text (`mimir/command/help.cpp`).
  CLUSTER and ASKING as a standalone Valkey refuses them; READONLY and
  READWRITE; DEBUG, MODULE LOAD and UNLOAD refused as by default; MODULE LIST;
  PFSELFTEST; LATENCY and COMMANDLOG (8.1) with nothing sampled; MEMORY PURGE
  and MALLOC-STATS; SCRIPT SHOW and DEBUG NO; LOLWUT, Mimir's own.
- COMMAND GETKEYS and GETKEYSANDFLAGS from the key-spec table, regenerated to
  carry Valkey's full flags. COMMAND DOCS answers no documentation: Valkey's
  documentation is its text, not copied.
- CLIENT REPLY ON/OFF/SKIP, CLIENT UNBLOCK (TIMEOUT or ERROR), CAPA, GETREDIR
  and TRACKINGINFO (tracking off), IMPORT-SOURCE, and USER on LIST and KILL.
- MONITOR: every command run is pushed in Valkey's form, scripts' as "lua";
  administrative and skip_monitor commands are not, and AUTH, HELLO's AUTH
  and ACL SETUSER's rules are shown "(redacted)".
- Still owed: CLIENT PAUSE and UNPAUSE, CLIENT TRACKING and CACHING (client-
  side caching), MEMORY STATS, PFDEBUG; Valkey's persistence and replication
  commands wait on the maintainer (ACTIVE.md).
- Gate on node-d: release 296 passed (11 new); differential 33 of 33
  (the new `Differential.Introspection`), passed on its first run.

## 2026-11-15: HSCAN, SSCAN and ZSCAN page large collections (ruling 30)

- `mimir/keyspace/scan_order.h`: every hash field, set member and sorted-set
  member is numbered as it is added; a cursor is the number to go on from, so
  an element present for the whole scan is returned exactly once (Valkey
  promises at least once). The number-to-element index is built the first
  time a collection is paged and kept from then on.
- One page, cursor 0, for what Valkey keeps compact (a hash or sorted set of
  at most 128 entries, an intset or listpack set), so the differential's
  replies are unchanged; larger ones a page at a time, COUNT (default 10) a
  bound on each.
- Gate on node-d: release 285 passed (8 new); differential 32 of 32.

## 2026-11-15: README after Lir's; rulings 29 and 30; the remote public

- README rewritten in Lir's shape (why Mimir exists, what it does, the stack,
  how to use it, layout, status). The maintainer made the remote public.
- Ruling 29: MSET and DEL over several slots commit through the atomic commit
  across slots. Ruling 30: SCAN paging, above. The cross-slot proposal sent to
  Dannan and Kvasir, Kvasir's review taken, noted in Dannan's plan (item 7).

## 2026-11-15: ACL and AUTH (rulings 12, 27, 28)

- `mimir/command/acl`: Valkey's users, passwords as SHA-256 (Dannan's), the
  root selector and those in parentheses, every SETUSER rule with Valkey's
  merging (a key pattern's flags join in place; a later command or category
  rule replaces earlier ones for it and its subcommands), ACL LIST's and
  GETUSER's descriptions, and Valkey's refusal words. All or none per SETUSER.
- Keys are checked by Valkey's own key specifications, taken from Valkey
  8.1.1's COMMAND INFO into `acl_table.inc` with each command's categories
  (also COMMAND INFO's categories now); SET, BITFIELD, SORT and SORT_RO by
  Valkey's getkeys procedures. The plan's "readonly R, write W" was wrong
  (probe: COPY needs R on its source, W on its destination; SET without GET
  only W; INCR both).
- Checks in Valkey's order: unknown and arity, NOAUTH, a transaction's own
  refusals, then ACL (command, keys, channels; the most relevant refusal over
  selectors), before queueing in MULTI; EXEC checks each again; each
  `redis.call` is checked as the caller ("ERR ACL failure in script: ...").
  ACL LOG groups as Valkey's does (ten newest, a minute).
- AUTH and HELLO's AUTH; ruling 28: refused on a plaintext connection unless
  `auth.plaintext`. RESET returns to the default user. DELUSER closes the
  user's connections; SETUSER closes subscribers whose channels it revokes.
  CLIENT LIST's `user=` and `cmd=` (the full name, "client|list", as Valkey).
- Ruling 27 at one node: users seeded from `acl.users` (ACL-file lines, or
  `--user`). The parser's unauthenticated bounds are now applied.
- The differential's first run found one difference (EXEC's words for a
  command whose permissions changed after queueing), fixed.
- Gate on node-d: release 277 passed (20 new); differential 32 of 32
  (the new `Differential.Acl`, mimir-node run with `--auth-plaintext`).

## 2026-11-15: session handoff

- Landed this session (each entry below has its gate): scripting with
  Valkey's libraries and sandbox, FUNCTION, keyspace notifications, DUMP and
  RESTORE, a fuzz-found parser defect, hosted CI's leak and clang findings,
  SORT, GEO, LCS. Rulings 24 to 28 recorded.
- Final gate: release 257 passed; differential 31 of 31; hosted CI green on
  all seven jobs at `d4f18e9`. `develop` at `d0766f5`, pushed.
- Stopped before ACL; its preparation is in ACTIVE.md. No claims held.

## 2026-11-15: LCS

- LCS with LEN, IDX, MINMATCHLEN and WITHMATCHLEN, the table walked back
  from the end as Valkey walks it, so IDX's ranges and their order match;
  the transient table bounded by proto-max-bulk-len as Valkey bounds it.
- Gate on node-d: release 257 passed; differential 31 of 31.

## 2026-11-15: the GEO commands

- GEOADD (ZADD over geohashes), GEODIST, GEOHASH, GEOPOS, GEORADIUS and
  GEORADIUSBYMEMBER with their _RO forms, GEOSEARCH and GEOSEARCHSTORE.
  `mimir/keyspace/geo`: Valkey's geohash (52-bit interleave over the Web
  Mercator latitude range), its sphere and haversine, GEOHASH's re-encoding
  over the standard range, and its search: the step estimated from the
  radius, the nine cells in Valkey's order with the useless ones left out,
  each read in score order, so an unsorted answer and COUNT ANY match too.
- The gate: Valkey's documented examples as unit tests; a differential of
  about seventy cases (positions, geohashes and distances near the poles and
  the date line, unsorted, sorted and counted searches by radius and box,
  STORE and STOREDIST, and the errors in Valkey's order) passed on its first
  run.
- Gate on node-d: release 256 passed; differential 30 of 30.

## 2026-11-15: SORT and SORT_RO

- Numbers or ALPHA, DESC, LIMIT, BY (a key's value or "->" a hash field; no
  '*' sorts nothing), GET ("#" the element), STORE into a list with the
  "sortstore" notification. A set left unsorted is sorted anyway into STORE
  or in a script (Valkey's rule for determinism; scripts' sessions say so).
  Ties broken as Valkey breaks them; a stable sort where Valkey's is not.
- The differential gate's findings, matched: DESC reverses an unsorted list
  whole. Found: Valkey's ALPHA collates by its environment's locale (a UTF-8
  locale ignores '-'), so its order differs between deployments; Mimir's is
  byte order, Valkey's under LC_ALL=C, which the gate now runs it under.
- Gate on node-d: release 252 passed; differential 29 of 29.

## 2026-11-15: hosted CI's findings: a connection leak and a clang error

- Hosted CI had failed its clang and asan jobs since the server commands step
  (missed: superseded runs were cancelled and the completed ones not read).
  clang: Database::random()'s thread-safety (fixed in 27669da). asan:
  LeakSanitizer found that a connection and its stream hold each other until
  the stream finishes, so one still open when the executor stops is never
  freed. The server now tracks its open streams and `close_all()` closes them;
  the test bed and mimir-node's shutdown close all and let them finish (two
  seconds at most in the node) before stopping. A test holds that close_all
  finishes every connection.
- Gate on node-d: release 248 passed; differential 28 of 28. Hosted CI
  to confirm the asan and clang jobs.

## 2026-11-15: a parser defect the fuzz target found; fuzzing on the build servers

- The RESP request parser's fuzz target, run on node-a for the first
  time, found that an inline command was not held to `max_arguments` (a line
  of control bytes split into more words than the limit), though arrays
  were. Shown by a failing test first, then fixed: an inline command over the
  count is refused with the array's words. Bounded in production by the
  64 KB inline line, but a broken contract. The crash input passes now, and
  12 million fresh inputs ran clean; the RDB reader's target ran 9 million.
- AddressSanitizer cannot start on the build servers' 39-bit address space, so the fuzz
  targets' sanitizers are a setting (`MIMIR_FUZZ_SANITIZERS`, default with
  ASan; "fuzzer,undefined" on the build servers). clang and libFuzzer are installed on
  node-a (note posted). Two clang-only warnings fixed: Database::
  random()'s thread-safety and an unused constant.
- Gate on node-a: release 247 passed; differential 28 of 28.

## 2026-11-15: DUMP and RESTORE (and FUNCTION DUMP and RESTORE)

- `mimir/keyspace/rdb`: Valkey's RDB encoding of one value, version 11, with
  CRC-64 (Jones) and LZF written here (no dependency). Mimir writes each
  value in the encoding Valkey would hold it in, byte for byte where Valkey's
  is deterministic: integers, LZF strings, listpacks, intsets, sorted sets'
  skiplists, quicklist nodes of 8 KB, streams' node listpacks with groups,
  pending entries and consumers. It reads every encoding Valkey 8 reads, the
  ziplist ones of older payloads included; what it reads is untrusted, every
  length checked, and anything that does not parse refused ("Bad data
  format"). A libFuzzer target (`rdb_restore_fuzz`) holds that a value read
  dumps and reads back as itself.
- RESTORE with REPLACE, ABSTTL, IDLETIME and FREQ, its errors in Valkey's
  order, and the "restore" notification. FUNCTION DUMP, and FUNCTION RESTORE
  with APPEND, REPLACE and FLUSH, loaded first into a fresh interpreter so a
  payload that does not load or conflicts changes nothing.
- The gate: Valkey 8.1.1's own payloads as the unit tests' expected bytes
  (every one matched); DUMP compared byte for byte for deterministic values;
  hash tables, skiplists, quicklists and a stream with a group each restored
  from one server into the other and compared by reads both ways.
- Gate on node-a: release 246 passed; differential 28 of 28.

## 2026-11-15: keyspace notifications

- notify-keyspace-events with Valkey's classes, its error for a bad one and
  its order for CONFIG GET ('A', then K, E, m); events published on
  __keyspace@<db>__ and __keyevent@<db>__ once each command ends, inside
  EXEC and scripts too, and after active expiry.
- Every write command announces what Valkey announces, in Valkey's order (the
  push before the pop for LMOVE, an emptied key's "del" last, MOVE and COPY
  ... DB in their target database). The keyspace tells of every expired key it
  removes, however found, and of every key that comes to be ("new"); a read
  looks its keys up first, so a missing one is a "keymiss" and an expired one
  is announced, as Valkey's lookups do. SWAPDB rebinds each keyspace to its
  new number.
- The gate is Valkey's own answers: a subscriber on each server, every
  command's events compared one command at a time (about 230 commands over
  four tests). Passed on its first full run.
- Corrected a test written from Mimir's old behaviour: CONFIG GET of
  notify-keyspace-events answers Valkey's normalised form, not what was set.
- Gate on node-a: release 234 passed; differential 24 of 24.

## 2026-11-15: functions (FUNCTION, FCALL, FCALL_RO)

- A second interpreter for libraries, as Valkey keeps one, so SCRIPT FLUSH
  and FUNCTION FLUSH leave each other alone. A library loads on Valkey's
  load-time sandbox (only register_function, log, its levels and the version;
  even `type` and `error` absent), then its globals become the runtime ones,
  so its helpers see what its functions see. Loading is atomic: a refusal at
  any point changes nothing. A kept `register_function` called at run time is
  refused, never touching a load that has ended.
- FUNCTION LOAD [REPLACE], DELETE, FLUSH, LIST [LIBRARYNAME] [WITHCODE],
  STATS, KILL; FCALL and FCALL_RO with the no-writes flag; errors in
  Valkey 8's words, naming the function and `@user_function`.
- `redis.REDIS_VERSION`, `REDIS_VERSION_NUM`, `VALKEY_VERSION`,
  `VALKEY_VERSION_NUM` and `SERVER_NAME` (Mimir's own, as HELLO says) for
  scripts and functions.
- The differential gate's findings, matched: the shebang's errors and their
  order (values, name given, engine, name's characters, existing library).
  Not compared: FUNCTION LIST over several functions (Valkey answers in its
  hash order). FUNCTION DUMP and RESTORE wait for the DUMP and RESTORE step.
- Gate on node-a: release 227 passed; differential 19 of 19.

## 2026-11-15: scripting's libraries and sandbox (ruling 25)

- `cjson`, `bit` and `cmsgpack` from Debian's packages (pkg-config for the
  first two; cmsgpack ships no -dev, linked by name); `struct` written here
  to the behaviour of the struct 0.2 Valkey bundles.
- Valkey's read-only sandbox on Debian's Lua: every library and the globals
  are read-only proxies; `rawget`, `rawset`, `setmetatable`, `next`, `pairs`,
  `ipairs`, `loadstring` and `load` see through or refuse them, and never hand
  a script the table beneath; `getmetatable` answers a read-only view. Removed
  as Valkey removes them: `getfenv`, `setfenv`, `newproxy`, `module`,
  `require`, beside the files.
- The differential gate's findings, matched: "option 's' has no fixed size";
  `getmetatable(_G)` a table. Known difference: `#` of a library table is 0.
- Valkey 8.1.1 and the Lua packages installed on node-a (note posted),
  so either node-a or node-d serves the differential gate.
- Gate on node-a: release 217 passed; differential 18 of 18.

## 2026-11-15: scripting (EVAL, EVALSHA, their read-only forms, SCRIPT)

- Debian's Lua 5.1 by pkg-config (ruling 20), one interpreter for the node
  under the database's lock: a script runs whole. `server.call` and
  `redis.call` run through the transaction path (`run_locked`) with the
  script's own session, so SELECT in a script is the script's; replies
  convert by Valkey's table both ways; globals read-only; no files; errors
  carry the script's sha and line in Valkey 8's words. No Lua error crosses a
  live C++ object (errors are pushed, then raised after the scope closes).
- Not yet: `cjson`, `cmsgpack`, `bit`, `struct` (asked of the maintainer);
  `redis.setresp(3)` is accepted but replies stay RESP2; FUNCTION and FCALL
  next.
- The differential gate's finding, matched: "Wrong number of args calling
  command from script".
- Gate on node-d: release 213 passed; differential 16 of 16.
- Recorded: ruling 24 (the levels' names, `ack_level`, the group standard
  relayed by Kvasir), and Dannan's finding that a retried agreement command
  must recognise its own write.

## 2026-11-15: step 2b, second part (blocking pops, bitmaps, HyperLogLog, pub/sub, transactions, the stream log)

- Blocking pops (`e0ce2b1`): a command finding nothing is parked on its keys;
  a write wakes only the keys it named (as Valkey signals them), oldest wait
  first; a parked connection holds its pipeline and keeps reading, so a client
  that leaves takes nothing.
- Bitmaps (`63b25fe`), HyperLogLog in the shared HYLL format (`2aa59b0`:
  every estimate and a dense value's bytes equal Valkey's), pub/sub with
  RESP2's subscribed mode and RESP3 pushes (`977360e`), transactions with
  WATCH (`204bca6`), the stream log (XADD, XRANGE, XREVRANGE, XLEN, XDEL,
  XTRIM exact and by whole nodes, XREAD with BLOCK, XSETID).
- The differential gate's findings, each matched: an infinite timeout's words;
  BITCOUNT with a start alone; MULTI and WATCH refused inside a transaction
  with Valkey 8's words and aborting the EXEC; XRANGE COUNT 0 a null array;
  "(-" and "(+" invalid ids; an approximate trim may take the newest node.
- The maintainer's ruling 19 recorded: whatever can use agreement waits for Dannan's.

Gates, node-d as before: `tools/ci.sh release` **183 passed** at the
stream log, 0 warnings; the differential gate against Valkey 8.1.1 **13 of 13**
cases (strings, keys, lists, hashes, sets, sorted sets, blocking pops,
bitmaps, HyperLogLog, streams, transactions, pub/sub, connection).

## 2026-11-15: step 2b, first part (lists, hashes, sets, sorted sets)

- Lists that do not block (`bcf584a`), hashes in first-set order (`b7ebeb4`),
  sets in Valkey's encodings' orders (`d6fc37b`), sorted sets on an
  order-statistic treap (`9c76170`), each command with its class.
- The differential gate's findings, each fixed: a set leaving its integer
  shape keeps its sorted order; ZRANDMEMBER over a whole small set answers
  highest first. SCAN's order is the server's own and is no longer compared.
- Hosted CI: the Dannan repository setting was a CMake PATH, which made the
  GitHub URL a local path and failed every job (`ae3c874`, fixed; Lir told,
  since Lir's CMake has the same line).

Gates, node-d (build server 5, GCC 14.2, Release, warnings as errors, `-j2`,
`nice 19`): `tools/ci.sh release` **133 passed**, 7 differential cases skipped
there without their ports, 0 warnings; the differential gate against Valkey
8.1.1 **7 of 7 passed** (strings, keys, lists, hashes, sets, sorted sets,
connection).

## 2026-11-15: the skeleton and step 2a (one node: RESP, keyspace, strings, keys, connection)

- The project, by the 2026 style document's checklist: rules (`CLAUDE.md`,
  `CONTRIBUTING.md`), the design with the maintainer's rulings 1 to 18
  (`TODO/2026-11-15-mimir-design.md`, reviewed by the Dannan, Dagda, Lir and
  Lugh sessions), the plan, CMake on Dannan 0.8.2, `tools/ci.sh` and the hosted
  CI set, the laws (`docs/principles-and-laws.md`, verbatim).
- `resp`: the request parser (arrays of bulk strings and inline commands with
  Valkey's quoting; every length bounded before anything is allocated;
  Valkey's protocol errors word for word; the restricted limits for an
  unauthenticated connection) with a fuzz target, and the reply writer in RESP2
  and RESP3.
- `keyspace`: hash slots (CRC16 XMODEM, hash tags), glob matching (linear per
  star), keys ordered by slot then hash so a SCAN cursor is a position, expiry
  as absolute Unix ms (lazy, and a bounded active step).
- `command`: the table with each command's Valkey arity, flags and key
  positions and its class under the rulings (agreement, merge, configurable);
  strings (GET, SET with every option, SETNX, SETEX, PSETEX, GETSET, GETDEL,
  GETEX, MGET, MSET, MSETNX, INCR family, INCRBYFLOAT, APPEND, STRLEN,
  GETRANGE, SUBSTR, SETRANGE); keys (DEL, UNLINK, EXISTS, TYPE, the EXPIRE
  family with NX/XX/GT/LT, TTL family, PERSIST, RENAME, RENAMENX, COPY, KEYS,
  SCAN, DBSIZE, RANDOMKEY, TOUCH, FLUSHALL, FLUSHDB); connection (PING, ECHO,
  QUIT, SELECT 0, HELLO 2/3, AUTH's refusal with no password set, CLIENT ID,
  SETNAME, GETNAME, SETINFO, COMMAND, COUNT, INFO, LIST, INFO, TIME, RESET).
- `server` and `mimir-node`: RESP over `dannan::listen` (plain and TLS),
  pipelined replies in one write, a protocol error answered then closed, QUIT,
  YAML settings through Dannan's reader, active expiry ten times a second.
- The differential gate (`Differential.*`): the same commands to mimir-node and
  a Valkey 8.1.1 server, replies compared byte for byte. Its first run found
  two differences: COMMAND INFO's answer for an unknown name (a null bulk
  string; fixed), and COPY ... DB 1 (Mimir has one database, as Valkey's
  cluster mode does; standalone Valkey has sixteen; left out and put to the maintainer).

Gates, node-d (build server 5, Debian 13, GCC 14.2, Release, warnings as errors,
`-j2`, `nice 19`): `tools/ci.sh release` **89 passed, 3 skipped** (the
differential cases, skipped without their ports), 0 warnings; the differential
gate against Valkey 8.1.1 on loopback **3 of 3 passed**.

## 2026-12-13: 0.3.0 step 1, Space serves the store it is given

On `feature/durable-store`, f75c97c. Space takes a
`shared_ptr<AcceptorStore>`; the root and the test hosts build the
MemoryStore; the view fill after catch-up goes through `load()` and
`caught_up()`. Red: the three cluster test files failed to compile against
develop's sources. Green on node-a: cluster tests 51/51; full suite 525
ran, 491 passed, 34 skipped (Differential, no Valkey), 0 failed.

## 2026-12-13: the command table probed; GitHub CI on develop

- The command table against Valkey 8.1.1, taken from both servers in one
  container on node-a: all 242 commands present, 136 of 137 subcommands
  (MEMORY STATS missing), every 7.x and 8.x argument token but SET IFEQ.
  COMMAND INFO's gaps (key specs, subcommand rows, movablekeys, seven wrong
  key positions, container flags, tips) and COMMAND DOCS are one change in
  0.3.0 (plan 1g). Redis Cluster clients proposed and accepted as M15 (1h).
- GitHub CI (b571f47 on develop): check and the release suite on Debian 13
  arm64. First run green: check passed; 524 ran, 490 passed, 34
  Differential skipped, 0 failed.

## 2026-12-23: a notice too large for its record no longer strands a replica

M4's three-at-once run left node-b and node-c at 8203 and node-a at 9002 on
one counter, for good. A commit notice carries the record only up to 64 KiB;
one without it changed nothing on the receiver, so its view stayed old until
a later notice carried a record. The counter's applied ledger (about 60 bytes
an operation, held to Dannan's deadline before 0316fc5) is the likely way a
small value passed 64 KiB: arithmetic, not measured. b1507e1 (feature/
durable-store): such a notice holds the key strict on the replica until a
value at least as new is seen. Test ClusterDatabase.
ARecordTooLargeForItsNoticeIsStillReadOnEveryNode: red on node-c (neither
replica reached the value in 5 s each; a first version with a value of one
repeated byte passed, being compressed under the limit by DUMP), then the
whole suite green: format-ok, 576 run, 542 passed, 0 failed, 13 disabled.
