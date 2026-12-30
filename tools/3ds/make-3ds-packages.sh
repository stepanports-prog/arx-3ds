#!/usr/bin/env bash
# Packs <build-dir>/arx.elf into the New 3DS packages:
#   arx.3dsx (with arx.smdh)             - Homebrew Launcher (hbmenu)
#   arx.cia  (with icon.icn, banner.bnr, $LOGO_BIN) - installed into the system with FBI
#
#   make-3ds-packages.sh <build-dir> <out-dir>
#
# Writes only into <out-dir> (created if missing; must differ from <build-dir>).
# Progress goes to stderr; on success stdout gets the paths of arx.cia and arx.3dsx.
# Tools are looked up in $ARX_3DS_PREFIX/bin (default ~/3ds-deps/prefix/bin, filled by
# build-host-tools.sh), then $DEVKITPRO/tools/bin (default /opt/devkitpro), then PATH.
# MAKEROM, CTRTOOL, BANNERTOOL, SMDHTOOL, TOOL3DSX override a single tool (path or name).
# Kept compatible with bash 3.2 (macOS /bin/bash).
set -euo pipefail
unset CDPATH

APP_TITLE="Arx Libertatis"
# SMDH limits (UTF-16 units): title 64, description 128, author 64
APP_DESCRIPTION="Unofficial Nintendo 3DS port
https://boosty.to/stepan_ports"
APP_AUTHOR="3DS port: Stepan Orlov"
# new3ds: HOME menu marks the title as New 3DS only (the RSF asks for 178 MB, see arx.rsf)
SMDH_FLAGS="visible,allow3d,recordusage,new3ds"
OUTPUTS="arx.smdh arx.3dsx icon.icn banner.bnr arx.cia BUILDINFO.txt"

SCRIPT_DIR=$(cd "$(dirname "$0")" && pwd -P)
DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
ARX_3DS_PREFIX=${ARX_3DS_PREFIX:-$HOME/3ds-deps/prefix}

RSF=$SCRIPT_DIR/arx.rsf
ART_DIR=${ART_DIR:-$SCRIPT_DIR}
ICON_PNG=$ART_DIR/icon.png
BANNER_PNG=$ART_DIR/banner.png
BANNER_WAV=$ART_DIR/banner.wav
# Boot splash (LZ11-compressed DARC + HMAC, 0x2000 bytes). logo.bin is makerom's Homebrew logo
# byte for byte: the one that works on the console. LOGO_BIN overrides it. A title without any
# logo fails at launch on the console.
DEFAULT_LOGO_BIN=$SCRIPT_DIR/logo.bin
# check_logo appends to $problems. An unpublished local file may replace it and the default.
check_logo() { :; }
if [ -f "$SCRIPT_DIR/private-logo.sh" ]; then
	# shellcheck source=/dev/null
	. "$SCRIPT_DIR/private-logo.sh"
fi
LOGO_BIN=${LOGO_BIN:-$DEFAULT_LOGO_BIN}
# EXEFS_LOGO=1 (default): makerom -exefslogo, the logo goes to exefs:/logo (pre-5.0 layout, the
# one tested on the console). EXEFS_LOGO=0: the logo goes to the NCCH logo region (header logo
# offset/size/hash), the layout of titles built for 5.0+.
EXEFS_LOGO=${EXEFS_LOGO:-1}

die() { printf 'make-3ds-packages: %s\n' "$*" >&2; exit 1; }
say() { printf '%s\n' "$*" >&2; }

[ $# -eq 2 ] || die "usage: $0 <build-dir> <out-dir>"
BUILD_DIR=$1
OUT_DIR=$2
ELF=$BUILD_DIR/arx.elf

# --- dependency checks (nothing is written before they pass) ---

missing_tools=""
bad_overrides=""
# find_tool <VAR> <name>: sets VAR to an executable path or records the problem
find_tool() {
	local var=$1 name=$2 path dir
	path=${!var:-}
	if [ -n "$path" ]; then
		case $path in
			*/*) ;;
			*) path=$(command -v "$path" 2>/dev/null || true) ;;
		esac
		if [ -z "$path" ] || [ ! -x "$path" ]; then
			bad_overrides="$bad_overrides
  $var=${!var} is not an executable"
			return 0
		fi
	else
		for dir in "$ARX_3DS_PREFIX/bin" "$DEVKITPRO/tools/bin"; do
			if [ -x "$dir/$name" ]; then
				path=$dir/$name
				break
			fi
		done
		[ -n "$path" ] || path=$(command -v "$name" 2>/dev/null || true)
		if [ -z "$path" ]; then
			missing_tools="$missing_tools $name"
			return 0
		fi
	fi
	printf -v "$var" '%s' "$path"
}

find_tool SMDHTOOL smdhtool
find_tool TOOL3DSX 3dsxtool
find_tool BANNERTOOL bannertool
find_tool MAKEROM makerom
find_tool CTRTOOL ctrtool

problems="$bad_overrides"
if [ -n "$missing_tools" ]; then
	problems="$problems
  missing tools:$missing_tools
    smdhtool, 3dsxtool: devkitPro 3dstools in $DEVKITPRO/tools/bin
    makerom, ctrtool, bannertool: run $SCRIPT_DIR/build-host-tools.sh <empty-work-dir>"
fi
for f in "$RSF" "$ICON_PNG" "$BANNER_PNG" "$BANNER_WAV" "$LOGO_BIN"; do
	[ -f "$f" ] || problems="$problems
  missing input: $f"
done
if [ ! -d "$BUILD_DIR" ]; then
	problems="$problems
  build dir not found: $BUILD_DIR"
elif [ ! -f "$ELF" ]; then
	problems="$problems
  ELF not found: $ELF (build the arx target first)"
elif [ "$(head -c 4 "$ELF" | od -An -tx1 | tr -d ' \n')" != "7f454c46" ]; then
	problems="$problems
  not an ELF file: $ELF"
fi
if command -v sha256sum >/dev/null 2>&1; then
	sha256() { sha256sum "$1" | cut -d' ' -f1; }
elif command -v shasum >/dev/null 2>&1; then
	sha256() { shasum -a 256 "$1" | cut -d' ' -f1; }
else
	problems="$problems
  missing tool: sha256sum or shasum"
fi
case $EXEFS_LOGO in
	0|1) ;;
	*) problems="$problems
  EXEFS_LOGO must be 0 or 1, got '$EXEFS_LOGO'" ;;
esac
check_logo
[ -z "$problems" ] || die "cannot package:$problems"

# --- output dir ---

mkdir -p "$OUT_DIR"
OUT=$(cd "$OUT_DIR" && pwd -P)
BUILD=$(cd "$BUILD_DIR" && pwd -P)
[ "$OUT" != "$BUILD" ] || die "out-dir must differ from build-dir (it would overwrite $BUILD/arx.3dsx)"

LOG=$OUT/make-3ds-packages.log
WORK=$(mktemp -d "$OUT/.work.XXXXXX")
trap 'rm -rf "$WORK"' EXIT
: > "$LOG"
# A failed run must not leave the previous packages looking current.
for f in $OUTPUTS; do
	rm -f "$OUT/$f"
done

# run <step> <cmd...>: runs a tool, its output goes to the log; on failure shows the log tail
run() {
	local step=$1
	shift
	say "== $step"
	{
		printf '== %s\n$' "$step"
		printf ' %q' "$@"
		printf '\n'
	} >> "$LOG"
	if ! "$@" >> "$LOG" 2>&1; then
		tail -n 20 "$LOG" >&2
		die "step failed: $step (full log: $LOG)"
	fi
}

# The ELF may be rebuilt while we work: package one snapshot for both formats.
cp "$ELF" "$WORK/arx.elf"
ELF_SHA=$(sha256 "$WORK/arx.elf")

run "smdh for the 3dsx (smdhtool)" \
	"$SMDHTOOL" --create "$APP_TITLE" "$APP_DESCRIPTION" "$APP_AUTHOR" "$ICON_PNG" "$WORK/arx.smdh"
run "arx.3dsx (3dsxtool)" \
	"$TOOL3DSX" "$WORK/arx.elf" "$WORK/arx.3dsx" --smdh="$WORK/arx.smdh"
run "icon.icn (bannertool makesmdh)" \
	"$BANNERTOOL" makesmdh -s "$APP_TITLE" -l "$APP_DESCRIPTION" -p "$APP_AUTHOR" \
	-i "$ICON_PNG" -f "$SMDH_FLAGS" -o "$WORK/icon.icn"
run "banner.bnr (bannertool makebanner)" \
	"$BANNERTOOL" makebanner -i "$BANNER_PNG" -a "$BANNER_WAV" -o "$WORK/banner.bnr"
# HOME Menu plays the banner CWAV only if it has 2 channels and lasts <= 3 s (3dbrew, CBMD);
# a mono CWAV is accepted by bannertool but comes out on the console as intermittent beeps.
# le32 <file> <offset>: little-endian u32 (u8/u16 fields are read by masking)
le32() { od -An -tu4 -j "$2" -N 4 "$1" | tr -d ' \n'; }
BNR=$WORK/banner.bnr
CWAV_OFF=$(le32 "$BNR" $((0x84)))
[ "$(head -c $((CWAV_OFF + 4)) "$BNR" | tail -c 4)" = "CWAV" ] || die "banner.bnr: no CWAV at offset $CWAV_OFF"
INFO=$((CWAV_OFF + $(le32 "$BNR" $((CWAV_OFF + 0x18)))))
CWAV_ENC=$(( $(le32 "$BNR" $((INFO + 8))) & 0xFF ))
CWAV_RATE=$(le32 "$BNR" $((INFO + 0xC)))
CWAV_FRAMES=$(le32 "$BNR" $((INFO + 0x14)))
CWAV_CHANNELS=$(le32 "$BNR" $((INFO + 0x1C)))
[ "$CWAV_CHANNELS" -eq 2 ] \
	|| die "banner sound must be stereo, $BANNER_WAV gives $CWAV_CHANNELS channel(s) (HOME Menu beeps on mono)"
[ "$CWAV_RATE" -gt 0 ] && [ $((CWAV_FRAMES * 10)) -le $((CWAV_RATE * 30)) ] \
	|| die "banner sound must be <= 3.0 s, $BANNER_WAV is $CWAV_FRAMES frames at $CWAV_RATE Hz"
say "   banner CWAV: encoding $CWAV_ENC, $CWAV_CHANNELS ch, $CWAV_RATE Hz, $CWAV_FRAMES frames"
# Two makerom passes instead of one -f cia -elf: the CXI (NCCH) is byte-reproducible and the
# content ID is fixed to 0 (a one-pass build picks a random one). The CIA still differs per run
# in the ticket ID, which makerom always randomises.
if [ "$EXEFS_LOGO" = 1 ]; then
	EXEFS_LOGO_ARG=-exefslogo
	LOGO_PLACE="exefs:/logo"
else
	EXEFS_LOGO_ARG=
	LOGO_PLACE="NCCH logo region"
fi
say "   logo: $LOGO_BIN -> $LOGO_PLACE"
run "arx.cxi (makerom, test keys)" \
	"$MAKEROM" -f cxi -o "$WORK/arx.cxi" -elf "$WORK/arx.elf" -rsf "$RSF" \
	-icon "$WORK/icon.icn" -banner "$WORK/banner.bnr" -logo "$LOGO_BIN" $EXEFS_LOGO_ARG -target t
run "arx.cia (makerom, test keys)" \
	"$MAKEROM" -f cia -o "$WORK/arx.cia" -content "$WORK/arx.cxi:0:0" -target t

for f in arx.smdh arx.3dsx icon.icn banner.bnr arx.cxi arx.cia; do
	[ -s "$WORK/$f" ] || die "tool produced no $f (log: $LOG)"
done

# Parse the CIA back and check what matters. -y verifies hashes; the ticket, TMD and
# AccessDesc signatures are expected to FAIL against retail certs (test keys).
say "== check arx.cia (ctrtool -y)"
INFO=$WORK/arx.cia.txt
"$CTRTOOL" -y "$WORK/arx.cia" > "$INFO" 2>&1 || { cat "$INFO" >> "$LOG"; die "ctrtool cannot parse arx.cia (log: $LOG)"; }
cat "$INFO" >> "$LOG"
expect() {
	grep -Eq -e "$1" "$INFO" || die "arx.cia check failed, no match for '$1' (log: $LOG)"
}
expect '^System mode \(New3DS\):.*AppMemory: 124MB'
expect '^CPU Speed \(New3DS\):[[:space:]]*804MHz'
expect '^Enable L2 Cache:[[:space:]]*YES'
expect '^Program id:[[:space:]]*000400000fa8c300'
expect '> Direct SDMC[[:space:]]*$'
expect '> Direct SDMC \(Write Only\)'
expect '^Exheader hash: \(GOOD\)'
expect '^ExeFS hash: \(GOOD\)'
expect '\\- Hash: \(GOOD\)'
if grep -Eiq 'hash: \(FAIL\)' "$INFO"; then
	die "arx.cia has a broken hash (log: $LOG)"
fi
# The logo must be $LOGO_BIN byte for byte in exactly one place: exefs:/logo with -exefslogo
# (the NCCH logo region is then empty), otherwise the NCCH logo region (whose header hash ctrtool
# -y checked above) and no exefs:/logo. Without a logo makerom builds a CIA that fails at launch.
"$CTRTOOL" -t ncch --exefsdir="$WORK/exefs" --logo="$WORK/ncch-logo.bin" "$WORK/arx.cxi" >> "$LOG" 2>&1 \
	|| die "ctrtool cannot extract the ExeFS of arx.cxi (log: $LOG)"
LOGO_SHA=$(sha256 "$LOGO_BIN")
if [ "$EXEFS_LOGO" = 1 ]; then
	[ -f "$WORK/exefs/logo.bin" ] && [ "$(sha256 "$WORK/exefs/logo.bin")" = "$LOGO_SHA" ] \
		|| die "arx.cxi: exefs:/logo is missing or differs from $LOGO_BIN (log: $LOG)"
	[ ! -s "$WORK/ncch-logo.bin" ] || die "arx.cxi: unexpected NCCH logo region next to exefs:/logo (log: $LOG)"
	expect '^Logo hash:[[:space:]]*0{64}[[:space:]]*$'
else
	[ ! -e "$WORK/exefs/logo.bin" ] || die "arx.cxi: unexpected exefs:/logo with EXEFS_LOGO=0 (log: $LOG)"
	[ -f "$WORK/ncch-logo.bin" ] && [ "$(sha256 "$WORK/ncch-logo.bin")" = "$LOGO_SHA" ] \
		|| die "arx.cxi: NCCH logo region is missing or differs from $LOGO_BIN (log: $LOG)"
	LOGO_SHA_UC=$(printf '%s' "$LOGO_SHA" | tr '[:lower:]' '[:upper:]')
	expect "^Logo hash: \\(GOOD\\)[[:space:]]*$LOGO_SHA_UC"
fi

tool_version() { "$1" 2>&1 | head -n 1 || true; }
{
	echo "date_utc: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
	echo "elf: $BUILD/arx.elf"
	echo "elf_sha256: $ELF_SHA"
	echo "rsf_sha256: $(sha256 "$RSF")"
	echo "logo_sha256: $LOGO_SHA ($LOGO_PLACE, from $LOGO_BIN)"
	echo "cxi_sha256: $(sha256 "$WORK/arx.cxi") (NCCH inside arx.cia; reproducible, unlike the CIA itself)"
	echo "makerom: $MAKEROM ($(tool_version "$MAKEROM"))"
	echo "ctrtool: $CTRTOOL ($(tool_version "$CTRTOOL"))"
	echo "bannertool: $BANNERTOOL ($(tool_version "$BANNERTOOL"))"
	echo "smdhtool: $SMDHTOOL"
	echo "3dsxtool: $TOOL3DSX"
	for f in arx.3dsx arx.cia arx.smdh icon.icn banner.bnr; do
		echo "$f: $(wc -c < "$WORK/$f" | tr -d ' ') bytes, sha256 $(sha256 "$WORK/$f")"
	done
} > "$WORK/BUILDINFO.txt"

for f in $OUTPUTS; do
	mv -f "$WORK/$f" "$OUT/$f"
done

say "== done: $OUT"
ls -l "$OUT/arx.cia" "$OUT/arx.3dsx" >&2
printf '%s\n' "$OUT/arx.cia" "$OUT/arx.3dsx"
