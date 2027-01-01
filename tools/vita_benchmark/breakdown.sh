#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
exec sh tools/vita_benchmark/isolate.sh "${1:-phases46}" "${2:-break46}" phases
