# The orders the seeded tests were meant to meet

0.2.3 work. The two `ClusterSim` tests run five seeds each over five nodes:
increments, strict reads, `SET NX` locks and their release script, with loss,
duplicates and delays, and either restarts or a split. They pass or fail by
chance of the order. Each order below gets a test that forces it, seen red once
with the rule it names taken out. Dannan forces the protocol's own orders; only
Mimir's are here: the record of applied writes, the shard's state, and what a
client is told.

Reviewed by the coordinating session the same day, and accepted as the shape of
the work. What it fixed:

- Take out Mimir's rule, never Dannan's, or the test proves Dannan's code again.
  A test that stays green with Mimir's rule out is reported.
- No seed at all: the network holds and releases named messages.
- The tests forced already come first: read, then each run once with its rule
  out. One core, only that order's test per rule; the suite once at the end.
- An order that is red on the code as it is stops the work and goes to the
  coordinating session before any mend.

## Forced already

Listed by name and not yet re-read for this. Each is to be checked for having
been seen red for the rule it stands for.

| Order | Test |
|---|---|
| A write's answers are lost and it is tried again | `CommandAgreement.ARetryAfterLostAnswersAppliesTheWriteOnce` |
| A node restarts after its record of a write was dropped | `ClusterRecovery.ARestartedNodeHoldsWhatARecordHasDropped` |
| A peer missed a write, and the node that took it restarts | `ClusterRecovery.AWriteAPeerMissedIsStillHeldAfterTheNodeThatTookItRestarts` |
| A peer has promised a name and accepted nothing | `ClusterRecovery.ANameAPeerHasOnlyPromisedIsCaughtUp` |
| A restarted node is asked to vote while an old proposer may still count it | `ClusterRecovery.ANodeDoesNotVoteUntilEveryEarlierProposerHasGivenUp` |
| An older commit's notice comes after a newer one | `CommandAgreement.AnOlderNoticeNeverUndoesANewerCommit` |

## To write

On the simulated network, one seed, the order made by holding and releasing
named messages, never by chance.

1. **The retry after another write.** An `INCRBY` is accepted and its answers
   are held; another node's `INCRBY` commits on top; the first is tried again.
   The value has each once, and each client is told its own result. Rule: the
   record of applied writes is read before a write is applied.
2. **The owner's node stops between accept and answer.** `SET k a NX` is
   accepted by one node and its proposer stops; `SET k b NX` is asked of
   another node. One owner only: b is told OK only if k holds b. Rule: NX is
   decided on the value the agreement hands in, never on the node's own copy.
3. **Two locks at once.** `SET NX` from two nodes, both prepared before either
   accepts. One OK, one nil, and a strict read from a third node names the one
   told OK. Rule: NX is decided again on every
   round, never kept from the first.
4. **The release tried again after the lock has a new owner.** The release
   script commits and its answers are lost; another client takes the lock; the
   release is tried again. The new owner keeps the lock, and the first is told
   1. Rule: the record holds for scripts as for commands.
5. **A strict read beside a write.** A write is accepted by one node only; a
   strict read meets that node, then a second strict read does not. The second
   never shows an older value than the first. Mimir's rule: a strict read goes
   through the agreement, not to the node's own value. That it commits what it
   found is Dannan's.
6. **A write on the smaller side of a split.** It is refused with an error,
   never told OK; the larger side writes; after the heal a strict read from the
   smaller side shows the larger side's value. Mimir's rule: the client is told
   an error, never OK and never nil. The majority is Dannan's.
7. **A write begun before the split and decided after the heal.** Its accept
   reaches the smaller side only; the larger side writes the same key; the
   split heals within the write's deadline. Applied once or refused, and the
   client is told which. Rule: as 1, across a heal.
8. **A wiped node returns in the middle of a write.** A write has one accept
   when a node that had promised to it comes back empty. That node's vote is
   not counted until it has caught up, and the write is not lost. Mimir's
   rule: the shard gives no strict answer before its recovery is done. If that
   is no more than `ClusterRecovery` tests, 8 is dropped and said to be.

## Added by the review

Answered by reading 0.2.2's code; nothing here has been run for it.

9. **The record gone before the retry.** Forced already, in
   `command_applied_once_test.cpp`: `AWriteForgottenWhileItsNodeSleptIsNotAppliedAgain`,
   `AWriteForgottenWhileItsNodeWasPausedIsNotAppliedAgain` and
   `ATryPastItsTimeAppliesNothing`. Joins the table above.
10. **The key deleted between.** To write: `INCRBY` commits and its answers are
    lost, `DEL` commits, the first is tried again. It is told its first result
    and the key stays gone. The record does not go with the key: a deleted key
    keeps its applied writes and what it dropped (`Record::empty()` is false
    while either is there), and Mimir forgets no tombstone.
    And once the deleted key's
    record has dropped the first write, the retry is told unknown and never
    applied again: `WhatWasDroppedOutlivesTheKey`, to be read for exactly that.
11. **Expiry on clocks that differ.** To write, with stepped clocks: `SET k a NX
    PX`, then `SET k b NX` of the node behind (nil) and of the node ahead (OK),
    and a retry of the first that leaves the expiry as it was. The rule is that
    an expiry is judged at the time the write was issued, by the clock of the
    node that took it. So the cluster holds one owner, but a may still believe
    it holds the lock for as long as the clocks differ; README, Clocks, says so.
12. **A result the value does not fix.** To write, for `SPOP` and a script that
    uses random and `TIME`: the retry is told the result that was committed. The
    reply is kept in the record. Every try also seeds its random choices from
    the operation's id; which clock `TIME` reads in a script is not yet read.
13. **One change of several keys.** Cannot happen in a cluster: a command, a
    transaction or a script that writes two keys is refused there until atomic
    commit (`AChangeOfSeveralKeysIsRefusedUntilItCanBeAtomic`). The path that
    will carry it has `AnOperationHeldInOneOfItsRecordsWasApplied` and
    `AnOperationDroppedFromAllItsRecordsIsNotAppliedAgain`. A transaction over
    one key commits as one write, and order 1 is run for it too.
14. **Notices.** To write: a write tried again gives one keyspace event. Never
    two, but there can be none: only the node that took the write announces it,
    once it knows the write committed. If that node stops first, or the outcome
    stays unknown, the write stands and no event is raised anywhere; a node that
    hears of the commit by notice announces nothing. No document says so; the
    README must. A reader that has to see every change reads the keys as well.

When these pass, the two `ClusterSim` names hold the named cases they stand
for, and the seed loop and `MIMIR_SIM_SEEDS` go.
