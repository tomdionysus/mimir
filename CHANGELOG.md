# Changelog

Releases before 0.2.1 are described in [docs/overview.md](docs/overview.md).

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
