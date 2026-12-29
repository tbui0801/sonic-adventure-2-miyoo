#!/bin/sh
# make.sh [TARGET]: build in the container, and show only what went wrong
cd "$(dirname "$0")/.." || exit 1
caffeinate -i docker run --rm --cpus 3 -v "$PWD:/w" -w /w sa2-miyoo-build sh -c "make -k -j4 $* 2>&1" | grep -vE '^(arm-linux-gnueabihf-|echo|sed|mkdir)' | grep -E -A4 'error|undefined|cannot|Error' | head -${LINES_SHOWN:-40}
