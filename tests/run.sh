#!/bin/sh
# Builds and runs the plugin's tests on this computer, with the stubs in tests/stubs standing in
# for the Vita's system functions. Needs a C compiler (cc); no VitaSDK.
set -e
cd "$(dirname "$0")"
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT

CFLAGS="-std=c99 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE -DTOML_ERROR_MESSAGES=1 -g -fsanitize=address,undefined -I stubs -I ../src"
TOML="../src/toml.c"

failed=0
cc $CFLAGS -Wall -o "$out/config" test_config.c ../src/config.c stubs/stubs.c $TOML 2>"$out/config.log" || { cat "$out/config.log"; exit 1; }
"$out/config" || failed=1
cc $CFLAGS -Wall -o "$out/builds" test_builds.c ../src/builds.c stubs/stubs.c || exit 1
"$out/builds" || failed=1
# The app's files (app/src/model.c): config.txt, the saved servers, patchwork.yaml, PARAM.SFO
cc $CFLAGS -Wall -Wextra -o "$out/app_model" ../app/tests/test_model.c ../app/src/model.c -lz || exit 1
"$out/app_model" || failed=1
exit $failed
