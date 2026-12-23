#!/bin/sh
# Runs the plugin's own code against a mock of the SideQuest game API, on a
# stand-in for the engine (StandIn.h): no Unreal needed, only python3, a C++20
# compiler and libcurl.
set -eu
cd "$(dirname "$0")"
build="$(mktemp -d)"
server=
trap 'kill $server 2>/dev/null || true; rm -rf "$build"' EXIT

# Every engine header the plugin includes is the stand-in.
source=../Source/SideQuest
sed -n 's/^#include "\(.*\)"$/\1/p' "$source"/*/*.h "$source"/*/*.cpp | sort -u | while read -r header; do
	[ -e "$source/Public/$header" ] && continue
	mkdir -p "$build/include/$(dirname "$header")"
	echo '#include "StandIn.h"' >"$build/include/$header"
done
jobs=
for file in "$source"/Private/*.cpp Tests.cpp; do
	"${CXX:-c++}" -std=c++20 -g -Wall -Wextra -Wshadow -Werror ${CXXFLAGS--fsanitize=address,undefined} \
		-I. -I"$build/include" -I"$source/Public" -c "$file" -o "$build/$(basename "$file" .cpp).o" &
	jobs="$jobs $!"
done
for job in $jobs; do wait "$job"; done
"${CXX:-c++}" ${CXXFLAGS--fsanitize=address,undefined} "$build"/*.o -lcurl -o "$build/tests"

mkfifo "$build/url"
python3 mock_server.py >"$build/url" &
server=$!
read -r MOCK_API_URL <"$build/url"
export MOCK_API_URL
"$build/tests" "$@"
