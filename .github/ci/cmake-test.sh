#!/bin/sh
# ----------------------------------------------------------------------------
# Configure, build, and test a CMake configuration (used by `.github/workflows/test.yaml`).
# Usage: `sh .github/ci/cmake-test.sh <dir> <build-type> [cmake-args ...]`
#
# This configures `out/<dir>` with `-DCMAKE_BUILD_TYPE=<build-type> <cmake-args>`, builds it, and runs `ctest`.
# Compiler warnings are reported as a GitHub warning annotation and listed in the step summary.
#
# Environment:
#   CI_CMAKE          configure command (`cmake`), e.g. `emcmake cmake`
#   CI_CMAKE_ARGS     extra arguments for the configure
#   CI_CTEST_ARGS     extra arguments for the test run, e.g. `-E test-fork`
#   CI_CTEST_TIMEOUT  test timeout in seconds (240)
#   CI_PARALLEL       build parallelism (4)
# ----------------------------------------------------------------------------
set -e
if [ $# -lt 2 ]; then
  echo "usage: $0 <dir> <build-type> [cmake-args ...]"
  exit 1
fi
dir="out/$1"
type="$2"
shift 2
set -x
${CI_CMAKE:-cmake} . -B "$dir" -DCMAKE_BUILD_TYPE="$type" "$@" $CI_CMAKE_ARGS
# build while keeping a log (and the build exit status as `sh` has no pipefail)
rm -f "$dir/build.status"
{ st=0; cmake --build "$dir" --parallel "${CI_PARALLEL:-4}" --config "$type" 2>&1 || st=$?; echo "$st" > "$dir/build.status"; } | tee "$dir/build.log"
set +x
status=$(cat "$dir/build.status" 2>/dev/null || echo 1)
if [ "$status" != "0" ]; then exit "$status"; fi
# report compiler warnings as a single annotation and in the step summary (msbuild repeats warnings, hence `sort -u`)
# (strip `\r` so a warning cannot break out of the summary code fence)
tr -d '\r' < "$dir/build.log" | grep -E 'warning( [A-Z]+[0-9]+)? ?:' | sort -u > "$dir/build.warnings" || true
count=$(wc -l < "$dir/build.warnings" | tr -d ' ')
if [ "$count" != "0" ]; then
  echo "::warning title=Compiler warnings::$count compiler warning(s) in $dir ($type)"
  if [ -n "$GITHUB_STEP_SUMMARY" ] && [ -w "$GITHUB_STEP_SUMMARY" ]; then
    { echo "### $count compiler warning(s) in \`$dir\` ($type)"; echo '```'; head -n 100 "$dir/build.warnings" | cut -c1-1000; echo '```'; } >> "$GITHUB_STEP_SUMMARY"
  fi
fi
set -x
ctest --test-dir "$dir" --verbose --timeout "${CI_CTEST_TIMEOUT:-240}" -C "$type" $CI_CTEST_ARGS
