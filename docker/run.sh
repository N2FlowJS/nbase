#!/bin/sh
set -eu

repo_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$repo_dir"

# Match Compose precedence: explicitly exported values override .env.
env_image_set=${NBASE_IMAGE+x}; env_image=${NBASE_IMAGE-}
env_container_set=${NBASE_CONTAINER+x}; env_container=${NBASE_CONTAINER-}
env_volume_set=${NBASE_VOLUME+x}; env_volume=${NBASE_VOLUME-}
env_port_set=${STUDIO_PORT+x}; env_port=${STUDIO_PORT-}
env_bind_set=${STUDIO_BIND+x}; env_bind=${STUDIO_BIND-}
env_dim_set=${NBASE_DIM+x}; env_dim=${NBASE_DIM-}
env_metric_set=${NBASE_METRIC+x}; env_metric=${NBASE_METRIC-}
env_workers_set=${NBASE_WORKERS+x}; env_workers=${NBASE_WORKERS-}
env_cache_size_set=${NBASE_CACHE_SIZE+x}; env_cache_size=${NBASE_CACHE_SIZE-}
env_max_body_set=${NBASE_MAX_BODY_BYTES+x}; env_max_body=${NBASE_MAX_BODY_BYTES-}
env_max_response_set=${NBASE_MAX_RESPONSE_BYTES+x}; env_max_response=${NBASE_MAX_RESPONSE_BYTES-}
env_api_key_set=${NBASE_API_KEY+x}; env_api_key=${NBASE_API_KEY-}
env_rate_limit_set=${NBASE_RATE_LIMIT+x}; env_rate_limit=${NBASE_RATE_LIMIT-}
env_cors_origin_set=${NBASE_CORS_ORIGIN+x}; env_cors_origin=${NBASE_CORS_ORIGIN-}
if [ -f .env ]; then
  set -a
  # .env is a shell-compatible configuration file, like the supplied example.
  . ./.env
  set +a
fi
[ "$env_image_set" = x ] && NBASE_IMAGE=$env_image
[ "$env_container_set" = x ] && NBASE_CONTAINER=$env_container
[ "$env_volume_set" = x ] && NBASE_VOLUME=$env_volume
[ "$env_port_set" = x ] && STUDIO_PORT=$env_port
[ "$env_bind_set" = x ] && STUDIO_BIND=$env_bind
[ "$env_dim_set" = x ] && NBASE_DIM=$env_dim
[ "$env_metric_set" = x ] && NBASE_METRIC=$env_metric
[ "$env_workers_set" = x ] && NBASE_WORKERS=$env_workers
[ "$env_cache_size_set" = x ] && NBASE_CACHE_SIZE=$env_cache_size
[ "$env_max_body_set" = x ] && NBASE_MAX_BODY_BYTES=$env_max_body
[ "$env_max_response_set" = x ] && NBASE_MAX_RESPONSE_BYTES=$env_max_response
[ "$env_api_key_set" = x ] && NBASE_API_KEY=$env_api_key
[ "$env_rate_limit_set" = x ] && NBASE_RATE_LIMIT=$env_rate_limit
[ "$env_cors_origin_set" = x ] && NBASE_CORS_ORIGIN=$env_cors_origin

image=${NBASE_IMAGE:-nbase:local}
container=${NBASE_CONTAINER:-nbase-studio}
volume=${NBASE_VOLUME:-nbase_studio_data}
port=${STUDIO_PORT:-1307}
bind=${STUDIO_BIND:-127.0.0.1}
dim=${NBASE_DIM:-128}
metric=${NBASE_METRIC:-euclidean}
workers=${NBASE_WORKERS:-4}
cache_size=${NBASE_CACHE_SIZE:-256}
max_body_bytes=${NBASE_MAX_BODY_BYTES:-8388608}
max_response_bytes=${NBASE_MAX_RESPONSE_BYTES:-67108864}
rate_limit=${NBASE_RATE_LIMIT:-0}

normalize_decimal() {
  case "$2" in
    ''|*[!0-9]*) printf '%s must be a decimal integer.\n' "$1" >&2; return 1 ;;
  esac
  normalized=$2
  while [ "${normalized#0}" != "$normalized" ]; do normalized=${normalized#0}; done
  printf '%s' "${normalized:-0}"
}

validate_range() {
  value=$(normalize_decimal "$1" "$2") || return 1
  above_max=false
  if [ "${#value}" -gt "${#3}" ]; then
    above_max=true
  elif [ "${#value}" -eq "${#3}" ] && [ "${#3}" -lt 19 ] && [ "$value" -gt "$3" ]; then
    above_max=true
  fi
  below_min=false
  if [ "$4" -gt 0 ] && { [ "$value" = 0 ] || { [ "${#value}" -lt "${#4}" ] && [ "${#4}" -lt 19 ]; }; }; then
    below_min=true
  elif [ "$4" -gt 0 ] && [ "${#value}" -eq "${#4}" ] && [ "${#4}" -lt 19 ] && [ "$value" -lt "$4" ]; then
    below_min=true
  fi
  if [ "$above_max" = true ] || [ "$below_min" = true ]; then
    printf '%s must be between %s and %s.\n' "$1" "$4" "$3" >&2
    return 1
  fi
}

validate_range STUDIO_PORT "$port" 65535 1
validate_range NBASE_DIM "$dim" 65536 1
validate_range NBASE_WORKERS "$workers" 32 1
validate_range NBASE_CACHE_SIZE "$cache_size" 4294967295 0
validate_range NBASE_MAX_BODY_BYTES "$max_body_bytes" 67108864 1
validate_range NBASE_MAX_RESPONSE_BYTES "$max_response_bytes" 9999999999999999999 1
validate_range NBASE_RATE_LIMIT "$rate_limit" 4294967295 0

case "$metric" in
  euclidean|squared_euclidean|cosine|inner_product|dot|manhattan|chebyshev|hamming) ;;
  *) printf 'NBASE_METRIC is not supported: %s\n' "$metric" >&2; exit 1 ;;
esac

previous_image=$(docker inspect --format '{{.Image}}' "$container" 2>/dev/null || true)

start_container() {
  docker run -d \
    --name "$container" \
    --restart unless-stopped \
    --init \
    --stop-timeout 30 \
    -p "$bind:$port:80" \
    -e NBASE_HOST=0.0.0.0 \
    -e NBASE_PORT=1307 \
    -e NBASE_DATA_DIR=/data \
    -e NBASE_DIM="$dim" \
    -e NBASE_METRIC="$metric" \
    -e NBASE_WORKERS="$workers" \
    -e NBASE_CACHE_SIZE="$cache_size" \
    -e NBASE_MAX_BODY_BYTES="$max_body_bytes" \
    -e NBASE_MAX_RESPONSE_BYTES="$max_response_bytes" \
    -e NBASE_API_KEY="${NBASE_API_KEY:-}" \
    -e NBASE_RATE_LIMIT="$rate_limit" \
    -e NBASE_CORS_ORIGIN="${NBASE_CORS_ORIGIN:-}" \
    -v "$volume:/data" \
    "$1"
}

wait_for_health() {
  attempt=0
  while [ "$attempt" -lt 150 ]; do
    status=$(docker inspect --format '{{if .State.Health}}{{.State.Health.Status}}{{else}}{{.State.Status}}{{end}}' "$container" 2>/dev/null || true)
    if [ "$status" = healthy ]; then return 0; fi
    if [ "$status" = exited ] || [ "$status" = dead ]; then return 1; fi
    if [ "$((attempt % 15))" -eq 0 ]; then
      printf "Waiting for container health (%s / 300 seconds)…\n" "$((attempt * 2))" >&2
    fi
    sleep 2
    attempt=$((attempt + 1))
  done
  status=$(docker inspect --format '{{if .State.Health}}{{.State.Health.Status}}{{else}}{{.State.Status}}{{end}}' "$container" 2>/dev/null || true)
  [ "$status" = healthy ]
}

rollback() {
  if [ -z "$previous_image" ]; then
    printf 'No previous container image is available for rollback.\n' >&2
    return 1
  fi
  printf 'Restoring previous image %s…\n' "$previous_image" >&2
  docker rm -f "$container" >/dev/null 2>&1 || true
  if start_container "$previous_image" >/dev/null && wait_for_health; then
    printf 'Previous image is healthy again.\n' >&2
    return 0
  fi
  printf 'Rollback did not become healthy; recent logs:\n' >&2
  docker logs --tail 80 "$container" >&2 || true
  return 1
}

docker build -t "$image" .
docker volume create "$volume" >/dev/null
docker rm -f "$container" >/dev/null 2>&1 || true
if ! start_container "$image" >/dev/null; then
  printf 'Failed to create the new container; recent logs:\n' >&2
  docker logs --tail 80 "$container" >&2 || true
  rollback || true
  exit 1
fi
if ! wait_for_health; then
  printf 'New container failed its healthcheck; recent logs:\n' >&2
  docker logs --tail 80 "$container" >&2 || true
  rollback || true
  exit 1
fi
printf 'nbase Studio is ready at http://localhost:%s\n' "$port"
printf 'Data volume: %s\n' "$volume"
