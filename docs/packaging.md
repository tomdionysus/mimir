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
them, builds the admin screens (node 22 or later, npm and its registry), runs
`tools/build-deb.sh` and checks the result with lintian, failing on any error
or warning. Then it installs the package, checks the `mimir` user, the site's
files with their owners and modes, the admin screens, and
`mimir-node --version`, and purges it, checking the purge left nothing: run it in a throwaway container, never on a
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
  `mimir` user, and `/var/lib/mimir`, the state directory. They are the
  site's, never the package's.
- The admin API is on, at `127.0.0.1:6381` only. The postinst makes its
  certificate once, `/etc/mimir/admin.pem` with `admin.key` (mode 600, for the
  `mimir` user): self-signed, ECDSA P-256, for `localhost` and loopback, valid
  ten years. If either file is there it touches neither. To renew the pair,
  delete both and run `dpkg-reconfigure mimir`, then restart the service.
  Nobody can sign in until `admin.tokens` names a token (the README's "The
  admin API"), and any other address needs a certificate of your own.
- `/usr/share/mimir/admin` holds the admin screens that Tir Admin's console
  loads from the node: static files, with nothing to run.
- `mimir.service` runs `mimir-node --config /etc/mimir/config.yaml` as
  `mimir`, sandboxed. It is installed disabled and not started; an upgrade
  restarts it if it is enabled or running.
- `apt remove` keeps `/etc/mimir` and `/var/lib/mimir`; `apt purge` deletes
  them.

## Upgrading to 0.3.0

0.3.0 reads the node's cluster settings by Dannan's names. Change
`/etc/mimir/config.yaml` before the upgrade, since the upgrade restarts a
running service and a node given an old name refuses to start, naming the
new one in its log:

| Before 0.3.0 | From 0.3.0 |
|---|---|
| `cluster.listen: ADDR` | `cluster.listen.address: ADDR` |
| `cluster.port: N` | `cluster.listen.port: N` |
| `cluster.advertise: HOST` | `cluster.listen.advertise: HOST` |
| `--cluster-listen`, `--cluster-port`, `--cluster-advertise` | `--cluster-listen-address`, `--cluster-listen-port`, `--cluster-listen-advertise` |
| `MIMIR_CLUSTER_LISTEN`, `MIMIR_CLUSTER_PORT`, `MIMIR_CLUSTER_ADVERTISE` | `MIMIR_CLUSTER_LISTEN_ADDRESS`, `MIMIR_CLUSTER_LISTEN_PORT`, `MIMIR_CLUSTER_LISTEN_ADVERTISE` |
| `--bootstrap` | `--cluster-bootstrap` |

`cluster.bootstrap`, `cluster.key`, `cluster.state`, `cluster.genesis` and
`cluster.shards` keep their names. 0.2.3 does not read
the new names, so the file is changed with the service stopped, or in the
same step as the upgrade, one node at a time.

## Releasing

The packages of a release go into the shared tomcully.com apt repository, in
its `incoming/mimir/<version>/`, and are added and signed with its
`publish.sh`; the repository's README says how it is checked and uploaded.
