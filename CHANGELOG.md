# Changelog

Releases before 0.2.1 are described in [docs/overview.md](docs/overview.md).

## 0.3.0 (unreleased): every committed write survives any restart

Not yet released. 0.2.3 was never released; what it held is folded in here. Each entry is
written as it lands; the list of what is still to land is at the end of this section and goes
before the release.

Added:

- A node that keeps state (`cluster.state`) now keeps its data on disk, sealed, in
  Dagda's store under its state directory (`acceptors`). A cluster stopped or killed
  whole, a cluster of one included, comes back with every write it answered for. Before,
  the data was in memory only and a whole-cluster restart lost it. A node restarted with
  its store votes at once, without the 12 second wait, and reads every key at a majority
  to fill its view; reads there are confirmed or answered `LOADING` until `INFO
  persistence` says `mimir_view_whole:1`. A node without `cluster.state` still keeps nothing.
- `INFO persistence` shows the store: `mimir_store` (1 when the node keeps one),
  `mimir_store_failed` (1 when it stopped on a fault; restart the node), its names,
  segments, bytes and live bytes, and the votes kept and syncs made since the node
  started.
- `SAVE`, `BGSAVE`, `BGREWRITEAOF` and `SHUTDOWN SAVE` succeed as Valkey's do on a node
  that keeps its data on disk: every write it answered for is on disk already. No RDB or
  AOF file is written. They are refused on a node without `cluster.state`, and on one
  whose store has stopped on a fault.

Fixed:

- For about a minute after a restart, while `INFO persistence` says `mimir_catching_up:1`,
  a node answered plain reads from the keys it had caught up so far. A key the cluster held
  could read as missing, a list as empty, a counter as 0. A read that names its keys is
  now confirmed with a majority there, as on a `CLIENT STRICT ON` connection, so it is
  slower. A read that cannot be confirmed is answered with a `LOADING` error: `SCAN`,
  `KEYS`, `DBSIZE`, `RANDOMKEY`, `MEMORY USAGE`, `SORT` with a `BY` or `GET` pattern, a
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
- A node restarted without its stored state might never vote again. It read all of a
  shard's keys from the other nodes in one request, which had to finish in 10 seconds and
  could name at most 4,096 keys, and a repair of damaged records did the same. Both now
  read at most 256 keys at a time, fewer after a failure, and keep what they have read, so
  a shard of any size is caught up and repaired.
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

Changed:

- A node started without `databases` (or `--databases`) now has 16 databases, as Valkey
  does, not 1. The packaged configuration already set 16. The count is still fixed for a
  cluster's life, and 0.3.0 founds a new cluster.
- On a `CLIENT STRICT ON` connection, `KEYS`, `SCAN`, `DBSIZE` and `RANDOMKEY`, alone or
  in a transaction, now answer `ERR Mimir does not yet support KEYS, SCAN, DBSIZE or
  RANDOMKEY on a strict connection` instead of a plain, possibly stale, answer. This is
  a gap, not a design: it closes when Dannan 0.16.0 can list a slot's committed names.
- A node that keeps state (`cluster.state`) now needs key custody, the key everything it
  keeps is sealed under, and refuses to start without it. `mimir-node --init-state`, run
  once before the first start, makes the node's id and its custody; the configuration
  names where the custody's root comes from, `cluster.custody.credential` (a systemd
  credential, what the package's service uses) or `cluster.custody.passphrase_env`. A
  node with no `cluster.state` keeps nothing and needs none. So a fresh package install
  does not start until `--init-state` has been run: `mimir-node(1)`, KEY CUSTODY, and
  the README have the commands.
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
- Each node needs its key custody made before its first start on 0.3.0: stop the node,
  install, add `cluster.custody` to its configuration, run `mimir-node --init-state`
  once, then start it. A node whose state has no custody refuses to start and says so.

Still to land before the release (removed then):

- Post-quantum client TLS (X25519MLKEM768, ML-DSA-65), the negotiated group in INFO, and
  classical groups only through a named relaxation refused by default; post-quantum links
  between nodes on Dannan 0.15.0; MIGRATE's TLS post-quantum too.
- A value over the measured safe size is refused at once, with an error naming the limit.
- The restore tool and its digest command.
- The service waits for clock synchronisation (`time-sync.target`).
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
