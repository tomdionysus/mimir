# Changelog

Releases before 0.2.1 are described in [docs/overview.md](docs/overview.md).

## 0.3.0 (unreleased): every committed write survives any restart

Not yet released. 0.2.3 was never released; what it held is folded in here. Each entry is
written as it lands; the list of what is still to land is at the end of this section and goes
before the release.

Fixed:

- For about a minute after a restart, while `INFO persistence` says `mimir_catching_up:1`,
  a node answered plain reads from the keys it had caught up so far. A key the cluster held
  could read as missing, a list as empty, a counter as 0. A read that names its keys is
  now confirmed with a majority there, as on a `CLIENT STRICT ON` connection, so it is
  slower. A read that cannot be confirmed is answered with a `LOADING` error: `SCAN`,
  `KEYS`, `DBSIZE`, `RANDOMKEY`, `SORT` with a `BY` or `GET` pattern, a
  transaction that only reads, and a script reading a key it did not declare. Try again,
  or ask another node.
- A record in a node's store that cannot be decoded when the node fills its keys after a
  restart is now left out of them and read again from a
  majority of the other nodes, then written over the damaged one. The node does not vote
  until that is done, and still answers clients through the others meanwhile.
  `INFO persistence` counts the damaged records (`mimir_store_damaged_records`) and the
  repairs (`mimir_store_repairs`). If a repair takes more than a minute, `INFO persistence`
  names its shards (`mimir_store_repair_failed`) and so does the log; the repair is tried
  again every minute, and `SCAN`, `KEYS` and `DBSIZE` answer `LOADING`, naming the shards, until it finishes.
- What a damaged record held is kept aside in memory, never served, for diagnosis. The new
  `MIMIR DAMAGED` (ACL categories `@admin` and `@dangerous`) lists each one: its shard, db,
  key, stored name, length, why it was refused, and its first bytes. Two new settings, read
  and changed with `CONFIG GET` and `CONFIG SET`, bound it: `mimir-damaged-records-kept`
  (default 16) and `mimir-damaged-record-bytes` (default 1 MiB). A record past the number
  kept is logged and counted in `INFO persistence` (`mimir_store_damaged_records_not_kept`).
- One key took about 8 writes a second, sustained, or 1,024 in a burst, past which a write
  was refused (`ERR too many writes to this key are in flight`). A node now forgets its own
  finished writes at its next write to the key, so steady writes from any number of nodes
  are never refused, and the bound is on writes in flight at once: 16,384 by default, set
  with the new `mimir-max-applied` (`CONFIG SET`, 2 to 65,536, the same on every node).
  The refusal names the setting and its value. A resent write whose first try was answered
  is applied again, as in Valkey; a write tried again by Mimir itself after an unknown
  outcome is still applied once.
- A blocking command's timeout (`BLPOP` and the others in seconds, `BLOCK` of `XREAD` and
  `XREADGROUP` in milliseconds) larger than the node's clock can count, about 292 years,
  was converted in a way the language leaves undefined. Such a timeout now never runs out,
  as 0 does, and any shorter one is waited for in full.

- A script or function could end the node by returning a table whose metatable raises an
  error, or hold it up for ever by returning a table that holds itself. A returned table is now read without
  asking its metatable, and one nested past Lua's stack answers
  `ERR reached lua stack limit` in its innermost place, both as Valkey does. An `err` or
  `ok` field that is a number no longer makes the reply an error or a status.
- A waiting `BLMOVE` or `BRPOPLPUSH` whose destination came to hold another type was never
  answered when an element arrived at its source. It now ends with the `WRONGTYPE` error, as
  Valkey ends it, and the source keeps the element.
- `SLOWLOG` kept nothing: `GET` was always empty and `LEN` 0. A command that runs for
  `slowlog-log-slower-than` microseconds or more is now logged as Valkey 8.1 logs it, as is
  `COMMANDLOG`'s slow log, which is the same log. It is each node's own, in memory, and holds
  `slowlog-max-len` entries.
- `COMMANDLOG`'s `large-request` and `large-reply` logs were always empty. They now hold the
  commands whose request or reply is at least `commandlog-request-larger-than` or
  `commandlog-reply-larger-than` bytes on the wire (1 MiB unless set; -1 turns one off), as
  Valkey 8.1 counts them. Each is the node's own, in memory, and holds up to
  `commandlog-large-request-max-len` or `commandlog-large-reply-max-len` entries.
- After `CLIENT REPLY SKIP`, a command held by `CLIENT PAUSE`, and a `MIGRATE`, were answered
  when their reply should have been dropped. A held command also lost the `CLIENT CACHING`
  given for it.
- `LATENCY HISTOGRAM` left out the time a write's own code ran, and could count a script's
  commands twice when the write was tried again. It now counts that time, and each command
  once. The wait for the other nodes is not part of a command's time.
- `MONITOR` now hides the user's name and rules in `ACL SETUSER`, `GETUSER` and `DELUSER`,
  and the password (and user) of `MIGRATE`, as `SLOWLOG` does.
- `INFO` had no `commandstats`, `errorstats` or `latencystats`, and its stats section none
  of the command counters. It now counts each command's calls, time, refusals and failures,
  the error replies by name, and each command's latency at the percentiles that
  `CONFIG SET latency-tracking-info-percentiles` names (the 50th, 99th and 99.9th unless
  set), with `total_commands_processed` and `total_error_replies`. The counts are this
  node's own, kept in memory and cleared by `CONFIG RESETSTAT` or a restart. As in Valkey,
  `INFO` with no argument shows `errorstats` only: ask for the other two by name, or with
  `INFO all`.
- `INFO stats` also lacked `keyspace_hits`, `keyspace_misses`, `expired_keys`,
  `evicted_keys` (always 0: Mimir evicts nothing) and the four `acl_access_denied` counts.
  They now count as Valkey 8.1 counts them. `CONFIG RESETSTAT` clears the first three and
  leaves the `acl_access_denied` counts, which last until a restart. They are this node's
  own: each node counts the reads it served and the expired keys it found.
- The background removal of expired keys stopped about halfway through a small keyspace at
  each step, leaving the rest for later steps. A step now goes on until it has removed
  every expired key or used its budget. Such a key was never served, only kept in memory
  longer. 0.2.1 and 0.2.2 have this fault.
- `RANDOMKEY` could answer nil while the keyspace held a live key, when it met many expired
  keys first. It now goes on until it finds a live key or none is left. 0.2.1 and 0.2.2
  have this fault.
- `ZUNION`, `ZINTER`, `ZDIFF`, `ZINTERCARD` and `SINTERCARD` did not declare the keys they
  read. Inside a `MULTI` that also writes, or in a script, a key that nothing else in it
  named was read as missing: the reply was empty or 0, with no error. Their keys now count
  as any other command's do there: a script is refused one it did not declare, and in a
  cluster a transaction that writes one key and reads another this way is refused with an
  error, as it is for `GET`, until writes across several keys are supported. On a
  `CLIENT STRICT ON` connection these reads are now confirmed with a majority. 0.2.1 and
  0.2.2 have this fault.
- `MEMORY USAGE` did not declare its key either, with the same effects: it answered nil for
  a key that was there. It is mended in the same way.

Changed:

- A node started without `databases` (or `--databases`) now has 16 databases, as Valkey
  does, not 1. The packaged configuration already set 16. The count is still fixed for a
  cluster's life, and 0.3.0 founds a new cluster.
- On a `CLIENT STRICT ON` connection, `KEYS`, `SCAN`, `DBSIZE` and `RANDOMKEY`, alone or
  in a transaction, now answer `ERR Mimir does not yet support KEYS, SCAN, DBSIZE or
  RANDOMKEY on a strict connection` instead of a plain, possibly stale, answer. This is
  a gap, not a design: it closes when Dannan 0.16.0 can list a slot's committed names.
- `tls.port` is post-quantum by default: TLS 1.3, X25519MLKEM768 and an ML-DSA-65
  certificate. A client without them is turned away, and a node given an ECDSA or Ed25519
  certificate does not start, naming the setting that allows it. Three settings under
  `tls.relaxations.mimir.resp` allow classical groups with TLS 1.2, the node's own classical
  certificate, and clients' classical certificates; each use is logged at WARN. A node that
  serves ordinary TLS clients today needs the first two (README, "TLS").
- `INFO clients` has a new line, `mimir_tls_groups`: the open TLS connections counted by
  the key exchange group each agreed on, so an operator can see who still needs the
  classical ones.
- A node can serve an admin API, JSON over HTTPS, on `admin.listen.port`: health,
  readiness, `INFO` as JSON, the cluster and its members, each behind a token's scope. It is
  off without that setting, listens on loopback by default, and takes only TLS 1.3 with
  X25519MLKEM768 (README, "The admin API"). The listening line then has `admin_port`.
- The admin API can also change users and settings, close a connection and empty the slow
  log and the ACL log. Each needs a scope of its own, and the first three a recent strong
  sign-on too; a user's or a setting's change is refused if either changed since it was
  read. Every change writes who made it, and how it ended, to the node's log.
- `/api/v1/events` on the admin API streams the node's commands a second, its connections
  and whether it is catching up, as server-sent events, at most once a second and only when
  they change. `admin.streams` and `admin.streams_per_subject` bound how many are open.
- `/api/v1/keys` and `/api/v1/keys/{id}` on the admin API look through this node's keys and
  show the first part of one's value, at `mimir:data.read` alone. They change nothing and
  count as no look-up.
- The package turns the admin API on, at `127.0.0.1:6381` only, with a self-signed ECDSA
  P-256 pair its postinst makes once (`/etc/mimir/admin.pem` and `admin.key`). No token is
  made, so nobody can sign in until `admin.tokens` names one. The package now depends on
  `openssl`.
- Mimir has screens for Tir Admin's console: the node and its readings as they change, its
  databases, keys, connections, slow log, settings, and the Redis users and refusals. The package
  carries them in `/usr/share/mimir/admin`, and `admin.plugin` names another directory.
- The README says that a keyspace notification is never sent twice for one write but can
  be missing: the node that took the write sends it once it knows the write was applied,
  so if that node stops first, nothing announces the write.

Notes:

- Mimir sends whole values only and its changes are repeatable, so Dannan's need_whole
  fault (0.10.0 to 0.14.2) cannot reach it. 0.3.0 runs on Dannan 0.16.0, which mends it.
- Every write and confirmed read now goes through Dannan's registers, which find the set of
  nodes serving each key's shard instead of assuming the founding set. A node outside a
  shard's set cannot yet change that shard's keys; transactions over registers close this.

Upgrading:

- From 0.2.1 or 0.2.2 there is no rolling upgrade: Dannan 0.15.0 speaks a new wire version
  and refuses the old one. Stop every node, install 0.3.0, found a new cluster and restore
  the data from an export (the restore tool, below). The steps come with the release.
- Keep the export. 0.2.x cannot open a 0.3.0 store: to go back, found a 0.2.x cluster again
  and restore the same export, which does not hold what was written after it.
- A 0.3.0 cluster is founded once. After that a node is added by joining it, with no
  outage and no new cluster.

Still to land before the release (removed then):

- Durable acceptor state in Dagda's DurableStore, proven by stopping every node of a
  three-node cluster and reading every key back; INFO `persistence` shows the store.
- Post-quantum links between nodes on Dannan 0.15.0;
  MIGRATE's TLS post-quantum too.
- A value over the measured safe size is refused at once, with an error naming the limit.
- The restore tool and its digest command.
- The service waits for clock synchronisation (`time-sync.target`).
- Nodes joining a running cluster, each key kept on three nodes (five as a setting). Its
  known limits, both Dannan's and to be closed there: a shard of more than 4,096 keys
  cannot move, so a cluster past about a million keys (at 256 shards) cannot take in a node
  or repair a lost copy until Dannan moves a shard in pages; and a command over keys that
  no one node set holds is refused, with an error saying so, until Dannan's forwarded
  transactions.
- Fixed, tests first: in a cluster, MIGRATE answering OK when removing the moved key failed;
  DBSIZE, KEYS, SCAN and RANDOMKEY inside a writing EXEC answering for its keys alone.

## 0.2.2: a retried write is never applied twice

Fixed:

- A write whose outcome is lost is tried again for up to 15 seconds. 0.2.1 and earlier
  could apply it a second time, so that an `INCR` counted twice or a pop removed a second
  element, in two cases: a node suspended or frozen for more than about two minutes in the
  middle of the write, and nodes whose clocks were more than about 105 seconds apart. Each
  key now also remembers that it has forgotten old writes, and a late try that could be one
  of them is refused instead.

Changed:

- **A node whose clock is more than 2 seconds from more than half of the cluster refuses
  every write**, with `CLUSTERDOWN this node's clock does not agree with the cluster's;
  nothing was written`. 0.2.1 logged a warning and went on writing. The node still answers
  plain reads, and writes again by itself once its clock is right. **Check that every
  node's clock is synchronised before installing this release** (README, Clocks).
- A write that cannot be told to have been applied or not now always answers `CLUSTERDOWN
  whether this write was applied is not known`. Before, the text was that of whichever
  failure came last. Read the key before trying such a write again.

Upgrading:

- One node at a time, as for any restart. 0.2.1 and 0.2.2 run together and read each
  other's records, but the fix is whole only once every node runs 0.2.2. Going back to
  0.2.1 needs no conversion.

The other limits listed under 0.2.1 remain, and are in the README.

## 0.2.1: a restarted node no longer forgets a write

Fixed:

- A restarted node asked one other node which keys the cluster held. A write that stood on
  the restarted node and one other could be missed, and the node then voted as if it had
  never been made: a write could be lost, or a lock given to a second client. It now waits
  12 seconds, for every write under way to end, and before it votes learns the keys from
  enough other nodes to miss none: both of them, in a cluster of three. `INFO persistence` says `mimir_catching_up:1` until it is done.

Known limits, found by reading the code and not reproduced. 0.2.0 has them too:

- A node suspended or frozen for more than about two minutes in the middle of a write can
  apply that write a second time as it wakes, if another node wrote the same key meanwhile.
  Stop a node before suspending its machine. The fix is planned for 0.2.2.
- A write that is retried can be applied twice when the nodes' clocks are more than about
  105 seconds apart. Keep them synchronised (README, Clocks). The fix is planned for 0.2.2.
- A node whose clock is ahead ends expiring keys early for the whole cluster, timed locks
  included.
- One key takes about 8 writes a second, sustained, or 1,024 in a burst. Past that a write
  is refused: `ERR too many writes to this key are in flight; try again`. A refused
  `SET NX` counts too, so clients polling one lock use it up. A fix is planned for 0.2.3.
- Restarting a node while another is suspended, frozen or just waking can lose a write.

The other limits are in the README.
