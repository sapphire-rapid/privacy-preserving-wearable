#!/usr/bin/env bash
# size_report.sh - flash/RAM usage of every firmware in the paper, as a
# paper-ready markdown table (docs/resource_usage.md).
#
# Clean-builds (WERROR=1, UF2_SOFTDEV=DROP, each app's own default BOARD):
#   mesh_node ROLE=hr, mesh_node ROLE=relay, mesh_br, fall_imu,
#   power_profile (serial) and power_profile BATTERY=1
# then reads, per ELF:
#   text/data/bss       arm-none-eabi-size (Berkeley: bss includes the ISR stack)
#   flash used          text + data (the .data load image lives in flash)
#   RAM used (static)   data + bss (all thread stacks are static in RIOT;
#                       the heap is whatever is left, not counted as used)
#   flash/RAM available the 'rom' / 'ram' regions in the linker map's
#                       "Memory Configuration", i.e. what the linker was really
#                       given (rom starts after the 4 kB MBR and ends below the
#                       UF2 bootloader), not the chip's nominal 1 MB / 256 kB
# and the per-object sizes of the reused fall model (pipeline.o: 9 features +
# LR inlined) and sensor drivers (imu.o, max30102_hr.o) from their home apps.
#
# usage: tools/size_report.sh [output.md]     (default docs/resource_usage.md)
# env:   RIOTBASE (default ~/riotproject), JOBS (default nproc)
set -euo pipefail

REPO="$(cd "$(dirname "$0")/.." && pwd)"
FW="$REPO/firmware"
OUT="${1:-$REPO/docs/resource_usage.md}"
RIOTBASE="${RIOTBASE:-$HOME/riotproject}"
JOBS="${JOBS:-$(nproc)}"
export RIOTBASE

SIZE=arm-none-eabi-size
NM=arm-none-eabi-nm
XIAO=seeedstudio-xiao-nrf52840-sense

# name | app dir | extra make args | bin dir (relative to app dir) | elf name
BUILDS=(
  "mesh_node (ROLE=hr)|mesh/mesh_node|ROLE=hr|bin/$XIAO-hr|mesh_node"
  "mesh_node (ROLE=relay)|mesh/mesh_node|ROLE=relay|bin/$XIAO-relay|mesh_node"
  "mesh_br|mesh/mesh_br||bin/nrf52840dongle|mesh_br"
  "fall_imu|fall_imu||bin/$XIAO|fall_imu"
  "power_profile (serial)|power_profile||bin/$XIAO-serial|power_profile"
  "power_profile (BATTERY=1)|power_profile|BATTERY=1|bin/$XIAO-battery|power_profile"
)

die() { echo "size_report: $*" >&2; exit 1; }

# region length (bytes) of 'rom' or 'ram' from the map's Memory Configuration
map_region() {  # map region
  awk -v r="$2" '
    /^Memory Configuration/ { m = 1; next }
    m && /^Linker script and memory map/ { exit }
    m && $1 == r { print strtonum($3); exit }' "$1"
}

board_of() {  # app dir -> BOARD the Makefile defaults to
  make -s -C "$FW/$1" $2 info-debug-variable-BOARD 2>/dev/null | tail -1
}

rows=()
for b in "${BUILDS[@]}"; do
  IFS='|' read -r name dir args bindir elf <<<"$b"
  echo ">> building $name" >&2
  # shellcheck disable=SC2086
  make -C "$FW/$dir" $args WERROR=1 UF2_SOFTDEV=DROP clean >/dev/null \
    || die "clean failed: $name"
  # shellcheck disable=SC2086
  make -C "$FW/$dir" $args WERROR=1 UF2_SOFTDEV=DROP -j"$JOBS" all >/dev/null \
    || die "build failed: $name"
  e="$FW/$dir/$bindir/$elf.elf"
  m="$FW/$dir/$bindir/$elf.map"
  [[ -f $e && -f $m ]] || die "missing $e or $m"
  read -r text data bss _ < <($SIZE -B "$e" | awk 'NR == 2')
  rom=$(map_region "$m" rom); ram=$(map_region "$m" ram)
  [[ -n $rom && -n $ram ]] || die "no rom/ram region in $m"
  board=$(board_of "$dir" "$args")
  rows+=("$name|$board|$text|$data|$bss|$rom|$ram")
done

# ---- per-object sizes (from the apps that own the code) -----------------------
FALL_OBJ="$FW/fall_imu/bin/$XIAO/application_fall_imu"
HR_OBJ="$FW/mesh/mesh_node/bin/$XIAO-hr/application_mesh_node"
objs=(
  "pipeline.o|fall_imu|ring buffer + 9 features + LR (thr 0.835), features/LR inlined from fall_features.h|$FALL_OBJ/pipeline.o"
  "imu.o|fall_imu|LSM6DS3TR-C DRDY sampler thread + 256-sample ring (26 Hz)|$FALL_OBJ/imu.o"
  "max30102_hr.o|mesh_node (ROLE=hr)|MAX30102 driver/init + FIFO drain + HR peak detector|$HR_OBJ/max30102_hr.o"
)
objrows=()
for o in "${objs[@]}"; do
  IFS='|' read -r oname app what path <<<"$o"
  [[ -f $path ]] || die "missing $path"
  read -r t d z _ < <($SIZE -B "$path" | awk 'NR == 2')
  objrows+=("$oname|$app|$what|$t|$d|$z")
done

# symbol breakdown of the fall model inside pipeline.o (sizes in hex from nm -S)
sym() { $NM -S "$1" | awk -v s="$2" '$4 == s { print strtonum("0x" $2) }'; }
P="$FALL_OBJ/pipeline.o"
push=$(sym "$P" fall_pipe_push); reset=$(sym "$P" fall_pipe_reset)
stdp=$(sym "$P" fall_std_pop)
coef=$(( $(sym "$P" FALL_MEAN) + $(sym "$P" FALL_SCALE) + $(sym "$P" FALL_COEF) ))
# the listed symbols must survive --gc-sections in the owning app
fall_syms=$($NM "$FW/fall_imu/bin/$XIAO/fall_imu.elf")
hr_syms=$($NM "$FW/mesh/mesh_node/bin/$XIAO-hr/mesh_node.elf")
for s in fall_pipe_push fall_pipe_reset fall_std_pop FALL_MEAN FALL_SCALE FALL_COEF; do
  grep -q " $s\$" <<<"$fall_syms" || die "$s not linked in fall_imu.elf"
done
for s in hr_init hr_poll; do
  grep -q " $s\$" <<<"$hr_syms" || die "$s not linked in mesh_node.elf"
done
pipe_ram=$(sym "$FW/power_profile/bin/$XIAO-serial/application_power_profile/main.o" _pipe)

# ---- toolchain / RIOT provenance -----------------------------------------------
riot_rev=$(git -C "$RIOTBASE" rev-parse --short=10 HEAD)
riot_dirty=$(git -C "$RIOTBASE" status --porcelain --untracked-files=no | wc -l)
riot_desc=$(git -C "$RIOTBASE" describe --always --tags 2>/dev/null || echo "$riot_rev")
gcc_ver=$(arm-none-eabi-gcc --version | head -1)
repo_rev=$(git -C "$REPO" rev-parse --short=10 HEAD)
repo_dirty=$(git -C "$REPO" status --porcelain --untracked-files=no -- firmware | wc -l)

pct() { awk -v a="$1" -v b="$2" 'BEGIN { printf "%.1f", 100 * a / b }'; }
fmt() { printf "%'d" "$1"; }

mkdir -p "$(dirname "$OUT")"
{
  echo "# Resource usage of the wearable firmware"
  echo
  echo "Generated by \`tools/size_report.sh\` on $(date -u +%Y-%m-%d) from repo commit \`$repo_rev\`$([[ $repo_dirty -gt 0 ]] && echo ' (firmware tree modified)')."
  echo
  echo "- RIOT: \`$riot_rev\` (\`$riot_desc\`)$([[ $riot_dirty -gt 0 ]] && echo ' **(RIOT tree modified!)**')"
  echo "- Compiler: \`$gcc_ver\`, newlib-nano"
  echo "- Build: \`WERROR=1 UF2_SOFTDEV=DROP\`, \`DEVELHELP=1\` (each app's default), \`-Os\` (RIOT default)"
  echo
  echo "## Flash and RAM per firmware"
  echo
  echo "| Firmware | Board | text (B) | data (B) | bss (B) | Flash used (B) | Flash avail. (B) | Flash % | RAM used (B) | RAM avail. (B) | RAM % |"
  echo "|---|---|--:|--:|--:|--:|--:|--:|--:|--:|--:|"
  for r in "${rows[@]}"; do
    IFS='|' read -r name board text data bss rom ram <<<"$r"
    fl=$((text + data)); rm_=$((data + bss))
    echo "| $name | $board | $(fmt "$text") | $(fmt "$data") | $(fmt "$bss") | $(fmt $fl) | $(fmt "$rom") | $(pct $fl "$rom") | $(fmt $rm_) | $(fmt "$ram") | $(pct $rm_ "$ram") |"
  done
  echo
  echo "Flash used = text + data (the initialised-data image is stored in flash). RAM used = data + bss,"
  echo "the static footprint including the ISR stack and all thread stacks (statically allocated in RIOT);"
  echo "the remainder of RAM is heap and is not counted. \"Available\" is the \`rom\`/\`ram\` region the"
  echo "linker was given (map file *Memory Configuration*): on the XIAO with the Adafruit UF2 bootloader"
  echo "and \`UF2_SOFTDEV=DROP\`, the application flash starts at 0x1000 (after the MBR) and ends below the"
  echo "bootloader; the nRF52840 dongle uses its own bootloader layout. text includes \`.ARM.exidx\`."
  echo
  echo "## Per-object size of the reused fall model and sensor drivers"
  echo
  echo "| Object | Built in | Contents | text (B) | data (B) | bss (B) |"
  echo "|---|---|---|--:|--:|--:|"
  for r in "${objrows[@]}"; do
    IFS='|' read -r oname app what t d z <<<"$r"
    echo "| \`$oname\` | $app | $what | $(fmt "$t") | $(fmt "$d") | $(fmt "$z") |"
  done
  echo
  echo "Fall model breakdown inside \`pipeline.o\` (\`arm-none-eabi-nm -S\`): \`fall_pipe_push\` (9 features"
  echo "+ standardisation + LR + trigger, inlined) $(fmt "$push") B, \`fall_pipe_reset\` $(fmt "$reset") B,"
  echo "\`fall_std_pop\` $(fmt "$stdp") B, model parameters (\`FALL_MEAN\`, \`FALL_SCALE\`, \`FALL_COEF\`: 3 x 9 float32)"
  echo "$(fmt "$coef") B. The pipeline state (\`fall_pipe_t\`: 52-sample window ring, 78-sample confirm"
  echo "ring and scratch copies) is allocated by the caller: $(fmt "$pipe_ram") B of bss."
  echo "Object sizes are as compiled (\`-ffunction-sections\`, before \`--gc-sections\`); every symbol listed"
  echo "above is present in the linked \`fall_imu.elf\` / \`mesh_node.elf\` (checked by this script)."
} >"$OUT"

echo ">> wrote $OUT" >&2
