# Changelog

Releases before 0.2.1 are described in [docs/overview.md](docs/overview.md).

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
