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

- A shard is dirty when this node commits in it, or takes a commit notice
  for it. A checkpointer on the node's io writes each dirty shard at most
  once a second (`persist.interval`, default 1 s).
- A sweep every minute (`persist.sweep`) compares each shard's highest
  accepted ballot with its last checkpoint. That catches what no notice
  told this node, such as an accept for a proposal another node committed
  whose notice was lost.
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

Restore from checkpoints happens only when catch-up is impossible: a
majority of the genesis set answers "not ready", this node included, and no
member answers ready. Every acceptor in that majority lost its state, so
nothing can commit without it. No live majority can have moved on past a
restored state, and a restore cannot fork one.

1. Each not-ready node waits for its Dagda space to converge (a converged
   read of `mimir.checkpoints`), then lists every `<node>/<shard>`.
2. For each shard it takes the checkpoint with the highest accepted ballot
   among the genesis set's. Ties go to the higher node id.
3. It reads the object and `keep()`s the `Held` into its MemoryStore, then
   fills its view as catch-up does (`finish_recovery`'s walk) and votes.
4. Nodes that restore from different checkpoints (if Dagda had not
   converged everywhere) hold different but ordered acceptor states. That
   is the ordinary state of lagging acceptors, which agreement tolerates.

A minority that answers "ready" while a majority is not ready (a node that
stayed up through a double failure) is a peer to catch up from, so step 1
never runs. The restored majority then reads that node's newer values
through ordinary agreement, since its ballots are higher.

What is lost: commits whose accepts reached only nodes that went down before
their next checkpoint (at most `persist.interval`, plus Dagda's write
time).

## Placing Dagda in the node

- The root opens a `dagda::Node` on the Dannan node before it starts (its
  message types are registered then), and closes it before the Dannan node
  stops, in reverse order.
- New settings:
  - `persist.data`: the Dagda pool's directory. Unset means no persistence,
    which gives the 0.2.0 behaviour and tests' clusters of one.
  - `persist.limit`: the pool's size, default 1 GiB.
  - `persist.interval` and `persist.sweep`, as above.
- The storage key is derived from the cluster key, as Dagda's guide shows.
- The package sets `persist.data` to `/var/lib/mimir/dagda`, owned by the
  service user.
- The Checkpointer takes Dagda's `Context`, the Space's store, a time
  source and an executor. It names no clock, file or socket (the IoC
  rule).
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
   node, so no write it committed is lost.
6. A lagging node's older checkpoint never wins a restore over a newer one.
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
- Dannan: confirm that restoring a checkpointed `Held` by `keep()` into a
  not-ready MemoryStore, when a majority of the set lost its state, is
  safe. In particular, check the lost promises against Dannan's ballot
  choice after a restart.
