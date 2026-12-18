#!/usr/bin/env bash
# Create an analysis directory that uses the framework code from this "Master" directory.
#
# Usage:  <Master>/scripts/setup_analysis.sh <analysisDir>
#
# In <analysisDir>:
#   macros/ include/ scripts/ tests/  -> symbolic links to the Master directory (code is shared, updates apply to all analyses)
#   Readme.txt                        -> symbolic link
#   config/                           -> copies of the Master config templates (analysis specific, edit freely)
#   input/                            -> put the Hyperloop AnalysisResults.root files here
#   output/, build/, test/            -> created by run.sh (results, ACLiC libraries, toy files)
#
# Afterwards:
#   cd <analysisDir>
#   scripts/run.sh config/template_PCMPCM.json all Pi0
#
# Running the script again on an existing analysis directory adds missing links / config files and never
# overwrites existing files.

set -euo pipefail

MASTER="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")/.." && pwd -P)"

if [[ $# -ne 1 ]]; then
  sed -n '2,20p' "${BASH_SOURCE[0]}"
  exit 1
fi

TARGET="$(python3 -c 'import os, sys; print(os.path.realpath(sys.argv[1]))' "$1")"
if [[ "$TARGET" == "$MASTER" || "$TARGET" == "$MASTER"/* ]]; then
  echo "ERROR: the analysis directory must be outside of the Master directory ($MASTER)" >&2
  exit 1
fi
mkdir -p "$TARGET"

link() {
  local name="$1"
  local dest="$TARGET/$name"
  if [[ -L "$dest" ]]; then
    if [[ "$(readlink -f "$dest")" == "$MASTER/$name" ]]; then
      echo "  ok      $name (already linked)"
    else
      echo "  WARNING $name links to $(readlink "$dest"), not to the Master directory -> left unchanged" >&2
    fi
  elif [[ -e "$dest" ]]; then
    echo "  WARNING $name exists and is not a link -> left unchanged" >&2
  else
    ln -s "$MASTER/$name" "$dest"
    echo "  linked  $name -> $MASTER/$name"
  fi
}

echo "[setup_analysis] Master:   $MASTER"
echo "[setup_analysis] analysis: $TARGET"
for name in macros include scripts tests Readme.txt .clang-format; do
  [[ -e "$MASTER/$name" ]] && link "$name"
done

mkdir -p "$TARGET/config" "$TARGET/input"
for cfg in "$MASTER"/config/*.json; do
  dest="$TARGET/config/$(basename "$cfg")"
  if [[ -e "$dest" ]]; then
    echo "  ok      config/$(basename "$cfg") (exists, not overwritten)"
  else
    cp "$cfg" "$dest"
    echo "  copied  config/$(basename "$cfg")"
  fi
done

cat << EOF
[setup_analysis] done. Next steps:
  cd $TARGET
  # copy the Hyperloop outputs to input/ and adapt config/template_PCMPCM.json (name, input, eventNormalization, ...)
  scripts/run.sh config/template_PCMPCM.json all Pi0,Eta
  # validation of the installation with the toy:
  scripts/run.sh config/toy_PCMPCM.json toy,all Pi0
EOF
