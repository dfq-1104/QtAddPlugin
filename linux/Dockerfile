FROM codex-ubuntu-base:26.04.1
# 由 build.sh 提供基础镜像和编译产物，运行镜像只需安装 Python。
RUN apt-get update \
    && apt-get install -y --no-install-recommends python3 \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /app
# 服务按自身位置查找动态库和监控页，所以三个文件一起放在 /app。
COPY libadd.so server.py monitor.html ./
# 服务进程使用非 root 用户。外部端口映射由启动脚本设置。
USER 65534:65534
EXPOSE 8080
CMD ["python3", "server.py"]
