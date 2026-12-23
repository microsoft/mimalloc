#!/bin/sh
# ----------------------------------------------------------------------------
# Copyright (c) 2018-2026, Microsoft Research, Daan Leijen
# This is free software; you can redistribute it and/or modify it under the
# terms of the MIT license. A copy of the license can be found in the file
# "LICENSE" at the root of this distribution.
# -----------------------------------------------------------------------------
# Prepare the `libmimalloc-sys` and `mimalloc` crates for publishing on crates.io:
# stage `contrib/rust` with vendored C sources, package, test the packaged crates and try them
# in a small program (checking that constant size allocations inline to the fast paths),
# run `cargo semver-checks`, and show the commands to publish.
#
#   bin/rust-release.sh                 # from HEAD (which should be tagged as the release)
#   bin/rust-release.sh -r v3.7.4       # from a tag
#
# options:
#   -r <rev>        git revision to package (default: HEAD)
#   -o <dir>        staging directory (default: out/rust-<version>)
#   -b <version>    baseline version on crates.io for the semver check
#                   (default: the latest published version if it has the same major version)
#   --allow-dirty   package HEAD with the uncommitted changes to tracked files
#   --no-test       skip `cargo test`
#   --no-semver     skip `cargo semver-checks`
set -eu
cd "$(dirname "$0")/.."
crates="libmimalloc-sys mimalloc"  # in publishing order

die()  { echo "error: $*" >&2; exit 1; }
warn() { echo "warning: $*" >&2; }
step() { printf '\n== %s\n' "$*"; }
usage() {
  sed -n -E '/^# options:/,/^set -eu/{/^set/d;s/^# ?//;p;}' "$0" >&2
  exit 2
}

rev=""; out=""; baseline=""; allow_dirty=""; test=1; semver=1
while [ $# -gt 0 ]; do
  case "$1" in
    -r) [ $# -ge 2 ] || usage; rev=$2; shift ;;
    -o) [ $# -ge 2 ] || usage; out=$2; shift ;;
    -b) [ $# -ge 2 ] || usage; baseline=$2; shift ;;
    --allow-dirty) allow_dirty=1 ;;
    --no-test)     test="" ;;
    --no-semver)   semver="" ;;
    *) usage ;;
  esac
  shift
done

command -v cargo >/dev/null || die "cargo is not found"
if [ -n "$semver" ] && ! cargo semver-checks --version >/dev/null 2>&1; then
  die "cargo-semver-checks is not found; install it with \`cargo install cargo-semver-checks --locked\` (or use --no-semver)"
fi

# the git revision to package
paths="contrib/rust include src LICENSE"
if [ -z "$rev" ]; then
  rev=HEAD
  # shellcheck disable=SC2086
  if [ -n "$(git status --porcelain --untracked-files=no -- $paths)" ]; then
    [ -n "$allow_dirty" ] || die "there are uncommitted changes (use --allow-dirty to include them)"
    rev=$(git stash create)  # a commit with the uncommitted changes (without touching the working tree)
  fi
fi
commit=$(git rev-parse --verify -q "$rev^{commit}") || die "unknown revision: $rev"
ver=$(git show "$commit:contrib/rust/sys/Cargo.toml" | sed -n -E 's/^version = "([^"]*)".*/\1/p')
[ -n "$ver" ] || die "cannot find the crate version"
tag=$(git rev-parse --verify -q "refs/tags/v$ver^{commit}" || true)
[ "$commit" = "$tag" ] || warn "the packaged sources are not the tagged release v$ver"

# stage the workspace with vendored C sources
out=${out:-out/rust-$ver}
step "staging mimalloc $ver ($rev) in $out"
rm -rf "$out"
mkdir -p "$out/git" "$out/package"
out=$(cd "$out" && pwd)
# shellcheck disable=SC2086
git archive "$commit" $paths | (cd "$out/git" && tar -xf -)
mv "$out/git/contrib/rust" "$out/rust"
mkdir "$out/rust/sys/mimalloc"
mv "$out/git/include" "$out/git/src" "$out/git/LICENSE" "$out/rust/sys/mimalloc/"
rm -rf "$out/git"
cd "$out/rust"

step "packaging"
# (`--registry crates-io` is needed if crates-io is replaced by a mirror in the cargo config)
cargo package -p libmimalloc-sys --registry crates-io
tar -xzf "target/package/libmimalloc-sys-$ver.crate" -C "$out/package"
[ -f "$out/package/libmimalloc-sys-$ver/mimalloc/src/static.c" ] || die "the C sources are missing in the libmimalloc-sys package"
# the exact `libmimalloc-sys` dependency is not on crates.io yet, so patch it with the packaged one
sys_patch="patch.crates-io.libmimalloc-sys.path=\"$out/package/libmimalloc-sys-$ver\""
cargo package -p mimalloc --registry crates-io --config "$sys_patch"
tar -xzf "target/package/mimalloc-$ver.crate" -C "$out/package"

export CARGO_TARGET_DIR="$out/target"
if [ -n "$test" ]; then
  for features in profile profile,secure; do
    step "testing the packaged crates (--features $features)"
    (cd "$out/package/libmimalloc-sys-$ver" && cargo test -q --features "$features")
    (cd "$out/package/mimalloc-$ver" && cargo test -q --features "$features" --config "$sys_patch")
  done
fi

# a program that uses the packaged crates as if they came from crates.io
step "trying the packaged crates"
patch="[patch.crates-io]
mimalloc = { path = \"$out/package/mimalloc-$ver\" }
libmimalloc-sys = { path = \"$out/package/libmimalloc-sys-$ver\" }"
mkdir -p "$out/try/src"
cat > "$out/try/Cargo.toml" <<EOF
[package]
name = "mimalloc-try"
version = "0.0.0"
edition = "2021"
publish = false

[dependencies]
mimalloc = "=$ver"

$patch

[workspace]
EOF
cat > "$out/try/src/main.rs" <<'EOF'
#[global_allocator]
static GLOBAL: mimalloc::MiMalloc = mimalloc::MiMalloc;

#[inline(never)]
#[no_mangle]
pub fn try_box_new() -> Box<[usize; 4]> {
    Box::new([1, 2, 3, 4])
}

#[inline(never)]
#[no_mangle]
pub fn try_box_drop(b: Box<[usize; 4]>) {
    drop(b)
}

fn main() {
    let v: Vec<String> = (0..10_000).map(|i| i.to_string()).collect();
    assert_eq!(v.iter().map(|s| s.len()).sum::<usize>(), 38_890);
    try_box_drop(try_box_new());
    let ver = unsafe { mimalloc::sys::mi_version() };
    println!("using mimalloc {}.{}.{}", ver / 10000, ver / 100 % 100, ver % 100);
}
EOF
(cd "$out/try" && cargo run -q --release) | tee "$out/try/output.txt"
grep -q "using mimalloc $ver\$" "$out/try/output.txt" || die "the packaged crates do not use mimalloc $ver"

# a constant size `Box` should inline to a direct call of the small fast paths
(cd "$out/try" && cargo rustc -q --release -- -C codegen-units=1 --emit=llvm-ir="$out/try/try.ll")
check_ir() {  # <function> <callee regex>
  sed -n "/^define .*@$1(/,/^}/p" "$out/try/try.ll" | grep -qE "call .*@$2" \
    || die "$1 does not directly call $2 (see $out/try/try.ll)"
}
check_ir try_box_new  'mi_wmalloc_small\(i(32|64) [a-z ]*4\)'
check_ir try_box_drop 'mi_free_small_nonnull\('
echo "constant size allocations inline to mi_wmalloc_small and mi_free_small_nonnull"

# the latest published version of each crate (and the semver check against it)
step "checking crates.io"
for crate in $crates; do
  latest=$(cargo search --registry crates-io --limit 20 "$crate" 2>/dev/null | sed -n -E "s/^$crate = \"([^\"]*)\".*/\1/p" | head -n 1)
  if [ -z "$latest" ]; then
    warn "cannot find $crate on crates.io"
  elif [ "$latest" = "$ver" ]; then
    die "$crate $ver is already published on crates.io"
  fi
  echo "$crate: latest on crates.io is ${latest:-unknown}"
  base=$baseline
  if [ -z "$base" ] && [ -n "$latest" ]; then
    if [ "${latest%%.*}" != "${ver%%.*}" ]; then
      echo "  (skip the semver check as that is a different major version)"
    elif [ "$(printf '%s\n%s\n' "$latest" "$ver" | sort -t. -k1,1n -k2,2n -k3,3n | tail -n 1)" != "$ver" ]; then
      echo "  (skip the semver check as that is a later version; use -b to specify a baseline)"
    else
      base=$latest
    fi
  fi
  if [ -n "$semver" ] && [ -n "$base" ]; then
    step "semver check of $crate $ver against $base"
    # only default features: `profile` is experimental and the others only change the C build
    cargo semver-checks -p "$crate" --baseline-version "$base" --default-features
  fi
done

step "done"
cat <<EOF
The packaged crates are in $out/package.

To try them out in another project, use for example:

[dependencies]
mimalloc = "$ver"

$patch

To publish (after \`cargo login --registry crates-io\`):

  cd $out/rust
  cargo publish -p libmimalloc-sys --registry crates-io
  cargo publish -p mimalloc --registry crates-io

If a crates.io mirror (source replacement) does not have libmimalloc-sys $ver yet, publish
mimalloc outside the home directory with an empty CARGO_HOME (and use --no-verify if
static.crates.io is blocked, as the packaged crates are already tested):

  cp -R $out/rust /tmp/rust-$ver && cd /tmp/rust-$ver
  mkdir -p /tmp/cargo-home && ln -sf ~/.cargo/credentials.toml /tmp/cargo-home/
  CARGO_HOME=/tmp/cargo-home cargo publish -p mimalloc --no-verify
EOF
