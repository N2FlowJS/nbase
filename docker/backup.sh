#!/bin/sh
set -eu

repo_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
# Match Compose precedence: explicitly exported values override .env.
env_server_url_set=${NBASE_SERVER_URL+x}; env_server_url=${NBASE_SERVER_URL-}
env_backup_url_set=${NBASE_BACKUP_URL+x}; env_backup_url=${NBASE_BACKUP_URL-}
env_backup_dir_set=${NBASE_BACKUP_DIR+x}; env_backup_dir=${NBASE_BACKUP_DIR-}
env_port_set=${STUDIO_PORT+x}; env_port=${STUDIO_PORT-}
env_api_key_set=${NBASE_API_KEY+x}; env_api_key=${NBASE_API_KEY-}
if [ -f "$repo_dir/.env" ]; then
  set -a
  # .env is a shell-compatible configuration file, like the supplied example.
  . "$repo_dir/.env"
  set +a
fi
[ "$env_server_url_set" = x ] && NBASE_SERVER_URL=$env_server_url
[ "$env_backup_url_set" = x ] && NBASE_BACKUP_URL=$env_backup_url
[ "$env_backup_dir_set" = x ] && NBASE_BACKUP_DIR=$env_backup_dir
[ "$env_port_set" = x ] && STUDIO_PORT=$env_port
[ "$env_api_key_set" = x ] && NBASE_API_KEY=$env_api_key

base_url=${NBASE_SERVER_URL:-${NBASE_BACKUP_URL:-http://127.0.0.1:${STUDIO_PORT:-1307}}}
backup_dir=${NBASE_BACKUP_DIR:-$repo_dir/backups}
backup_bin=${NBASE_BACKUP_BIN:-$(command -v nbase-backup || printf '%s/build/nbase-backup' "$repo_dir")}
exec "$backup_bin" backup "$base_url" "$backup_dir"
