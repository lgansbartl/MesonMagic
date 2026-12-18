#!/usr/bin/env bash
# Steering script of the neutral-meson framework.
#
# Usage:
#   scripts/run.sh <config.json> [steps] [mesons] [run-id]
#
#   steps  : comma-separated list of extract, correct, plot, ratio, toy
#            or all (= extract,correct,plot)
#            [default: all]
#
#   mesons : comma-separated list, e.g. Pi0,Eta,Pi0EtaBinning
#            [default: Pi0,Eta]
#
#   run-id : optional existing run ID that should be reused.
#            If omitted, a new timestamped run directory is created.
#
# Examples:
#
#   # New complete run
#   scripts/run.sh config/PCMDalitzEE.json all Eta
#
#   # New extraction-only run
#   scripts/run.sh config/PCMDalitzEE.json extract Eta
#
#   # Re-run plotting for an existing run
#   scripts/run.sh config/PCMDalitzEE.json plot Eta 2026-12-18_143205
#
#   # Full chain including eta/pi0 ratio
#   scripts/run.sh config/PCMDalitzEE.json all,ratio Pi0,Eta,Pi0EtaBinning
#
# All relative paths are relative to the framework base directory.
#
# Every new run creates:
#
#   <outputDir>/<timestamp>/
#     config.json
#     run_info.txt
#     ...
#
# The config.json stored there is the actual configuration passed to the
# analysis macros. Its outputDir is changed to the timestamped run directory.
#
# If ROOT is not available, the script re-executes itself inside the alienv
# ROOT environment (package from $NMFW_ROOT_PACKAGE, default ROOT/latest;
# alibuild work dir from $ALIBUILD_WORK_DIR, default ~/alice/sw).

set -euo pipefail


# --------------------------------------------------------------------------------------------------
# Framework directory and arguments
# --------------------------------------------------------------------------------------------------

BASEDIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$BASEDIR"

if [[ $# -lt 1 ]]; then
  sed -n '2,35p' "${BASH_SOURCE[0]}"
  exit 1
fi

CONFIG="$1"
STEPS="${2:-all}"
MESONS="${3:-Pi0,Eta}"
RUN_REF="${4:-}"


# --------------------------------------------------------------------------------------------------
# ROOT environment
# --------------------------------------------------------------------------------------------------

if ! command -v root > /dev/null 2>&1; then
  if [[ -n "${NMFW_IN_ALIENV:-}" ]]; then
    echo "ERROR: ROOT not found even inside alienv" >&2
    exit 1
  fi

  export ALIBUILD_WORK_DIR="${ALIBUILD_WORK_DIR:-$HOME/alice/sw}"
  PKG="${NMFW_ROOT_PACKAGE:-ROOT/latest}"

  echo "[run.sh] ROOT not in PATH -> loading $PKG via alienv"

  export NMFW_IN_ALIENV=1
  exec alienv setenv "$PKG" -c "$BASEDIR/scripts/run.sh" "$@"
fi


# --------------------------------------------------------------------------------------------------
# Check input
# --------------------------------------------------------------------------------------------------

[[ -f "$CONFIG" ]] || {
  echo "ERROR: config $CONFIG not found" >&2
  exit 1
}

# Expand "all" into the standard processing chain.
[[ "$STEPS" == *all* ]] && STEPS="${STEPS//all/extract,correct,plot}"


# --------------------------------------------------------------------------------------------------
# Determine base output directory from the JSON configuration
# --------------------------------------------------------------------------------------------------

BASE_OUTPUT_DIR="$(
  sed -n \
    's/^[[:space:]]*"outputDir"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' \
    "$CONFIG" |
    head -n 1
)"

[[ -n "$BASE_OUTPUT_DIR" ]] || {
  echo "ERROR: could not determine outputDir from $CONFIG" >&2
  exit 1
}


# --------------------------------------------------------------------------------------------------
# Create a new run or reuse an existing one
# --------------------------------------------------------------------------------------------------

if [[ -n "$RUN_REF" ]]; then

  # Existing run requested.
  #
  # The user may give either only the run ID:
  #
  #   2026-12-18_143205
  #
  # or a complete path:
  #
  #   output/pp136_PCMDalitzEE/2026-12-18_143205

  if [[ "$RUN_REF" == */* ]]; then
    RUN_DIR="$RUN_REF"
  else
    RUN_DIR="${BASE_OUTPUT_DIR}/${RUN_REF}"
  fi

  [[ -d "$RUN_DIR" ]] || {
    echo "ERROR: run directory $RUN_DIR does not exist" >&2
    exit 1
  }

  RUN_ID="$(basename "$RUN_DIR")"
  RUN_CONFIG="${RUN_DIR}/config.json"

  [[ -f "$RUN_CONFIG" ]] || {
    echo "ERROR: run configuration $RUN_CONFIG does not exist" >&2
    exit 1
  }

  echo "[run.sh] reusing existing run:"
  echo "[run.sh]   $RUN_DIR"

else

  # Create a unique run ID.
  RUN_ID="$(date +'%Y-%m-%d_%H%M')"

  RUN_DIR="${BASE_OUTPUT_DIR}/${RUN_ID}"
  RUN_CONFIG="${RUN_DIR}/config.json"

  mkdir -p "$RUN_DIR"

    # "latest" always points to the newest run
    ln -sfn "$RUN_ID" "${BASE_OUTPUT_DIR}/latest"

  # Escape characters that have a special meaning in the sed replacement.
  RUN_DIR_SED="${RUN_DIR//&/\\&}"
  RUN_DIR_SED="${RUN_DIR_SED//|/\\|}"

  # Create the exact config used for this run.
  #
  # Only outputDir is changed:
  #
  #   output/pp136_PCMDalitzEE
  #
  # becomes e.g.
  #
  #   output/pp136_PCMDalitzEE/2026-12-18_143205

  sed \
    "s|^\([[:space:]]*\"outputDir\"[[:space:]]*:[[:space:]]*\)\"[^\"]*\"|\1\"${RUN_DIR_SED}\"|" \
    "$CONFIG" > "$RUN_CONFIG"

  echo "[run.sh] created new run:"
  echo "[run.sh]   $RUN_DIR"

fi


# --------------------------------------------------------------------------------------------------
# Run information / provenance
# --------------------------------------------------------------------------------------------------

RUN_INFO="${RUN_DIR}/run_info.txt"

GIT_COMMIT="$(git rev-parse HEAD 2>/dev/null || echo "unknown")"
GIT_BRANCH="$(git rev-parse --abbrev-ref HEAD 2>/dev/null || echo "unknown")"

if [[ -n "$(git status --porcelain 2>/dev/null || true)" ]]; then
  GIT_DIRTY="yes"
else
  GIT_DIRTY="no"
fi

ROOT_VERSION="$(root-config --version 2>/dev/null || echo "unknown")"

# Store the command in a shell-readable form.
COMMAND_LINE="$(printf '%q ' "$0" "$@")"


if [[ ! -f "$RUN_INFO" ]]; then

  cat > "$RUN_INFO" <<EOF
Neutral Meson Framework - Run Information
=========================================

Run ID:              $RUN_ID
Created:             $(date '+%Y-%m-%d %H:%M:%S %Z')

Framework directory: $BASEDIR
Source config:       $CONFIG
Run config:          $RUN_CONFIG
Run directory:       $RUN_DIR

Git branch:          $GIT_BRANCH
Git commit:          $GIT_COMMIT
Git dirty:           $GIT_DIRTY

ROOT version:        $ROOT_VERSION
Host:                $(hostname)
User:                ${USER:-unknown}

Initial steps:       $STEPS
Initial mesons:      $MESONS
Initial command:     $COMMAND_LINE
EOF

else

  # If an existing run is reused, keep the original information and append
  # the additional invocation instead of overwriting it.

  cat >> "$RUN_INFO" <<EOF


Additional Invocation
---------------------

Date:                $(date '+%Y-%m-%d %H:%M:%S %Z')
Steps:               $STEPS
Mesons:              $MESONS
Command:             $COMMAND_LINE

Git branch:          $GIT_BRANCH
Git commit:          $GIT_COMMIT
Git dirty:           $GIT_DIRTY
ROOT version:        $ROOT_VERSION
EOF

fi


# --------------------------------------------------------------------------------------------------
# ROOT helper
# --------------------------------------------------------------------------------------------------

mkdir -p build

runroot() {
  # Compile with ACLiC (+), objects go to build/
  root -l -b -q \
    -e 'gSystem->SetBuildDir("build", true);' \
    "$1"
}

has_step() {
  [[ ",$STEPS," == *",$1,"* ]]
}


# --------------------------------------------------------------------------------------------------
# Toy input
# --------------------------------------------------------------------------------------------------

if has_step toy; then
  echo "===== toy input ====="
  runroot 'tests/MakeToyInput.cxx+("test/input")'
fi


# --------------------------------------------------------------------------------------------------
# Meson processing
# --------------------------------------------------------------------------------------------------

IFS=',' read -ra MESONLIST <<< "$MESONS"

for MESON in "${MESONLIST[@]}"; do

  if has_step extract; then

    echo "===== ExtractSignal $MESON data ====="
    runroot \
      "macros/ExtractSignal.cxx+(\"$RUN_CONFIG\", \"$MESON\", \"data\")"

    echo "===== ExtractSignal $MESON mc ====="
    runroot \
      "macros/ExtractSignal.cxx+(\"$RUN_CONFIG\", \"$MESON\", \"mc\")"

  fi


  if has_step correct; then

    echo "===== CorrectSignal $MESON ====="
    runroot \
      "macros/CorrectSignal.cxx+(\"$RUN_CONFIG\", \"$MESON\")"

  fi


  if has_step plot; then

    echo "===== Plotting $MESON ====="

    runroot \
      "macros/Plotting.cxx+(\"$RUN_CONFIG\", \"$MESON\", \"extract\")"

    runroot \
      "macros/Plotting.cxx+(\"$RUN_CONFIG\", \"$MESON\", \"correct\")"

  fi

done


# --------------------------------------------------------------------------------------------------
# Meson ratios
# --------------------------------------------------------------------------------------------------

if has_step ratio; then

  echo "===== meson ratios ====="

  runroot \
    "macros/MesonRatio.cxx+(\"$RUN_CONFIG\")"

fi


# --------------------------------------------------------------------------------------------------
# Done
# --------------------------------------------------------------------------------------------------

echo
echo "[run.sh] done"
echo "[run.sh] run directory:"
echo "[run.sh]   $RUN_DIR"
echo "[run.sh] configuration:"
echo "[run.sh]   $RUN_CONFIG"
echo "[run.sh] run information:"
echo "[run.sh]   $RUN_INFO"
