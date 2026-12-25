#!/bin/sh
set -eu

repo_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
backup_bin=${NBASE_BACKUP_BIN:-$(command -v nbase-backup || printf '%s/build/nbase-backup' "$repo_dir")}
exec "$backup_bin" verify "$@"
