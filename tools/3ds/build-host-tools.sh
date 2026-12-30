#!/usr/bin/env bash
# Builds the host tools for 3DS packaging from pinned sources and installs them
# into <prefix>/bin: makerom, ctrtool (Project_CTR) and bannertool (carstene1ns fork).
#
#   build-host-tools.sh <work-dir> [<prefix>]
#
# <work-dir> must not exist or be empty: the sources are cloned there, one
# repository per subdirectory, and built only with make/cmake (no upstream
# scripts are run). <prefix> defaults to $HOME/3ds-deps/prefix.
set -euo pipefail
unset CDPATH

# Pinned sources. The SHA check guards against a moved tag.
PROJECT_CTR_URL=https://github.com/3DSGuy/Project_CTR.git
PROJECT_CTR_TAG=makerom-v0.19.0          # same commit as ctrtool-v1.3.0
PROJECT_CTR_SHA=e8f5f529c54ff9b22a2491a480ffa69206bf7b19
BANNERTOOL_URL=https://github.com/carstene1ns/3ds-bannertool.git
BANNERTOOL_TAG=1.2.3
BANNERTOOL_SHA=da573b13418acd0ac1803b43b30e8a155e5f83e2

SCRIPT_DIR=$(cd "$(dirname "$0")" && pwd -P)
PATCH_DIR=$SCRIPT_DIR/patches

die() { echo "build-host-tools: $*" >&2; exit 1; }

[ $# -ge 1 ] && [ $# -le 2 ] || die "usage: $0 <work-dir> [<prefix>]"
WORK=$1
PREFIX=${2:-$HOME/3ds-deps/prefix}

missing=()
for t in git make cmake cc c++; do
	command -v "$t" >/dev/null 2>&1 || missing+=("$t")
done
[ ${#missing[@]} -eq 0 ] || die "missing host tools: ${missing[*]}"

if [ -e "$WORK" ] && [ ! -d "$WORK" ]; then
	die "work dir is not a directory: $WORK"
fi
if [ -d "$WORK" ] && [ -n "$(ls -A "$WORK")" ]; then
	die "work dir is not empty: $WORK"
fi
mkdir -p "$WORK" "$PREFIX/bin"
WORK=$(cd "$WORK" && pwd -P)

# clone_pinned <url> <tag> <sha> <dest>
clone_pinned() {
	git -c advice.detachedHead=false clone --quiet --depth 1 --branch "$2" "$1" "$4" \
		|| die "git clone of $1 (tag $2) failed"
	local head
	head=$(git -C "$4" rev-parse HEAD)
	[ "$head" = "$3" ] || die "$1 tag $2 is $head, expected $3"
}

echo "== Project_CTR $PROJECT_CTR_TAG ($PROJECT_CTR_SHA)"
mkdir "$WORK/src-project-ctr"
clone_pinned "$PROJECT_CTR_URL" "$PROJECT_CTR_TAG" "$PROJECT_CTR_SHA" "$WORK/src-project-ctr/Project_CTR"
for prog in makerom ctrtool; do
	# Sequential on purpose: parallel make is broken at this tag (fixed upstream after it),
	# so -j1 and no MAKEFLAGS/jobserver inherited from a parent make.
	MAKEFLAGS= MFLAGS= make -j1 -C "$WORK/src-project-ctr/Project_CTR/$prog" deps > "$WORK/build-$prog.log" 2>&1 \
		|| die "make deps failed for $prog, see $WORK/build-$prog.log"
	MAKEFLAGS= MFLAGS= make -j1 -C "$WORK/src-project-ctr/Project_CTR/$prog" program >> "$WORK/build-$prog.log" 2>&1 \
		|| die "make program failed for $prog, see $WORK/build-$prog.log"
done

echo "== bannertool $BANNERTOOL_TAG ($BANNERTOOL_SHA)"
mkdir "$WORK/src-bannertool"
clone_pinned "$BANNERTOOL_URL" "$BANNERTOOL_TAG" "$BANNERTOOL_SHA" "$WORK/src-bannertool/3ds-bannertool"
# Apple clang rejects the VLA initializer in lz11.cpp (hard error, no flag to relax it).
git -C "$WORK/src-bannertool/3ds-bannertool" apply "$PATCH_DIR/bannertool-1.2.3-clang-vla.patch"
cmake -S "$WORK/src-bannertool/3ds-bannertool" -B "$WORK/build-bannertool" \
	-DCMAKE_BUILD_TYPE=Release > "$WORK/build-bannertool.log" 2>&1 \
	|| die "cmake configure failed for bannertool, see $WORK/build-bannertool.log"
cmake --build "$WORK/build-bannertool" --target bannertool -j 4 >> "$WORK/build-bannertool.log" 2>&1 \
	|| die "cmake build failed for bannertool, see $WORK/build-bannertool.log"

install -m 0755 "$WORK/src-project-ctr/Project_CTR/makerom/bin/makerom" "$PREFIX/bin/makerom"
install -m 0755 "$WORK/src-project-ctr/Project_CTR/ctrtool/bin/ctrtool" "$PREFIX/bin/ctrtool"
install -m 0755 "$WORK/build-bannertool/bannertool" "$PREFIX/bin/bannertool"

echo "== installed into $PREFIX/bin"
"$PREFIX/bin/makerom" 2>&1 | head -n 1 || true
"$PREFIX/bin/ctrtool" 2>&1 | head -n 1 || true
"$PREFIX/bin/bannertool" 2>&1 | head -n 1 || true
