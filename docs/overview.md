# Mimir: why it exists, the stack, and where it stands

## Why it exists

Redis is the shared memory of a great many systems: caches, counters, queues, sessions,
rate limits and locks. A single Redis machine stops every one of them when it is
rebooted, filled or cut off. Redis's own answers to that each keep a leader. Replication
and Sentinel fail over to a replica. Redis Cluster gives every slot a primary. A primary
acknowledges a write before its replicas have it, so a failover can lose acknowledged
writes and hand one lock to two clients.

A store whose writes only merge has no leader, but it cannot keep the commands people
reach for Redis to get: two sides of a split would both win one `SET NX`, and one pop
would deliver an element twice. The maintainer's statement of the purpose: "This is the
purpose of Mimir. Otherwise I'd just use redis. they all need to work, with no
centralisation, in a soft multimaster cluster, using the underlying distributed stack."

Mimir is that store, written once for this stack:

- **No primary.** Every node takes every command for every key. There is no leader, no
  failover and no node whose loss stops the database.
- **Two classes of command.** A command whose answer depends on the value before it
  (`SET NX`, every pop and move, `MULTI`/`EXEC`, scripts) commits by agreement on a
  majority of its key's replicas, through Dannan's leaderless agreement, so a lock is
  never held twice while the nodes' clocks agree (README, Clocks). A command whose effects commute (`SET`, `HSET`, `SADD`, pushes) will
  be applied by any replica and merge, so it keeps working on both sides of a split;
  until that class is built, every write takes agreement.
- **All of Redis.** Every client library and tool that speaks Redis works unchanged.
  "Compatible" is defined by named gates: Valkey 8's documented behaviour, tested; a
  differential gate that sends the same commands to Mimir and to a Valkey 8 server and
  compares the replies byte for byte; and a real-client gate, hiredis against a
  three-node cluster.
- **On the cluster that is already there.** Membership, reachability, identity,
  placement, agreement and the wire between nodes are Dannan's; what must survive a node
  will be Dagda's. Mimir adds only what makes it a database.

## The stack

Mimir is one of a stack of projects, each its own library and repository, written to
the same conventions. No code is duplicated between them: a piece needed by more than
one lives in exactly one.

```
   Lugh        Lir        Mimir        Macha, ...      hosted systems
     |          |           |
   Dagda: the store  (domains, sealing, objects, heads, leases)
     |
   Dannan: the network  (reachability, routes, channels, membership,
                         identity, placement, agreement, status)
```

- **[Dannan](https://github.com/tomdionysus/dannan)** is the network: reachability,
  routes and channels between nodes, membership, identity, placement, work classes,
  logging and the shared primitives, and the leaderless per-key agreement Mimir commits
  through. Mimir links it for its listener, crypto, configuration reader, logging and
  clocks.
- **[Dagda](https://github.com/tomdionysus/dagda)** is the store. Mimir's persistence
  will live there.
- **[Lugh](https://github.com/tomdionysus/lugh)** is the directory and sign-on. To Mimir
  it is one possible identity provider, through an optional plugin; Mimir itself never
  links Lugh.
- **[Lir](https://github.com/tomdionysus/lir)** is the event system. The Lugh plugin
  hears Lugh's principal changes as an MQTT client of Lir.

Hosted systems never address one another. Any system uses Mimir as it would any Redis
server.

## Where it stands

**Released:** 0.2.2 (2026-12-11), on Dannan 0.14.1 and Boost 1.92.0 from the stack's packages,
packaged for Debian 13 on arm64 and amd64: a write tried again late, by a node that was
suspended or whose clock is wrong, is no longer applied twice, and a node whose clock is
more than two seconds off refuses writes. 0.2.1 (2026-12-11) corrected 0.2.0's recovery: a restarted node
could vote again having forgotten a write, and so let a second client take a lock
already held. 0.2.0 (2026-12-08) is 0.1.1's database (the Valkey 8.1.1
behaviour of 0.1.0, with XINFO STREAM FULL, redis.setresp(3), PFDEBUG, LATENCY
HISTOGRAM and DUMP of streams as Valkey's) moved onto the current stack.

**Done.** Every Valkey type and command family over RESP2 and RESP3, transactions,
scripting and functions, pub/sub and keyspace notifications, and ACL with `AUTH`, each
checked against Valkey 8.1.1 by the differential gate. Every write, on every node, a
cluster of one included, commits through Dannan's leaderless agreement on a majority:

- single-key writes, with a retried commit answering as the first did, or as unknown when
  the key may have forgotten it, and never applied twice;
- `MULTI`/`EXEC` with `WATCH`, blocking pops, and scripts, each over one key;
- reads served from what the node knows committed, which may be stale but is never
  later undone, and strict reads confirmed with a majority for a connection that asks
  with `CLIENT STRICT ON`;
- `PUBLISH` and keyspace notifications reaching every node's subscribers;
- each node's votes kept on disk in Dagda's store, sealed (0.3.0, not yet released), so a
  cluster stopped or killed whole comes back with every write it answered for;
- a node that restarts without that store catching up before it votes: it waits out
  every proposal it may have promised and forgotten, asks enough of the other nodes to
  meet every majority it may have been part of for every name they have voted on, and
  reads each one again. Until then its reads are confirmed with a majority, or refused
  with `LOADING`;
- an expired key deleted by agreement;
- users and permissions, scripts and function libraries changed by agreement, so every
  node answers alike;
- `MIMIR NODES`, every node a client may use;
- a stored record that does not decode at restart read again from a majority and
  written over the damaged one before the node votes, its bytes kept aside for an
  admin's `MIMIR DAMAGED` (bounded by `mimir-damaged-records-kept` and
  `mimir-damaged-record-bytes`). A key found holding a transaction's intent, in the
  store or in a commit notice, is no damage: it keeps the value the intent kept and is
  read strictly until a newer value is seen.

**Not yet** (the limits of this release are in the README's "Limits"):

- `DBSIZE`, `KEYS`, `SCAN` and `RANDOMKEY` inside an `EXEC` that writes, which Valkey
  answers seeing the transaction's earlier writes. A known capability gap: until it is
  closed such an `EXEC` is refused whole (`ERR Mimir does not yet support reading the
  whole keyspace inside a transaction that writes`) rather than answered wrongly; an
  `EXEC` that only reads answers them;

- a write naming more than one key, which waits for Dannan's atomic commit across
  replica sets;
- nodes joining a running cluster: membership and placement are Dannan's and Dagda's
  (the maintainer, 2026-12-08), and Mimir follows the replica set Dannan names for a
  slot. Until Dannan moves slots as nodes join, a cluster is its founding nodes, each
  in every key's replica set.

**Next**, in order (`TODO/ACTIVE.md`):

1. Test coverage toward 100%, `CONFIG SET` holding on every node, and the cluster's
   own gates: the differential against three nodes, and linearizability checked
   under faults.
2. Placement and routing, as Dannan's replica sets arrive; then every multi-key write,
   on Dannan's atomic commit.
3. Merging writes and the rule at heal: a value agreed by a majority is never
   overturned by a merging write made on the minority side of a split.
4. Persistence in Dagda: `ephemeral`, `persisted`, `decided` and `replicated`
   acknowledgement levels, per command or per session.
5. Eviction that works whichever node a client talks to, then the Lugh plugin.
