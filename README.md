# Mimir - The Distributed Database

[![Release](https://img.shields.io/github/v/tag/tomdionysus/mimir?sort=semver&label=release)](https://github.com/tomdionysus/mimir/tags)
[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-blue.svg)](CMakeLists.txt)
[![Platform: Linux arm64 and amd64](https://img.shields.io/badge/platform-Linux%20arm64%20%7C%20amd64-lightgrey.svg)](docs/packaging.md)
[![Protocol: RESP2 and RESP3](https://img.shields.io/badge/protocol-RESP2%20%7C%20RESP3-informational.svg)](#use-it-from-a-client)
[![Compatibility: Valkey 8](https://img.shields.io/badge/compatible-Valkey%208-informational.svg)](docs/overview.md)
[![Built on Dannan](https://img.shields.io/badge/built%20on-Dannan%200.16.0-informational.svg)](https://github.com/tomdionysus/dannan)

Mimir is a distributed database for a cluster of trusted machines that speaks the Redis
protocol. A client connects to any node, over RESP2 or RESP3, and every command works,
whichever node it talks to. Every write commits by agreement on a majority of the
cluster, with no leader and no central coordinator, so while the nodes' [clocks](#clocks)
agree a lock is never held twice and a pop never delivers an element twice. Valkey 8's
command documentation is the specification; nothing of Redis or Valkey is copied.

It runs on [Dannan](https://github.com/tomdionysus/dannan), the network layer, and will
persist in [Dagda](https://github.com/tomdionysus/dagda), the store. Why it exists, how
it fits the stack and what comes next: [docs/overview.md](docs/overview.md).
What each release changed: [CHANGELOG.md](CHANGELOG.md).

## Install

### From the package

Mimir is packaged for Debian 13 (trixie), on arm64 and amd64, as `mimir`, which depends on
Dannan's `libdannan` package and Debian's Lua libraries
([docs/packaging.md](docs/packaging.md)). Add the stack's apt repository once, then
install:

```
sudo curl -fsSLo /etc/apt/sources.list.d/tomcully.sources https://tomcully.com/apt/tomcully.sources
sudo apt update
sudo apt install mimir
```

The package installs `/usr/bin/mimir-node`, the manual page `mimir-node(1)`,
`/etc/mimir/config.yaml` (a cluster of one, on loopback), and `mimir.service`, installed
disabled. It makes the `mimir` user, `/etc/mimir/secrets.yaml` for the users,
`/etc/mimir/cluster.key`, the admin API's `/etc/mimir/admin.pem` and `admin.key`, and
`/var/lib/mimir`. Review the settings, then:

```
sudo systemctl enable --now mimir
redis-cli -p 6379 SET greeting hello
redis-cli -p 6379 GET greeting
```

### From source

Debian 13 on arm64 or amd64, with GCC 14 or Clang 19, CMake 3.24, OpenSSL 3, Lua 5.1 with
lua-cjson, lua-bitop and lua-cmsgpack, yaml-cpp, and Dannan 0.16.0's `libdannan-dev`
from the stack's apt repository, which brings the Boost it is built with (1.92.0,
`dannan-boost1.92-dev`):

```
apt-get install g++ cmake ninja-build pkg-config libdannan-dev libssl-dev liblua5.1-0-dev \
  lua-cjson-dev lua-bitop-dev lua-cmsgpack libyaml-cpp-dev
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
sudo cmake --install build
```

Building and running the tests, and the build options: [CONTRIBUTING.md](CONTRIBUTING.md).

## Run a node

`mimir-node` is one node. It reports what it does as one JSON object per line, first a
`listening` event with its ports and its node id.

```
mimir-node --port 6379
```

Started like this, with no state directory, it is a throwaway cluster of one: its writes
go through agreement as a larger cluster's do, and nothing outside the host can join it.
The packaged service is a cluster of one with a state directory, so its node id lasts.

## Run a cluster

Every node of a cluster has the same cluster key file, a state directory of its own, the
ids of the founding nodes, and the same shard count, fixed for the cluster's life. Make
each founder's state and id first; each command prints the node's id:

```
sudo -u mimir mimir-node --config /etc/mimir/config.yaml --init-state
{"event":"initialised","id":"0123456789abcdef0123456789abcdef"}
```

Copy one node's `/etc/mimir/cluster.key` to every node (mode 600, owned by `mimir`),
then give each node the founders' ids, the others' cluster ports, and addresses the
other nodes can reach, in `/etc/mimir/config.yaml`:

```yaml
listen:
  host: 0.0.0.0
  port: 6379
cluster:
  key: /etc/mimir/cluster.key
  state: /var/lib/mimir
  listen:
    address: 0.0.0.0
    port: 16379
    advertise: node-a.example.com
  genesis:
    - 0123456789abcdef0123456789abcdef
    - 123456789abcdef0123456789abcdef0
    - 23456789abcdef0123456789abcdef01
  bootstrap:
    - node-b.example.com:16379
    - node-c.example.com:16379
  shards: 256
```

Then start the service on every node. A cluster takes writes while a majority of its
nodes are up; a node that restarts catches up from the others before it votes.

Restart one node at a time, and the next only once the last has caught up. That takes
12 seconds, for every write under way at the restart to end, and then as long as
reading the keys from the other nodes; `INFO persistence` says `mimir_catching_up:1`
until it is done, and the log says `caught up with the cluster`. Until then that node
confirms every read that names its keys with a majority, as `CLIENT STRICT ON` does, so
reads there are slower. It answers a `LOADING` error to a read it cannot confirm:
`SCAN`, `KEYS`, `DBSIZE`, `RANDOMKEY`, `MEMORY USAGE`, `SORT` with a `BY` or `GET`
pattern, a transaction that only reads, and a script reading a key it did not declare.
Try again, or ask another node. Writes through it work as usual.

Do not restart a node while another is suspended, frozen or just waking. A process paused
for longer than those 12 seconds can, as it wakes, count a vote the restarted node gave
before its restart and no longer remembers, and a write could be lost. This was found by
reading the code and has not been reproduced.

Do not suspend a machine that runs a node; stop the node first.

### Clocks

Keep every node's clock synchronised, with NTP or the like. Which write wins never
depends on a clock, but expiry does, and Mimir does not correct for a clock that is wrong:

- An expiry is a moment in time. A write judges it by the clock of the node the client is
  connected to, and a plain read by the clock of the node that answers, so nodes whose
  clocks differ disagree for that long about whether a key has expired. A node whose clock
  is ahead deletes expiring keys early, for the whole cluster: a lock with a time limit
  ends early by as much, and another client can take it while its first holder still
  believes it holds it.
- A node whose clock is more than two seconds from more than half of the cluster refuses
  every write: `CLUSTERDOWN this node's clock does not agree with the cluster's; nothing
  was written`. It logs `this node's clock is more than 2000 ms off`, still answers plain
  reads, and writes again by itself once its clock is right. In a cluster of two, neither
  clock can be called the wrong one, and neither node refuses.

### When a write's outcome is not known

A write whose answer from the cluster is lost is tried again for up to 15 seconds, and is
applied once however many times it is tried. If it still cannot be told whether it was
applied, the reply is `CLUSTERDOWN whether this write was applied is not known`. Read the
key before trying it again: a second `INCR` is a new one, and counts again, as it does
with Valkey when a client sends a command again after a lost reply.

### Keyspace notifications

A write's notification reaches the subscribers of every node, once, however many times the
write was tried. It can also be missing: the node that took the write sends it, once it
knows the write was applied, so if that node stops first, or answers that the outcome is
not known, the write can stand with no notification anywhere. A program that must see
every change reads the keys as well.

## Configure

Every setting is a key in a YAML file, a `MIMIR_*` variable and a flag, read by the
stack's one settings reader (Dannan's): the file (`--config PATH`, `$MIMIR_CONFIG`, or
`/usr/local/etc/mimir/config.yaml` when it exists), then `secrets.yaml` beside it, then
the environment, then the flags, each overriding the one before. `--port 6379` is
`listen: {port: 6379}` and `MIMIR_PORT`. A value that cannot be used is refused at
start, naming the file, variable or flag that gave it. Every setting is described in
`mimir-node(1)` ([docs/man/mimir-node.1](docs/man/mimir-node.1)).

```yaml
listen:
  host: 0.0.0.0
  port: 6379
tls:
  port: 6380
  certificate: /etc/mimir/node.pem
  key: /etc/mimir/node.key
databases: 16
log:
  level: INFO
  format: json
```

### Users and AUTH

The node starts with the users in its settings, each a line of a Valkey ACL file, kept
in `secrets.yaml`:

```yaml
acl:
  users:
    - user default off
    - user app on >secret ~app:* &app:* +@all -@dangerous
```

`ACL SETUSER` and `ACL DELUSER` change them while it runs, by agreement, so every node
answers alike. With no users configured, the `default` user may do everything without a
password, as Valkey's does.

A password never crosses the network in clear: `AUTH` and `HELLO ... AUTH` are refused
on a plaintext connection unless `auth: {plaintext: true}` (`--auth-plaintext`) is set.

### TLS

Give the node a certificate chain, a key and a TLS port; name a CA bundle to require
client certificates:

```
mimir-node --port 6379 --tls-port 6380 --tls-certificate node.pem --tls-key node.key \
  [--tls-client-ca clients-ca.pem]
redis-cli -p 6380 --tls --cacert ca.pem --user app --pass secret PING
```

The TLS port is post-quantum by default: TLS 1.3, key exchange by X25519MLKEM768 and an
ML-DSA-65 certificate. A client needs a TLS library that has both, such as OpenSSL 3.5. To
serve clients that do not, allow what they need, each by its own setting:

```yaml
tls:
  relaxations:
    mimir:
      resp:
        classical_groups: {refuse: false}       # X25519 and P-256, and TLS 1.2
        classical_certificate: {refuse: false}  # the node's own ECDSA or Ed25519 certificate
        classical_client: {refuse: false}       # clients' ECDSA or Ed25519 certificates
```

Each connection that uses one is logged at WARN, and a client that can do the post-quantum
exchange still gets it. An ordinary client of today needs the first two. RSA is never
accepted. `INFO clients` counts the open TLS connections by key exchange group
(`mimir_tls_groups`), so you can see when the classical ones are no longer needed.

### The admin API

A node given `admin.listen.port` serves an admin API there, JSON over HTTPS, for programs
and for Tir Admin's console; without it there is none. It listens on 127.0.0.1 unless
`admin.listen.address` says otherwise, and any other address needs a certificate of your own.
The package turns it on at 127.0.0.1:6381 with a self-signed certificate made at install, so
there only `admin.tokens` is left to add, in `secrets.yaml`. With a certificate of your own:

```yaml
admin:
  listen:
    port: 6381
  tls:
    certificate: /etc/mimir/console.pem   # ML-DSA-65
    key: /etc/mimir/console.key
  tokens:
    - {subject: monitor, sha3_256: "<the token's digest>", scopes: ["mimir:read"]}
```

It speaks TLS 1.3 with X25519MLKEM768 only, which current browsers have. They cannot yet
verify ML-DSA, so for a browser use an ECDSA certificate and set
`tls.relaxations.mimir.admin.classical_certificate.refuse` to false. `/health` and `/ready`
need no credential; every other route needs a token with its scope. The routes are
`/api/v1/info` (every `INFO` section as JSON), `/api/v1/clients` (this
node's connections), `/api/v1/keyspace` (its databases), `/api/v1/config` (its settings),
`/api/v1/slowlog` (its slow log; the arguments only with `mimir:data.read` too), `/api/v1/acl/users` (the cluster's users, never a
password or its hash), `/api/v1/acl/log` (this node's refusals; the key or channel only with `mimir:data.read` too), `/api/v1/cluster`, `/api/v1/node`,
`/api/v1/whoami` and, under `/api/v1/dannan/`, `members`, `peers`, `partition` and `clock`,
all at `mimir:read`. Redis users and passwords do not open it.

Two more routes, at `mimir:data.read` alone, look through the keys this node holds.
`/api/v1/keys` walks them as `SCAN` does, by `db`, `match`, `type`, `limit` and `cursor`; a page
may be short, or empty, and still have a `next`. `/api/v1/keys/{id}`, with the `id` the list
gave, is one key and the first part of its value: at most 100 elements and 64 KiB, `truncated`
when there is more. A key longer than 32 KiB is listed without an `id`. Neither route changes
anything or counts as a look-up.

**A client that asks for page after page without a pause slows every writer on the node**,
because commands wait while a page looks through the keys. A page therefore examines at most
1,000 keys, found or not, which keeps each wait short; a client walking a large keyspace should
rest between pages. Measured on one Raspberry Pi 5 with 200,000 keys of 64 bytes, one client
sending `SET`, and a costly pattern that matches nothing; 10,000 is the bound tried first:

| Time of one `SET`, ms | Typical | 99th percentile | Longest |
|---|---|---|---|
| No pages (1,000 run / 10,000 run) | 0.21 / 0.23 | 0.43 / 0.48 | 2.4 / 4.4 |
| 1,000 examined, a page every 200 ms | 0.21 | 0.44 | 4.9 |
| 1,000 examined, pages without a pause | 1.0 | 2.0 | 12.6 |
| 10,000 examined, a page every 200 ms | 0.22 | 0.50 | 14.5 |
| 10,000 examined, pages without a pause | 8.4 | 24.5 | 29.1 |

`/api/v1/events`, also at `mimir:read`, is a stream of server-sent events: this node's
commands a second, connections and whether it is catching up, at most once a second and only
when they change. `admin.streams` (1024) and `admin.streams_per_subject` (64) say how many
may be open at once, in all and for one person or token; past either the answer is 429.

These change something, each at a scope of its own:

| Route | Scope | What it does |
| --- | --- | --- |
| `PUT /api/v1/acl/users/{name}` | `mimir:acl.write` | makes a user or replaces its rules, on every node; the body is `{"enabled": true, "rules": "~app:* +@read", "password": "..."}`, and without `password` it keeps those it has |
| `DELETE /api/v1/acl/users/{name}` | `mimir:acl.write` | removes a user on every node; never `default` |
| `PATCH /api/v1/config/{name}` | `mimir:config.write` | `CONFIG SET`; the body is `{"value": "..."}`, and the answer's `reach` says whether it changed on every node (`cluster`) or this one (`node`) |
| `POST /api/v1/clients/{id}/kill` | `mimir:clients.write` | closes one of this node's connections |
| `POST /api/v1/slowlog/reset`, `POST /api/v1/acl/log/reset` | `mimir:diagnostics.write` | empties this node's log |

A `PUT`, `PATCH` or `DELETE` must send `If-Match` with the `ETag` that a `GET` of the same
route gave (any user's, to make a new one), and is refused with 412 when the users or the
setting have changed since. The first four also need a recent strong sign-on
(`admin.step_up.acr` and `admin.step_up.max_age`), which a token is not. An empty
`admin.step_up.acr` asks for none: a token with the scope may then make them, and the node
warns of it at start. Every change writes
one line to the node's log: who, what and how it ended, never a value or a password. An
answer holding `"administrators": 0` means that no Redis user is left who can change users;
this API still can.

Mimir's screens for Tir Admin come with the package, in `/usr/share/mimir/admin`, and the
node serves them at `/admin/`: the console finds them through `/.well-known/tir-admin.json`.
Name the console's origin in `admin.cors_origins`. From source, build them with
`tools/ci.sh admin-build` and point `admin.plugin` at `admin/build/plugin`. A directory that
you name and that holds no screens stops the start; the packaged one missing does not.

`dannan-admin token monitor --scope mimir:read` makes a token: it prints the token once, and
the line for `admin.tokens` that holds only its digest.

## Use it from a client

Any Redis client works unchanged, over RESP2 or RESP3 (`HELLO 3`), with AUTH,
`CLIENT SETNAME` and `CLIENT SETINFO`. Point it at any node; there are no `MOVED` or
`ASK` redirections.

- **Every node a client may use**: `MIMIR NODES` lists each node's id, name, host, port,
  TLS port and whether it is the one answering, so a client whose node goes away can
  connect to another.
- **Fresh reads**: a plain read answers from what the node knows committed, which may
  trail a write just made on another node but is never later undone. `CLIENT STRICT ON`
  confirms every read on the connection with a majority, and is refused on the minority
  side of a split.
- **Splits**: only the side holding a majority commits writes; the other side refuses
  them. Nothing is merged and nothing is undone.

## Limits

- **Everything is in memory.** A cluster keeps what a majority of its nodes hold; a
  cluster of one starts empty after a restart. Persistence will be in Dagda.
- **A write naming more than one key is refused**, with an error saying so: `MSET`,
  `RENAME`, `LMOVE`, `SMOVE`, the `STORE` commands, `FLUSHALL` and `FLUSHDB`, and
  transactions and scripts that write several keys. They wait for Dannan's atomic commit
  across replica sets. Reads of several keys (`MGET`, `SUNION`, ...) work.
- **A script writes only the keys it declares**, as Valkey documents ("all keys must be
  passed explicitly").
- `KEYS`, `SCAN` and `DBSIZE` answer for the node's own view of the cluster.
- **Keep values to 8 MiB.** Larger ones are accepted from the client, up to Valkey's
  512 MiB, but a write must reach a majority of the nodes within its deadline. Measured
  with random data on three nodes of one machine: 8 MiB was stored in 0.6 seconds; 64 MiB
  and every larger size tried was refused after 19 to 33 seconds with `CLUSTERDOWN not
  committed within the deadline`, and strict reads found none of it. Sizes between were
  not tried, and a slower network may hold less. The attempt is costly too: at 64 MiB the
  writing node's memory reached 1.3 GiB.
- **One key holds at most 16,384 writes in flight at once, by default.** A key remembers
  each write until no try of it can still run, so that a retried write is applied once; a
  node then forgets its own finished writes at its next write to the key, and any left
  (those of a node since restarted) are dropped after 120 seconds. A write that would make
  more than the setting `mimir-max-applied` remembered at once is refused, naming it:
  `ERR too many writes to this key are in flight (mimir-max-applied is 16384); try again`.
  A write command that changes nothing counts too, such as a refused `SET NX`. The setting
  is read and changed with `CONFIG GET` and `CONFIG SET`, from 2 to 65,536, and is the
  same on every node. Steady writes from any number of nodes never meet the bound.
- **A value over 64 KiB can stay stale on other nodes.** After a write, the other nodes
  are sent the key's record only when it is at most 64 KiB, its remembered writes
  included. Past that, a plain read through another node answers what that node had
  before, until a later write leaves a smaller record or a read is strict
  (`CLIENT STRICT ON`).

The last two were found by reading the code and have not been measured.

## Project map

[`LLMS.yaml`](LLMS.yaml) describes this project for people and for AI agents:
what it is, how to integrate with it, the standards it follows and where the
documentation is.

## Code of conduct

Everyone taking part follows the [code of conduct](CODE_OF_CONDUCT.md); see also
[CONTRIBUTING.md](CONTRIBUTING.md).

## Licence

Copyright (C) 2026 Tom Cully. Licensed under the GNU GPLv3; see `LICENSE`.
