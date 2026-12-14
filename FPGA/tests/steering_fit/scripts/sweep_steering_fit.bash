#!/usr/bin/env bash
set -euo pipefail

script_dir=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
tests_dir=$(cd "$script_dir/../.." && pwd)
project_dir=$(cd "$tests_dir/../.." && pwd)
fit_dir="$project_dir/Firmware/EFES_FW_HumanSide/customLibs/b2ac"
cordic_dir="$tests_dir/cordic/model"

build_dir=$(mktemp -d)
trap 'rm -rf "$build_dir"' EXIT

"${CC:-cc}" -std=c11 -O2 -Wall -Wextra \
    -I"$fit_dir" -I"$cordic_dir" \
    "$script_dir/../model/main_sweep.c" "$cordic_dir/cordic.c" \
    "$fit_dir/EllipseFit_double.c" "$fit_dir/Eigenmethods_double.c" \
    "$fit_dir/EllipseFit.c" -lm -o "$build_dir/sweep_steering_fit"

"$build_dir/sweep_steering_fit" "$@"
