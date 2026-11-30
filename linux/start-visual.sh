#!/usr/bin/env bash
set -euo pipefail

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
image=codex-libadd-http-demo:local
container=codex-libadd-http-visual
legacy_container=codex-libadd-http-demo
binding=127.0.0.1:18085:8080
mode=$1

# 并发的 F5 和手动启动共用一把锁。查看容器和启动容器在同一个锁内完成。
exec 9>/run/lock/container-add-start.lock
flock 9
systemctl start docker

run_container() {
    docker run --rm --detach --name "$container" --publish "$binding" "$image"
}

if [[ $mode == ensure ]]; then
    running=$(docker ps --no-trunc --format '{{.ID}} {{.Image}} {{.Names}}')
    while read -r id running_image name; do
        if [[ $running_image == "$image" || $name == "$container" || $name == "$legacy_container" ]] &&
            ports=$(docker port "$id" 8080/tcp 2>/dev/null) &&
            grep -Eq '^(127\.0\.0\.1|0\.0\.0\.0):18085$' <<< "$ports"; then
            # Qt 用此 ID 给容器挂一个 WSL 前台等待进程，保持转发端口可用。
            printf 'CONTAINER_ADD_ID=%s\n' "$id"
            exit 0
        fi
    done <<< "$running"

    if state=$(docker container inspect --format '{{.State.Running}} {{.Config.Image}}' "$container" 2>/dev/null); then
        # 同名的已停止容器只有在配置匹配时才启动，避免替换用户创建的容器。
        ports=$(docker container inspect --format '{{range (index .HostConfig.PortBindings "8080/tcp")}}{{printf "%s:%s\n" .HostIp .HostPort}}{{end}}' "$container")
        if [[ $state != "false $image" ]] || ! grep -Eq '^(127\.0\.0\.1|0\.0\.0\.0|):18085$' <<< "$ports"; then
            printf 'Existing container %s does not match the demo image and port mapping.\n' "$container" >&2
            exit 1
        fi
        docker start "$container" >/dev/null
        id=$(docker container inspect --format '{{.Id}}' "$container")
    else
        if ! docker image inspect "$image" >/dev/null 2>&1; then
            bash "$source_dir/build.sh"
        fi
        id=$(run_container)
    fi
    printf 'CONTAINER_ADD_ID=%s\n' "$id"
    exit 0
fi

# 手动启动仍是显式的构建和重启入口。源码通过 Windows 批处理的标准输入传入。
bash "$source_dir/build.sh" --source-stdin
for name in "$legacy_container" "$container"; do
    if [[ $(docker container inspect --format '{{.State.Running}}' "$name" 2>/dev/null) == true ]]; then
        docker stop "$name" >/dev/null
    fi
done
run_container
printf 'http://127.0.0.1:18085/monitor\n'
flock -u 9
if [[ $mode == follow ]]; then
    exec docker logs --follow "$container"
fi
