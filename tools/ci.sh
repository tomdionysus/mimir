#!/bin/sh
#
# Mimir - The Distributed Database
#
# Copyright (C) 2026 Tom Cully <mail@tomcully.com>
# Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
#
# One CI step on Debian 13, as the nodes have it, in a throwaway container on
# a build server. There is no hosted CI.
#
#   tools/ci.sh check      the header block on every source, and clang-format
#   tools/ci.sh release    g++ release build, warnings as errors, and the tests
#   tools/ci.sh clang      the same with clang++ (and -Wthread-safety)
#   tools/ci.sh signed-char  the release suite with char signed, as on
#                          x86-64, Dannan built from source the same way
#   tools/ci.sh asan       AddressSanitizer and UndefinedBehaviorSanitizer
#   tools/ci.sh tsan       ThreadSanitizer
#   tools/ci.sh coverage   a coverage build's tests; lcov report build-ci/coverage.info
#   tools/ci.sh client     hiredis against a real three-node cluster (ruling 44)
#   tools/ci.sh client-asan  the same, every node under ASan and UBSan
#   tools/ci.sh admin-build  the admin screens in admin/, typechecked and built
#   tools/ci.sh admin      the same, then their tests in a real Chromium
#   tools/ci.sh fuzz       each libFuzzer target for MIMIR_FUZZ_SECONDS (300)
#
#   The sanitizer steps build Dannan with their flags from the local source
#   tree MIMIR_DANNAN_SOURCE (at the pinned release; nothing is cloned), install
#   it under the build directory, and fail unless it carries the sanitizer's
#   symbols. They do so until Dannan's sanitized -dev packages ship.
#   tools/ci.sh package    Mimir's package against libdannan-dev, linted,
#                          installed, checked and purged (in a container)
#   tools/ci.sh tidy       clang-tidy's bugprone-use-after-move over every source
#                          and Mimir's headers, warnings as errors
#
# Builds go under build-ci/ (MIMIR_CI_OUT to move it), one job per CPU
# (MIMIR_CI_JOBS to set it: 2 on the shared build servers). Dannan is the
# installed libdannan-dev, from the stack's apt repository. Needs g++ cmake
# ninja-build pkg-config libdannan-dev (with dannan-boost1.92-dev) libssl-dev
# liblua5.1-0-dev lua-cjson-dev lua-bitop-dev lua-cmsgpack libyaml-cpp-dev
# libgtest-dev, and for its step clang, clang-format, clang-tidy,
# libhiredis-dev or lcov. The admin steps and package need node 22 or later,
# npm and the npm registry.

set -eu

top=$(cd "$(dirname "$0")/.." && pwd)
out=${MIMIR_CI_OUT:-$top/build-ci}
jobs=${MIMIR_CI_JOBS:-$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)}
step=${1:-}

# Warnings are errors in every build but the sanitizers': instrumented, g++
# warns inside libstdc++ and Asio, not in Mimir.
configure() {
  dir="$1"
  shift
  cmake -S "$top" -B "$out/$dir" -G Ninja -DMIMIR_BUILD_TESTING=ON -DMIMIR_WARNINGS_AS_ERRORS=ON "$@"
  cmake --build "$out/$dir" -j "$jobs"
}

# A sanitizer build instruments every stack library it links. Until Dannan's
# sanitized packages ship, Dannan is built here with the step's flags from a
# local source tree, MIMIR_DANNAN_SOURCE, which must hold the pinned release,
# and installed under $out/<dir>-dannan for CMAKE_PREFIX_PATH.
# dannan_from_source <dir> <address|thread> <flags>
dannan_from_source() {
  src=${MIMIR_DANNAN_SOURCE:?a sanitizer or signed-char step needs MIMIR_DANNAN_SOURCE, a Dannan source tree at the pinned release}
  want=$(sed -n 's/^set(MIMIR_DANNAN_VERSION "\(.*\)" CACHE.*/\1/p' "$top/CMakeLists.txt")
  have=$(sed -n 's/^project(dannan VERSION \([0-9.]*\).*/\1/p' "$src/CMakeLists.txt")
  if [ "$have" != "$want" ]; then
    echo "MIMIR_DANNAN_SOURCE holds Dannan $have, not $want" >&2
    exit 1
  fi
  pin=$(sed -n 's/^set(MIMIR_DANNAN_COMMIT "\(.*\)" CACHE.*/\1/p' "$top/CMakeLists.txt")
  if [ -n "$pin" ]; then
    at=$(git -C "$src" rev-parse HEAD 2>/dev/null || true)
    if [ "$at" != "$pin" ]; then
      echo "MIMIR_DANNAN_SOURCE is at ${at:-no git commit}, not the pinned Dannan commit $pin" >&2
      exit 1
    fi
  fi
  rm -rf "$out/$1-dannan" "$out/$1-dannan-build"
  cmake -S "$src" -B "$out/$1-dannan-build" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DDANNAN_BUILD_TESTING=OFF -DDANNAN_SANITIZE="$2" \
    -DCMAKE_CXX_FLAGS="$3" -DCMAKE_EXE_LINKER_FLAGS="$3" -DCMAKE_SHARED_LINKER_FLAGS="$3" -DCMAKE_INSTALL_PREFIX="$out/$1-dannan"
  cmake --build "$out/$1-dannan-build" -j "$jobs"
  cmake --install "$out/$1-dannan-build"
}

# Each stack library installed for a sanitizer step must carry the
# sanitizer's symbols, or the step fails before its tests run.
instrumented() {
  dir="$1"
  symbol="$2"
  found=0
  for lib in "$out/$dir-dannan"/lib*/lib*.so* "$out/$dir-dannan"/lib*/*/lib*.so*; do
    [ -f "$lib" ] && [ ! -L "$lib" ] || continue
    found=1
    if ! nm -D "$lib" | grep -q " $symbol"; then
      echo "not instrumented ($symbol): $lib" >&2
      exit 1
    fi
    echo "instrumented ($symbol): $lib"
  done
  [ "$found" = 1 ] || {
    echo "no stack library built from source under $out/$dir-dannan" >&2
    exit 1
  }
}

# The admin screens, from the versions the lock names, into admin/build/plugin.
admin_build() {
  (cd "$top/admin" && npm ci --no-audit --no-fund && npm run typecheck && npm run build)
}

case "$step" in
  check)
    cd "$top"
    # An empty list would pass with nothing checked, as in a tree without .git.
    sources=$(git ls-files '*.h' '*.cpp' '*.h.in')
    [ -n "$sources" ] || {
      echo "no tracked sources found: nothing was checked" >&2
      exit 1
    }
    echo "checking $(echo "$sources" | wc -l) files"
    missing=0
    for f in $sources; do
      if ! head -3 "$f" | grep -qx '// Mimir - The Distributed Database'; then
        echo "no header block: $f"
        missing=1
      fi
    done
    [ "$missing" = 0 ]
    git ls-files '*.h' '*.cpp' | xargs clang-format --dry-run -Werror
    ;;
  release)
    configure release -DCMAKE_BUILD_TYPE=Release
    "$out/release/mimir_tests"
    ;;
  clang)
    CXX=clang++ configure clang -DCMAKE_BUILD_TYPE=Release
    "$out/clang/mimir_tests"
    ;;
  signed-char)
    # arm64 Linux's char is unsigned, so no other step can show a fault that
    # needs it signed. Dannan's C sources take the flag from CFLAGS.
    flags="-fsigned-char"
    CFLAGS="$flags" dannan_from_source signed-char "" "$flags"
    configure signed-char -DCMAKE_PREFIX_PATH="$out/signed-char-dannan" -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS="$flags"
    "$out/signed-char/mimir_tests"
    ;;
  asan)
    flags="-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined"
    dannan_from_source asan address "$flags"
    configure asan -DCMAKE_PREFIX_PATH="$out/asan-dannan" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DMIMIR_WARNINGS_AS_ERRORS=OFF -DCMAKE_CXX_FLAGS="$flags" -DCMAKE_EXE_LINKER_FLAGS="$flags" -DCMAKE_SHARED_LINKER_FLAGS="$flags"
    instrumented asan __asan_
    ASAN_OPTIONS=detect_stack_use_after_return=1 UBSAN_OPTIONS=print_stacktrace=1 "$out/asan/mimir_tests"
    ;;
  tsan)
    flags="-fsanitize=thread -fno-omit-frame-pointer"
    dannan_from_source tsan thread "$flags"
    configure tsan -DCMAKE_PREFIX_PATH="$out/tsan-dannan" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DMIMIR_WARNINGS_AS_ERRORS=OFF -DCMAKE_CXX_FLAGS="$flags" -DCMAKE_EXE_LINKER_FLAGS="$flags" -DCMAKE_SHARED_LINKER_FLAGS="$flags"
    instrumented tsan __tsan_
    TSAN_OPTIONS="halt_on_error=1 second_deadlock_stack=1" "$out/tsan/mimir_tests"
    ;;
  coverage)
    configure coverage -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS=--coverage -DCMAKE_EXE_LINKER_FLAGS=--coverage -DCMAKE_SHARED_LINKER_FLAGS=--coverage
    find "$out/coverage" -name '*.gcda' -delete
    (cd "$out/coverage" && ./mimir_tests)
    ignore=inconsistent,inconsistent,mismatch,negative,unused
    lcov --quiet --capture --directory "$out/coverage" --ignore-errors "$ignore" --output-file "$out/all.info"
    lcov --quiet --extract "$out/all.info" "$top/mimir/*" --ignore-errors "$ignore" --output-file "$out/library.info"
    lcov --quiet --remove "$out/library.info" "$top/mimir/test/*" "$top/mimir/fuzz/*" --ignore-errors "$ignore" --output-file "$out/coverage.info"
    rm "$out/all.info" "$out/library.info"
    lcov --summary "$out/coverage.info" --ignore-errors "$ignore"
    ;;
  client)
    configure client -DCMAKE_BUILD_TYPE=Release -DMIMIR_BUILD_TESTING=OFF -DMIMIR_BUILD_CLIENT_TESTS=ON
    "$out/client/mimir_client_tests"
    ;;
  client-asan)
    # The nodes' own reports go to $out/client-asan/reports (a node's log
    # goes with its test's directory); any report fails the step.
    flags="-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined"
    dannan_from_source client-asan address "$flags"
    configure client-asan -DCMAKE_PREFIX_PATH="$out/client-asan-dannan" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DMIMIR_BUILD_TESTING=OFF -DMIMIR_BUILD_CLIENT_TESTS=ON -DMIMIR_WARNINGS_AS_ERRORS=OFF \
      -DCMAKE_CXX_FLAGS="$flags" -DCMAKE_EXE_LINKER_FLAGS="$flags" -DCMAKE_SHARED_LINKER_FLAGS="$flags"
    instrumented client-asan __asan_
    reports="$out/client-asan/reports"
    rm -rf "$reports"
    mkdir -p "$reports"
    ASAN_OPTIONS="detect_stack_use_after_return=1:log_path=$reports/asan" UBSAN_OPTIONS="print_stacktrace=1:log_path=$reports/ubsan" \
      "$out/client-asan/mimir_client_tests"
    if [ -n "$(ls "$reports")" ]; then
      cat "$reports"/* >&2
      exit 1
    fi
    ;;
  admin-build)
    admin_build
    ;;
  admin)
    admin_build
    (cd "$top/admin" && npx playwright install chromium && npm test)
    ;;
  fuzz)
    # Each libFuzzer target for MIMIR_FUZZ_SECONDS (300 by default), with
    # Dannan built from source under ASan and UBSan like the targets. CC too:
    # Dannan has C sources, and GCC-built ones pull in GCC's ASan runtime,
    # which clang's refuses to share a process with.
    flags="-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined"
    CC=clang CXX=clang++ dannan_from_source fuzz address "$flags"
    CC=clang CXX=clang++ configure fuzz -DCMAKE_PREFIX_PATH="$out/fuzz-dannan" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DMIMIR_BUILD_TESTING=OFF -DMIMIR_BUILD_FUZZING=ON -DMIMIR_WARNINGS_AS_ERRORS=OFF \
      -DCMAKE_CXX_FLAGS="$flags" -DCMAKE_EXE_LINKER_FLAGS="$flags" -DCMAKE_SHARED_LINKER_FLAGS="$flags"
    instrumented fuzz __asan_
    for target in resp_request resp_reply rdb_restore cluster_record; do
      mkdir -p "$out/fuzz/corpus/$target"
      "$out/fuzz/${target}_fuzz" -max_total_time="${MIMIR_FUZZ_SECONDS:-300}" -print_final_stats=1 "$out/fuzz/corpus/$target"
    done
    ;;
  package)
    # Mimir's package, linted (docs/packaging.md). Its build dependencies,
    # libdannan-dev among them, come from the stack's apt repository, which
    # must be configured. Needs dpkg-dev, lintian, apt and root or sudo.
    sudo=
    if [ "$(id -u)" -ne 0 ]; then sudo=sudo; fi
    $sudo apt-get build-dep -y "$top"
    admin_build
    (cd "$top" && tools/build-deb.sh)
    lintian --fail-on error,warning "$top"/build-deb/mimir_*.changes
    # Installed, checked and purged: the user, the site's files and their
    # modes, and the binary. This installs the package, so run the step in a
    # container or a CI runner, never on a host that runs mimir.
    deb=$(ls "$top"/build-deb/mimir_*_"$(dpkg --print-architecture)".deb)
    $sudo apt-get install -y "$deb"
    id mimir
    for check in "/etc/mimir/secrets.yaml mimir 600" "/etc/mimir/cluster.key mimir 600" "/etc/mimir/admin.key mimir 600" \
      "/etc/mimir/admin.pem root 644" "/var/lib/mimir mimir 700"; do
      set -- $check
      [ "$(stat -c '%U %a' "$1")" = "$2 $3" ] || {
        echo "$1: $(stat -c '%U %a' "$1"), not $2 $3" >&2
        exit 1
      }
    done
    openssl x509 -in /etc/mimir/admin.pem -noout -text | grep -q 'ASN1 OID: prime256v1'
    openssl verify -CAfile /etc/mimir/admin.pem -verify_ip 127.0.0.1 /etc/mimir/admin.pem
    # The key is the certificate's, and configuring again keeps both.
    [ "$($sudo openssl pkey -in /etc/mimir/admin.key -pubout)" = "$(openssl x509 -in /etc/mimir/admin.pem -noout -pubkey)" ]
    made=$($sudo sha256sum /etc/mimir/admin.pem /etc/mimir/admin.key)
    $sudo dpkg-reconfigure -f noninteractive mimir
    [ "$($sudo sha256sum /etc/mimir/admin.pem /etc/mimir/admin.key)" = "$made" ]
    [ -z "$($sudo find /etc/mimir -name '.admin.*')" ]
    # The admin screens: the manifest, and the module it names beside it.
    entry=$(sed -n 's|.*"entry": *"/admin/\([^"/]*\)".*|\1|p' /usr/share/mimir/admin/tir-admin.json)
    [ -n "$entry" ] && [ -s "/usr/share/mimir/admin/$entry" ] || {
      echo "the package holds no admin screens" >&2
      exit 1
    }
    mimir-node --version
    $sudo apt-get purge -y mimir
    if [ -e /etc/mimir ] || [ -e /var/lib/mimir ]; then
      echo "purge left /etc/mimir or /var/lib/mimir" >&2
      exit 1
    fi
    ;;
  tidy)
    # Configured, not built: clang-tidy needs only the compile database.
    tidy=$(command -v run-clang-tidy || command -v run-clang-tidy-19)
    cmake -S "$top" -B "$out/tidy" -G Ninja -DCMAKE_CXX_COMPILER="${CXX:-clang++}" -DCMAKE_BUILD_TYPE=Release -DMIMIR_BUILD_TESTING=ON \
      -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
    ours="^$top/(mimir|tools)/"
    "$tidy" -p "$out/tidy" -j "$jobs" -quiet -checks='-*,bugprone-use-after-move' -warnings-as-errors='*' -header-filter="$ours" "$ours"
    ;;
  *)
    echo "usage: tools/ci.sh check|release|clang|signed-char|asan|tsan|coverage|client|client-asan|fuzz|package|tidy" >&2
    exit 2
    ;;
esac
