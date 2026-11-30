import json
from collections import deque
from ctypes import CDLL, c_int
from datetime import datetime, timezone
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from threading import Lock
from time import perf_counter
from urllib.parse import parse_qs, urlsplit


# 导入模块时从服务脚本所在目录加载共享库，并声明与 add.c 一致的 C 函数签名。
library = CDLL(str(Path(__file__).with_name("libadd.so")))
add = library.add
add.argtypes = (c_int, c_int)
add.restype = c_int
monitor_page = Path(__file__).with_name("monitor.html").read_bytes()
# 所有请求线程共用这份内存记录。累计计数保留到服务进程退出，明细最多保留 50 条。
recent_calls = deque(maxlen=50)
calls_lock = Lock()
call_count = 0


def fits_int32(value):
    return -(2**31) <= value < 2**31


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        url = urlsplit(self.path)
        if url.path == "/monitor":
            self.send_body(monitor_page, "text/html; charset=utf-8")
            return
        if url.path == "/calls":
            # 在锁内一起读取计数和明细，再在锁外编码 JSON、写响应。
            with calls_lock:
                snapshot = {"count": call_count, "calls": list(recent_calls)}
            self.send_body(json.dumps(snapshot).encode("utf-8"), "application/json")
            return
        if url.path != "/add":
            self.send_error(404)
            return

        try:
            # 最多接收两个字段，单元素解包要求每个参数恰好出现一次。
            params = parse_qs(url.query, strict_parsing=True, max_num_fields=2)
            (a,) = params["a"]
            (b,) = params["b"]
            a, b = int(a), int(b)
        except (KeyError, ValueError):
            self.send_error(400, "Expected two integers: a and b")
            return

        # 先用 Python 整数检查参数和结果，避免传给 c_int 时截断或在 C 中有符号溢出。
        if not all(fits_int32(value) for value in (a, b, a + b)):
            self.send_error(400, "Inputs and sum must fit in a signed 32-bit integer")
            return

        self.call_library(a, b)

    def call_library(self, a, b):
        global call_count
        # 计时只包围 ctypes 调用，HTTP 处理和记录写入在计时区间之外。
        started = perf_counter()
        result = add(a, b)
        elapsed = round((perf_counter() - started) * 1000, 3)
        # 同一把锁分配序号并插入记录，让并发请求共享一致的顺序和计数。
        with calls_lock:
            call_count += 1
            recent_calls.appendleft({
                "id": call_count,
                "time": datetime.now(timezone.utc).isoformat(),
                "a": a,
                "b": b,
                "result": result,
                "elapsed_ms": elapsed,
            })
        # 留一份容器标准输出日志，HTTP 正文只包含客户端需要解析的整数。
        print(f"libadd.so add({a}, {b}) -> {result}", flush=True)
        self.send_body(str(result).encode("ascii"), "text/plain; charset=ascii")

    def send_body(self, body, content_type):
        self.send_response(200)
        self.send_header("Content-Type", content_type)
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_request(self, code="-", size="-"):
        # 监控页频繁请求 /calls，跳过这条路由的访问日志以便阅读实际调用。
        if self.path != "/calls":
            super().log_request(code, size)


if __name__ == "__main__":
    # 监听容器内所有接口，再由 Docker 把端口发布到 WSL 的回环地址。
    ThreadingHTTPServer(("0.0.0.0", 8080), Handler).serve_forever()
