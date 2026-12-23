# 0.2.2: a write is applied once, or its outcome is told as unknown

Agreed by the coordinating session, 2026-12-10, but for rule 4 as now written,
which closes the gap it found ("A bar far ahead"). From reading Mimir 0.2.1 and
Dannan 0.14.1; nothing here has been built or run.

## The fault

A key's record remembers the operations applied to it for 120 s, measured from
a later write's issue time. A try of an operation the record has dropped finds
no id, and is applied again. It happens two ways:

- Clocks together: a node's write is accepted but the answers are missed, the
  node is suspended or frozen past 120 s, another node writes the key, and the
  first node tries again.
- Clocks more than about 105 s apart: another node's write drops the id while
  the 15 s of tries are still running.

## The rule

Inside the change function, which runs on the proposing node only (the others
store its bytes, so they cannot differ by it), in this order:

1. The record holds the operation: its first reply, as now.
2. This node's clock is out of bounds against its peers: refused.
3. The operation was issued more than 15 s ago, or more than 5 s in the
   future, by this node's wall clock, or began more than 15 s ago by its
   steady clock: refused.
4. It has been tried before, the record has dropped something since its first
   try, and it was issued no later than the bar, the newest issue time the
   record has dropped: refused.
5. Otherwise it is applied. A write that drops anything raises the bar to the
   newest it drops, and adds one to the record's count of drops.

For 4 the proposal keeps, in memory, the lowest count of drops it has been
given. An operation's tries all come from the process that issued it, so
nothing more is stored for this.

A refusal changes nothing. On a first try, 2 also stops the write before
anything is sent, and the client is told nothing was written. Any other refusal
says the outcome is unknown. Every record of a change of several keys is
checked, not only the first as now: an operation found in any of them was
applied to all, and is answered with its first reply.

Why 3 is enough while clocks are right: to be applied twice the operation must
have been dropped, so a write issued 120 s after it has committed, while this
node's clock says at most 15 s have passed. Freezing after the check is
harmless: the accept carries its ballot, and another node's write in between
has a higher one, so the late accept is refused.

Why the bar as well: a paused virtual machine can wake with its wall clock
still in the past, where 3 sees nothing wrong. The bar does not depend on this
node's clock. It also covers a peer whose fast clock went unnoticed.

## A bar far ahead

A node an hour fast, unnoticed for over 120 s, drops its own earlier writes, and
the bar goes an hour ahead. Were the bar alone asked, every other node's new
write to the key would be refused for that hour.

Not chosen: to ignore a bar past this node's clock. The node cannot tell a fast
peer's bar from its own clock standing in the past. A virtual machine paused for
over 240 s can wake to a bar that is right and ahead of its clock, and would
apply its write twice.

Chosen: the count of drops. It uses no clock:

- A first try has never been sent, so it cannot have been applied. The bar is
  not asked, and new writes always go on.
- A later try that finds no id, with no drop since its first, was not applied:
  had it been, it would still be there. It goes on.
- With a drop since, and issued after the bar, it is not what was dropped. It
  goes on.
- With a drop since, and issued at or before the bar, it may have been dropped.
  It is refused as unknown.

It holds because any value built on the operation is built on the record its
try was given, so dropping the operation leaves a higher count than that one.

With a 0.2.1 node in the cluster "no drop since" proves nothing, since that
node drops without counting. Until the last node is on 0.2.2, only rule 3
stands there.

Dannan's 0.15.0 keeps up to eight spans of dropped issue times in place of one
bar. Not taken here: it asks them of first tries too, so a new write whose
issue time falls inside a span is refused, when its node's clock is a little
behind or when real time reaches a span an hour ahead. Applying nothing twice,
both are safe.

### The count never starts over

It would if a key's record were removed and made again while a proposal still
remembered the old count. Read in 0.2.1, nothing does that:

- `DEL`, an expiry, a key moved away, `FLUSHDB` and `FLUSHALL` commit a record
  with no value, which keeps its operations. Mimir never calls Dannan's
  `forget()`, the one thing that purges a record.
- `RESTORE`, and so an import, is a write onto the record there is.
- A cluster's replicas are its founding nodes, so no shard moves.
- A restarted node has no records and does not vote until it has read them
  whole from enough peers to meet every majority. With two of three restarted
  and the third suspended, neither votes, as each waits for the other.
- With every node restarted the records are gone, and so is every proposal.
- Only a node whose state directory is new votes at once, and it has a new id,
  so it is not one of the founding nodes of the old cluster.

So there is no tag for each life of a record. Whatever first removes records
(collecting deleted ones, moving a shard) must add one, or keep the count.

The danger is in the code instead: seven places build the next record and copy
only its operations. Each must carry the bar and the count too, through one
function that makes a record's successor.

What remains: while the bar is ahead, a write that has to be tried again on a
key that is dropping entries is told unknown, where it may not have been
applied. No key is blocked, and nothing is applied twice.

## The clock: where this differs from Dannan's rule

Dannan's takes both times from the hybrid clock. Mimir would keep the wall
clock and use the hybrid clock only to ask whether this node is in bounds.

A hybrid stamp never goes back, and its ceiling survives a restart
(`HybridClock::now`, and its constructor, in 0.14.1). A node whose clock was
once an hour fast goes on stamping an hour ahead after the clock is put right,
and is judged in bounds, since the judgement compares wall clocks
(`Node::judge_clock`). "5 s past the node's own stamp" does not see it. Its
writes would drop every other operation in the record, and its expiries would
be judged an hour early. Dannan is told.

## The stored form

A new field or flag is out: 0.2.1 refuses a record with a flag it does not
know, so the key would fail on that node.

Chosen: the bar is one more entry in the record's list of operations, with a
reserved id, the bar and the count of drops in its reply, and the issue time 2^64 - 1 - 120000. The
format stays 1. A 0.2.1 node reads it as an operation nobody asks for, and
never drops it: its test, issue time + 120000 >= the new write's, is always
true. It counts as one of the 1,024 entries, so 0.2.2 keeps 1,023 others beside
it. It is written once something has been dropped. A full 0.2.1 record takes a
write once enough of its entries have aged for the new one and the reserved one
to fit; until then the write is refused, as today.

One exception: the records that share a script's body get no bar. A 0.2.1 node
takes the newest issue time there as when the script was last loaded
(`Database::find_script`), so a reserved entry would undo its `SCRIPT FLUSH`.
Loading the same body twice does no harm.

## 0.2.1 and 0.2.2 together

- Each reads the other's records, and going back to 0.2.1 needs no conversion.
- A 0.2.1 node keeps today's fault for its own writes, and drops operations
  without raising the bar. So the full promise starts when the last node is on
  0.2.2. Until then a 0.2.2 node still has rule 3.

## Dannan's two limits, for Mimir

- An operation dropped before the upgrade has no bar. Rule 3 still refuses its
  late try, unless that node's clock is also wrong.
- A node proposing with a wrong clock, unnoticed for over 120 s. Fast: it drops
  the others' operations, the bar rises to those, and their tries are refused,
  while their new writes go on ("A bar far ahead"). Slow: its new writes go on,
  and a later try of one that has been dropped is refused. Neither applies a write twice.

## What changes for users

- A node whose clock is more than 2 s off more than half the cluster refuses
  writes; today it takes them. Check the live nodes' clocks before installing.
- Timed locks: that same refusal limits how early a fast node can end one, to
  about 2 s once the node has noticed (it checks every heartbeat). This costs
  nothing extra. Plain reads still judge expiry by the answering node's clock.
- A write that takes over 15 s is answered as unknown where it might have
  succeeded.

## Tests, each seen failing first

On the simulated network, with each node's clock set by the test:

1. Clocks together: accept taken, answers lost, the node stopped past 120 s,
   another node's write between. INCR counts once; the client is told unknown.
2. The same with the woken node's wall clock left in the past: the bar's test.
3. Clocks apart past the window.
4. One node far ahead: the others' writes still succeed, and it is refused once
   it has noticed.
   Then the same with the fast node unnoticed long enough to drop its own
   writes: the others' new writes go on, and a late try of a dropped one is not
   applied twice, on a node whose clock is right and on one paused past 240 s
   whose clock stands in the past.
5. An attempt that wakes past its 15 s, by the wall clock alone and by the
   steady clock alone, applies nothing.
6. Records: 0.2.1's decode and `note_applied`, kept in the test as a fixture,
   read a 0.2.2 record, keep the bar, and stay within 1,024 entries; a script's
   record has no bar; a 0.2.1 record with 1,024 live entries is read and
   written by 0.2.2.
7. The bar and the count outlive a delete, an expiry, a flush, a key moved
   away and a node's restart; a late try after each is not applied again.
8. Several keys: an operation dropped from the second record only.

## 0.2.4: the limit of writes to one key

A record keeps at most 1,024 operations of the last 120 s, so one key takes
about 8.5 a second sustained. Nothing batches them but a client's own `MULTI`
or script. Commands that change nothing count too: a refused `SET NX`, so
clients polling one lock spend it. Read, not measured. Once every node is on
0.2.2, dropping earlier is safe by rule 4: the cost is a later try told unknown
where more than 1,023 operations came between. To be measured on 0.2.1's code
first, then designed, with whether a command that changes nothing needs an
entry at all.

## 0.3.0: a node forgets its own finished operations (the interim)

Decided 2026-12-22 (the plan's Decisions): the limit above is lifted for a
node's steady writes by forgetting, not by dropping. Each node keeps the ids of
its own operations of which no try can still run, and each change it makes
removes those ids from the records it writes, before noting its own.

- An operation is finished when no try of it can apply it. A batched write
  (every plain one-key write) is finished at its batch's final outcome: the
  batch is emptied then, so a try the agreement still holds applies nothing
  (the maintainer, 2026-12-23; Dannan keeps a finished change's closures to
  its deadline, which held every id 5 s and capped one hot key near 3,300
  writes a second). Any other write is finished when its proposal is let go
  by its last holder, Dannan's closures included: a try still held can run
  after the reply, and finds its id.
- A forgotten id is not a drop: the count of drops and the bar are unchanged,
  since no try of it can come to be judged by them.
- A finished id is kept until the horizon has passed it by a later operation's
  issue time; after that the record drops it itself, as before.
- What a late try is answered: none can follow the forget. One that runs
  before it finds its id and is answered its first result, changing nothing.
  A client that sends the command again after a reply, or after it was told
  unknown, sends a new operation with a new id, and it is applied as a new
  command, as with Valkey; whether the first was applied is what the unknown
  reply told it to find out.
- The rest of the bound stands: 1,024 operations in flight at once on one key,
  across the nodes, are still refused, and other nodes' operations still leave
  by the horizon.
- Dannan's AppliedWindow replaces this at 0.17.0, with the count of drops;
  its format v3 refuses 0.15 nodes, which upgrading notes then. Without the
  count, a node with a wrong clock can drop a span before its own bound stops
  it, and a first try inside the span would be answered unknown (Dannan,
  2026-12-22: the agreement admits no clock stamp for prepare, accept or
  commit).
- Tests: CommandAppliedOnce.AKeyWrittenFasterThanTheBoundInItsHorizonTakesEveryWrite
  (red at the 1,025th write) and
  CommandAppliedOnce.ANodeForgetsItsOwnOperationOnlyOnceNoTryOfItCanRun (the
  forgetting red first; the late try a guard that it changes nothing, its
  "still held" check removed 2026-12-23 with the batch emptied at its outcome).
- Seen red, 2026-12-22 on node-c: on the code before the change, the first
  test refused write 1,025 ("too many writes to this key are in flight") and
  the second kept 3 operations where 1 was asked for (25 others passed). The
  guard was made red once by hand: Database::decided and decided_keys given a
  temporary `_finished->add(...)` at the client's reply, the second test
  failed at "forgotten while a try of it could still run"; the edit was
  reverted before the green run.

## To confirm before the code

- That Dannan's node and Mimir's database are given the same wall clock:
  confirmed by reading (2026-12-10). `mimir_node.cpp` gives `Database` the
  system's wall clock and leaves Dannan's `NodeConfig::wall` at its default,
  which is the same one.

## The two replies

- `-CLUSTERDOWN whether this write was applied is not known`
- `-CLUSTERDOWN this node's clock does not agree with the cluster's; nothing
  was written`
