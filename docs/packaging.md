# Packaging

Mimir is packaged for Debian trixie, on arm64 and amd64, as `mimir` (the
`mimir-node` binary, its systemd unit, its settings and its manual page) and
`mimir-dbgsym`. Mimir ships no library: libmimir is built static into
`/usr/bin/mimir-node`. Dannan comes from its own package, `libdannan<major.minor>`,
through `${shlibs:Depends}`; the Lua libraries from Debian's packages.

The package is built with debhelper from `debian/`, driving the CMake build;
the CMake install rules decide where every file goes. CMake always takes the
installed `libdannan-dev` (and the Boost it was built with,
`dannan-boost1.92-dev`), from the stack's apt repository; nothing is fetched.

## Building

On Debian trixie, on arm64 or amd64, from a git checkout, with the stack's apt
repository configured:

```sh
sudo apt install dpkg-dev lintian
tools/ci.sh package
```

`tools/ci.sh package` installs Mimir's build dependencies, libdannan-dev among
them, runs
`tools/build-deb.sh` and checks the result with lintian, failing on any error
or warning. Then it installs the package, checks the `mimir` user, the site's
files with their owners and modes, and `mimir-node --version`, and purges it,
checking the purge left nothing: run it in a throwaway container, never on a
host that runs mimir. The package is written to `build-deb/`. The tests run
inside the build; `DEB_BUILD_OPTIONS=nocheck` skips them.

A release's packages for both architectures are built against one Dannan,
installed by its exact version (`libdannan-dev` and the library) before
`tools/ci.sh package`, so apt picks no other. The package's `Depends` then
asks for that version or later; a build whose package asks for another is
refused. The amd64 packages come from the `deb` workflow, started by hand
with the release's tag and that Dannan version; the arm64 ones are built on
the build servers the same way.

## Versions

The version comes from `git describe`. The tag `0.1.0` gives `0.1.0`; a build
three commits later gives `0.1.0+git3.gabc1234`, which sorts after `0.1.0` and
before `0.1.1`. Release tags sit on `main`, so a build on `develop`, where none
is reachable, gives the tree's version and the commit, `0.1.0+git.gabc1234`.
Uncommitted changes add `.dirty`. A build of a tag must match
`project(mimir VERSION ...)` in `CMakeLists.txt`, or the script refuses it.
Only builds of a tag are released.

## What the package does

- `/etc/mimir/config.yaml` is a conffile: a cluster of one, reachable from
  the host only. An upgrade keeps local changes and asks before replacing a
  changed file.
- The `mimir` system user is made by systemd-sysusers.
- The postinst makes, only if absent, `/etc/mimir/secrets.yaml` (the users)
  and `/etc/mimir/cluster.key` (32 random bytes), both mode 600 for the
  `mimir` user, `/var/lib/mimir`, the state directory, and
  `/etc/credstore.encrypted` (mode 700) if the host has none. They are the
  site's, never the package's.
- The node's key custody is not made by the package: its root is sealed to
  the machine with `systemd-creds` and shown once, so the operator makes it,
  before the first start (`mimir-node(1)`, KEY CUSTODY). Until then the
  service refuses to start and says why.
- `mimir.service` runs `mimir-node --config /etc/mimir/config.yaml` as
  `mimir`, sandboxed, with the credential `mimir-custody`. It is installed
  disabled and not started; an upgrade restarts it if it is enabled or
  running.
- `apt remove` keeps `/etc/mimir`, `/var/lib/mimir` and the sealed
  credential; `apt purge` deletes them.

## Upgrading to 0.3.0

0.3.0 changes two things an operator must act on, one node at a time: the
names of the node's cluster settings, and key custody, which a node that
keeps state now needs. A node given an old name, or with no custody, refuses
to start and says which in its log; its state is not touched.

### The cluster settings

0.3.0 reads the node's cluster settings by Dannan's names:

| Before 0.3.0 | From 0.3.0 |
|---|---|
| `cluster.listen: ADDR` | `cluster.listen.address: ADDR` |
| `cluster.port: N` | `cluster.listen.port: N` |
| `cluster.advertise: HOST` | `cluster.listen.advertise: HOST` |
| `--cluster-listen`, `--cluster-port`, `--cluster-advertise` | `--cluster-listen-address`, `--cluster-listen-port`, `--cluster-listen-advertise` |
| `MIMIR_CLUSTER_LISTEN`, `MIMIR_CLUSTER_PORT`, `MIMIR_CLUSTER_ADVERTISE` | `MIMIR_CLUSTER_LISTEN_ADDRESS`, `MIMIR_CLUSTER_LISTEN_PORT`, `MIMIR_CLUSTER_LISTEN_ADVERTISE` |
| `--bootstrap` | `--cluster-bootstrap` |

`cluster.bootstrap`, `cluster.key`, `cluster.state`, `cluster.genesis` and
`cluster.shards` keep their names. 0.2.3 does not read the new names, so
the file is changed with the service stopped.

### Key custody

A node with `cluster.state` seals what it keeps under its key custody, and
does not start without it. A node from before 0.3.0 has none. Its
configuration gains the source:

```yaml
cluster:
  custody:
    credential: mimir-custody
```

and `--init-state`, run once with 0.3.0 installed, makes the custody on the
state the node already has. Its node id is kept. A state from before 0.3.0
holds no store of what the node voted for, so at this first start the node
catches up from the others before it votes; at later restarts it votes at once.

### The order, on each node in turn

```sh
systemctl stop mimir
apt install ./mimir_0.3.0_arm64.deb
# /etc/mimir/config.yaml: the new cluster names, and cluster.custody.credential
runuser -u mimir -- mimir-node --config /etc/mimir/config.yaml --init-state |
  systemd-creds encrypt --name=mimir-custody - /etc/credstore.encrypted/mimir-custody
systemctl start mimir
```

The package keeps a changed `/etc/mimir/config.yaml` and asks before
replacing it. If the upgrade starts the service before the last two steps,
it refuses to start until they are done. Wait for the node to catch up
before the next (the README, "Run a cluster").

## Releasing

The packages of a release go into the shared tomcully.com apt repository, in
its `incoming/mimir/<version>/`, and are added and signed with its
`publish.sh`; the repository's README says how it is checked and uploaded.
