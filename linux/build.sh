#!/usr/bin/env bash
set -euo pipefail

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
# 临时目录作为 Docker 构建上下文，避免把工作树和本机编译文件一起打包。
work_dir=$(mktemp -d)
rootfs=ubuntu-base-26.04.1-base-amd64.tar.gz
base_image=codex-ubuntu-base:26.04.1
release_url=https://cdimage.ubuntu.com/ubuntu-base/releases/resolute/release
source_file=$source_dir/add.c
# Windows 启动脚本可把源码送到标准输入，直接在 Linux 执行则读取同目录的 add.c。
if [[ ${1:-} == --source-stdin ]]; then
    source_file=-
fi

cleanup() {
    rm -f -- "$work_dir/$rootfs" "$work_dir/SHA256SUMS" \
        "$work_dir/Dockerfile" "$work_dir/server.py" "$work_dir/monitor.html" "$work_dir/libadd.so"
    rmdir -- "$work_dir"
}
trap cleanup EXIT

# 本地缺少预期的基础镜像时，验证 Ubuntu 根文件系统压缩包的校验和后再导入。
if ! docker image inspect "$base_image" >/dev/null 2>&1; then
    curl --fail --silent --show-error --location --retry 2 --output "$work_dir/$rootfs" "$release_url/$rootfs"
    curl --fail --silent --show-error --location --retry 2 --output "$work_dir/SHA256SUMS" "$release_url/SHA256SUMS"
    (
        cd "$work_dir"
        awk -v file="$rootfs" '$2 == file || $2 == "*" file' SHA256SUMS | sha256sum --strict --check -
    )
    docker image import "$work_dir/$rootfs" "$base_image"
    rm -f -- "$work_dir/$rootfs" "$work_dir/SHA256SUMS"
fi

# 将 C 函数编译为位置无关的共享库，再与服务脚本、监控页面一起构建运行镜像。
gcc -Wall -Wextra -Werror -shared -fPIC -x c -o "$work_dir/libadd.so" "$source_file"
cp -- "$source_dir/Dockerfile" "$source_dir/server.py" "$source_dir/monitor.html" "$work_dir/"
docker build --progress=plain --tag codex-libadd-http-demo:local \
    --file "$work_dir/Dockerfile" "$work_dir"
