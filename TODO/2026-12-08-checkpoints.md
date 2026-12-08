# Mimir - checkpoints to Dagda (0.3.0)

Ruled by the maintainer, 2026-12-08: "It needs done, now", then "Checkpoints
now". 0.2.0 holds everything in memory, so losing two of three nodes at once
loses data. This adds persistence on Dagda 0.8.2, released and installed,
ahead of the lossless form (Dagda's DurableStore, 0.11.0, ruling 43's stage
5). It is the interim under ruling 43: what Mimir keeps is kept in Dagda,
and Mimir writes no durable file of its own.

## What a checkpoint is

- One checkpoint is one shard's acceptor state on one node: Dannan's `Held`
  for the slot. That is the slot's record and floor, and every name with its
  `AcceptorState`: promised, accepted, changed_at, the ancestry and the
  value.
  - The ballots are kept as they were, so a restored state orders against
    any other acceptor's state exactly as the lost one would have.
  - It is Mimir's own encoding, versioned, read by a bounded parser of
    untrusted bytes with a fuzz target (the style's rule). Dannan exports
    no codec for acceptor state.
- The bytes are a Dagda Object written at `replicated`: on disk on a
  majority of its replication set before the write answers.
- Dagda's register space `mimir.checkpoints` names the newest one. Its key
  is `<node id>/<shard>`, and its value holds:
  - the object id, also in `refs`, so the collector keeps the object while
    it is named and frees the old one;
  - the highest accepted ballot in the shard;
  - the name count.
- Keys are per node, not per shard: a lagging node must never overwrite a
  peer's newer checkpoint of the same shard under last-writer-wins.

## When a node checkpoints

- A shard is dirty when this node's acceptor keeps anything in it: Space
  serves the agreement a store that marks the shard on every keep, before
  the keep's completion runs. A checkpointer on the node's time writes the
  dirty shards at most once a second (`persist.interval`, default 1 s), in
  one write per turn.
- No sweep: the design first marked a shard on a commit or a commit notice
  and swept every minute for accepts no notice told this node of. Marking
  every keep leaves the sweep nothing to find, so it was dropped
  (2026-12-08).
- A write that fails leaves the shard dirty for the next turn. Failures are
  logged and counted in INFO (a `persistence` section: last success, dirty
  shards, failures).
- A node that is not ready (catching up) checkpoints nothing: it holds
  nothing worth keeping yet.

## When a node restores

The restart rule stays: a node that restarted without its acceptor state
does not vote until it has caught up. Catch-up from a ready peer stays the
first choice, since a peer holds everything committed and a checkpoint can
be up to a second old.

Restore from checkpoints happens only when catch-up is impossible and no
member can hold anything newer: every member of the genesis set answers
"not ready", this node included. None answers ready and none is silent.
(Dannan, 2026-12-08: with a silent member that kept its state, a restored
proposer bids above only the rolled-back ballots, commits below that
member's, and the member's older write later wins over the newer one. No
restoring node can fence it.) A silent member blocks the restore until the
operator retires it and wipes its state. After a whole-cluster restart all
three answer, so this is the normal case.

1. Each not-ready node waits for its Dagda space to converge (the caught-up
   read below, with every genesis member compared), then lists every
   `<node>/<shard>`.
2. It merges per name, not per shard: for each name it takes the state with
   the highest accepted ballot in any genesis member's checkpoint of that
   shard, with that state's value, changed_at and ancestry. Taking one
   shard whole from one node could drop a name another node holds newer.
   Ties go to the higher node id.
   - Each name's promised is carried as checkpointed, raised to its
     accepted if ever lower (Dannan keeps promised >= accepted, so this
     should never change anything).
   - Every shard's `Held` gets the same floor, the highest any checkpoint
     holds: `keep()` sets the store-wide floor from each `Held`, and the
     last one wins.
   - The slot's record (served, pending_from, its promised) is taken from
     the checkpoint with the highest slot promised, then the highest
     served version.
3. It `keep()`s each shard's `Held` into its MemoryStore with whole values
   (value set, no delta). On a store that is not ready, `keep()` overwrites
   and checks no ballot. It waits for every keep's completion with `kept`
   true, then fills its view as catch-up does (`finish_recovery`'s walk),
   then `set_ready()`. `Agreement::recover()` is the catch-up path, not
   this one.
4. No write can land while every member is not ready, so the restoring
   nodes read one stable set of checkpoints. If two pick differently, each
   name's highest accepted ballot still decides the same way.

Ballots are never reused: a ballot is (counter, node id, durability
epoch), and the epoch is fresh on every start. A restarted proposer bids
above every ballot it reads. With every acceptor restored, the promises made
after the checkpoints are lost safely: the cluster rolls back consistently
to what the checkpoints hold.

The recovery point, per shard: every write acknowledged after that shard's
newest checkpoint is lost (at most `persist.interval`, plus Dagda's write
time).

A node that restarted empty writes no checkpoint until it has restored or
caught up, so it never overwrites its last good checkpoint with nothing.
Each node writes only its own keys, and only from a ready state.

## Placing Dagda in the node

- The root opens a `dagda::Node` on the Dannan node before it starts (its
  message types are registered then), and closes it before the Dannan node
  stops, in reverse order.
- New settings:
  - `persist.data`: the Dagda pool's directory. Unset means no persistence,
    which gives the 0.2.0 behaviour and tests' clusters of one.
  - `persist.limit`: the pool's size, default 1 GiB.
  - `persist.interval`, as above.
- The storage key is derived from the cluster key, as Dagda's guide shows.
- The package sets `persist.data` to `/var/lib/mimir/data`, owned by the
  service user (not `dagda`: Dagda's own state is `<cluster.state>/dagda`).
  The settings file is a conffile, so a node whose file was edited takes
  the `persist` block by hand at the upgrade.
- The store is Mimir's own Dagda domain, "mimir", its id and key derived
  from the cluster key under `mimir/domain/v1` and `mimir/storage/v1`
  (`mimir/cluster/store_domain.h`), as Lugh's is.
- With persistence on, the root sets Dannan's retained-memory budget (384
  MiB) and Dagda's admission (64 MiB in flight, 16 MiB foreground reserve)
  and ledger cache (16 MiB) explicitly, under the 1 GiB cap.
- The Checkpointer writes through a port, `CheckpointStore`
  (`mimir/cluster/checkpoint_store.h`): a Dagda adapter in production, a
  fake in tests. It takes the Space's store, the Space's changed shards, the
  port and Dannan's `Time`, and names no clock, file or socket (the IoC
  rule).
- Dagda refuses a node without Dannan key custody. The package seals a
  random 32-byte root with `systemd-creds` in postinst when none is sealed,
  the unit loads it with `LoadCredentialEncrypted=mimir-custody`, and the
  root adopts it into `<cluster.state>` on first start (Decisions in
  `ACTIVE.md`). A cluster of one with no `cluster.state` has no persistence
  and needs no custody.
- Checkpoints as Objects need a DATA backend: `persist.data` and
  `persist.limit` give the pool's one backend.
- Memory: the drop-in on live nodes caps the service at 1 GiB. Dagda's
  footprint with no DATA traffic but this is measured before the install.

## Tests (first, from this note)

On `dagda::test::SimStore` over Mimir's existing `SimNodes` clusters:

1. A commit's shard is checkpointed within one interval. The register
   names an object that decodes to the shard's `Held`.
2. The codec round-trips every field. It refuses truncated, oversized and
   unknown-version bytes, and has a fuzz target (`checkpoint_decode`).
3. All three nodes lose state and restart: every key written more than one
   interval before is back, with its TTL, and `serial` unchanged.
4. One node loses state and restarts while two stay ready: it catches up
   from a peer and never reads a checkpoint.
5. Two nodes lose state, one stays ready: they catch up from the ready
   node, so no write it committed is lost. Two lose state and the third is
   silent: no restore happens.
6. A lagging node's older checkpoint never wins a restore over a newer one,
   name by name: a name newer in one node's checkpoint and another name
   newer in another's both come back at their newest.
7. A Dagda write that fails leaves the shard dirty, and INFO counts it.
8. With `persist.data` unset, the behaviour is 0.2.0's.

Then the differential gate, the full suite, sanitizers once before the
squash (the rule), and 0.3.0's release.

## Dagda's answer (2026-12-08): sound, with these changes

- The order is: put the object at `replicated`, wait for its evidence, and
  only then commit the register that names it.
- Each turn writes one register commit per node, holding every dirty
  shard's op, never one commit per shard.
- The converged read is `Context::Heads::caught_up(space, Freshness::fresh,
  deadline)`, then `list_at`, `get_at` and the object reads at the head it
  names.
  - It must also check `peers_compared`. After a whole-cluster restart, a
    node whose peers have not yet opened the space answers caught up with
    no peers compared.
  - So restore waits until a majority of the genesis set have been
    compared (watch_caught_up), with a generous deadline. Dagda 0.8.2 can
    take minutes to converge after a split longer than about 30 s; 0.8.3
    fixes that.
- `NodeOptions::admission` is set explicitly under the 1 GiB cap, as is the
  retained-memory budget the root hands Dannan. The defaults are the risk,
  not Mimir's load.
- An object put but never named stays: 0.8.2 neither frees it nor protects
  it. Freeing a replaced object follows the collector's grace, not at once.
- Tests: SimNodes unstarted, then the SimStore over it, then start. Turn
  `maintenance` on for the restore tests and step with `run_paced`.
  `restart(i, Wipe::store)` models a lost disk; a plain restart models
  the whole-cluster loss with disks kept.

## Asked of others before relying on it

- Dagda: answered above.
- Dannan: answered (2026-12-08), and taken into "When a node restores":
  safe only when every member restores; `keep()` is the install path.
