# Windows 调用 Linux 动态库

这个示例在 Windows 的 Qt 窗口里接收两个整数，由 WSL 中的 Linux 容器执行 `libadd.so` 的 `add` 函数，再把结果显示在窗口里。Windows 和容器之间通过本机 HTTP 通信。

## 程序运行在哪里

```mermaid
flowchart LR
    subgraph windows[Windows]
        subgraph qt[Qt 进程 ContainerAddQt.exe]
            ui[CallWindow 界面]
            plugin[ContainerAddHttpPlugin.dll]
            ui -->|通过 AddService 发起异步调用| plugin
        end
        subgraph cli[命令行进程 verify.exe]
            verify[验证程序] -->|调用导出函数| winhttp[windows_add.dll]
        end
        browser[浏览器]
    end
    subgraph wsl[WSL Ubuntu]
        host["Docker 发布 127.0.0.1:18085"]
        subgraph container[Linux 容器]
            subgraph process[Python 进程]
                api[server.py 监听 8080]
                so[libadd.so 的 add 函数]
                api -->|ctypes 加载并调用| so
            end
        end
        host -->|转发到容器 8080| api
    end
    plugin -->|GET /add| host
    winhttp -->|GET /add| host
    browser -->|打开 /monitor 并轮询 /calls| host
```

Qt 主程序在可执行文件旁的 `plugins` 目录加载 `ContainerAddHttpPlugin.dll`，通过 `AddService` 接口调用它。容器里的 `server.py` 在启动时加载同目录的 `libadd.so`，并用 `ctypes` 声明 `int add(int, int)` 的参数类型和返回类型。Docker 把 WSL 的回环端口 `18085` 转发到容器的 `8080`，Windows 客户端通过 `127.0.0.1:18085` 访问。

## 从点击按钮到显示结果

按界面截图中的初始值，保留「参数 a」为 `2`、「参数 b」为 `3`，点击「调用 add」。右侧「返回值」会从占位符变为 `5`，并显示 `add(2, 3) = 5`。

```mermaid
sequenceDiagram
    actor User as 操作者
    participant UI as Qt 窗口
    participant Plugin as Qt HTTP 插件
    participant Port as 本机 18085
    participant Server as 容器 Python 8080
    participant Lib as libadd.so
    User->>UI: 输入 2 和 3，点击调用 add
    UI->>UI: 检查和的范围，禁用调用按钮
    UI->>Plugin: add(2, 3, 回调)
    Plugin->>Port: GET /add?a=2&b=3
    Port->>Server: 转发 HTTP 请求
    Server->>Server: 校验参数和结果范围
    Server->>Lib: ctypes 调用 add(2, 3)
    Lib-->>Server: C int 5
    Server->>Server: 更新调用计数，记录本次调用
    Server-->>Port: HTTP 200，正文为文本 5
    Port-->>Plugin: 转发 HTTP 响应
    Plugin-->>UI: 解析整数，执行完成回调
    UI-->>User: 显示 5 和调用耗时，恢复按钮
```

1. Qt 用更宽的整数检查两个输入的和。越界时直接在窗口提示，合法时异步发送请求。等待期间按钮暂时禁用，窗口仍可响应操作。
2. 容器服务要求 `a`、`b` 各出现一次且可解析为整数，并检查两个参数和它们的和都落在 `−2147483648` 到 `2147483647` 之间。任何一项不符合要求都会返回 HTTP `400`，避免 C 的有符号加法溢出。
3. Python 收到 C 函数的返回值后保存调用记录，再发出 `text/plain` 响应。Qt 插件解析正文中的整数，通过完成回调把结果或错误交给窗口。

### 调用记录和另一条验证路径

| 入口 | 作用 |
| --- | --- |
| `GET /add?a=2&b=3` | 执行动态库函数，返回 HTTP `200` 和纯文本 `5`。 |
| `GET /monitor` | 打开调用记录页面。Qt 界面右下角的「打开容器调用记录」会启动系统默认浏览器访问它。 |
| `GET /calls` | 返回当前 Python 进程的累计调用次数和最近 50 条有效调用，最新一条排在最前。页面每轮请求结束约 1.2 秒后再刷新，容器进程退出后记录随之清空。 |
| `verify.exe` | 加载 `windows_add.dll`，用 WinHTTP 同步访问同一个 `/add`，并检查 `add(2, 3)` 是否返回 `5`。 |

Qt 的「HTTP 调用成功」耗时从发起插件调用算到界面回调，涵盖请求往返、容器处理和客户端解析。监控页的「库内耗时」由 Python 在 `ctypes` 调用前后计时，包含调用 C 函数的开销与执行时间。

## 运行与验证

在 Windows 准备名为 `Ubuntu` 的 WSL 发行版，其中需要有可由 `systemctl` 启动的 Docker、`gcc` 和 `curl`。构建 Qt 窗口需要 Visual Studio 2017 的 C++ x64 工具、CMake 和 Qt 5.12 或更高版本的 MSVC 2017 x64 套件。构建脚本默认使用 `C:\Qt\Qt5.14.2\5.14.2\msvc2017_64`，其他安装位置可用环境变量 `QTDIR` 指定。

1. 用 Visual Studio 打开 `ContainerAddDemo.sln`，选择 `Debug | x64`，按 F5。Visual Studio 直接调试 Qt 主程序。程序会先确保 Linux 容器可用，然后显示主窗口。
2. 已有演示容器运行并发布 `18085` 端口时，F5 会复用它和已有的调用记录。没有可用容器时，程序会启动一个，并在本地缺少镜像时先构建镜像。首次构建可能需要一些时间。
3. 按「调用 add」并检查结果是否为 `5`。打开容器调用记录，确认 `a = 2`、`b = 3`、返回值 `5` 出现在最近记录里。

结束调试后，后台 WSL 会话会让容器继续运行，供下次 F5 复用。要停止默认演示容器，运行 `wsl.exe -d Ubuntu -u root --exec docker stop codex-libadd-http-visual`。

修改 Linux 端代码后，运行 `.\start-visual.cmd /follow` 可显式重新构建镜像、重启默认演示容器并跟随日志。重启会清空容器进程内的调用记录。直接打开 Qt 可执行文件时，也可以用这个脚本提前启动服务。

也可以从项目根目录运行以下两个验证入口。Qt 验证会按需启动容器，之后 WinHTTP 验证复用同一个 HTTP 服务。两者都以退出码 `0` 表示 `add(2, 3)` 返回 `5`。

```powershell
# Qt 验证模式。等待 GUI 进程退出并读取退出码。
$linux = (Resolve-Path .\linux).Path
$qt = Start-Process -FilePath '.\build\qt-msvc2017\bin\Debug\ContainerAddQt.exe' -ArgumentList "--verify --start-container `"$linux`"" -Wait -PassThru
$qt.ExitCode

# 独立的 WinHTTP 验证程序。
.\windows\build.cmd
if ($LASTEXITCODE -eq 0) { .\build\windows\verify.exe }
```

直接查看 HTTP 接口时，可以用 PowerShell 执行下列命令。第一条返回 `5`，第二条返回 HTTP `400`，第三条显示调用记录的 JSON。

```powershell
curl.exe -i 'http://127.0.0.1:18085/add?a=2&b=3'
curl.exe -i 'http://127.0.0.1:18085/add?a=2147483647&b=1'
curl.exe 'http://127.0.0.1:18085/calls'
```

## 从哪里读代码和排查问题

| 遇到的问题 | 先看这里 |
| --- | --- |
| F5 提示无法启动容器，或带启动参数的 `--verify` 退出码为 `4` | 看错误对话框或调试输出，检查名为 `Ubuntu` 的 WSL 发行版、Docker 和端口 `18085`。启动检查位于 [ContainerStartup.cpp](windows/qt/ContainerStartup.cpp)。 |
| Qt 启动时提示无法加载插件，或 `--verify` 退出码为 `2` | [`main.cpp`](windows/qt/main.cpp) 负责查找和加载插件，[`AddService.h`](windows/qt/AddService.h) 声明接口标识。检查运行目录下的 `plugins/ContainerAddHttpPlugin.dll`、Qt 运行依赖和构建配置。 |
| Qt 提示连接失败或超时 | [`AddHttpPlugin.cpp`](windows/qt/AddHttpPlugin.cpp) 负责请求和 5 秒超时。检查 [`start-visual.cmd`](start-visual.cmd) 是否成功启动容器，以及 Windows 能否访问 `http://127.0.0.1:18085/monitor`。 |
| 界面提示整数越界，或服务返回 HTTP `400` | [`CallWindow.cpp`](windows/qt/CallWindow.cpp) 在发送前检查和，[`server.py`](linux/server.py) 再检查参数格式、单个参数和结果的范围。 |
| 想跟到实际执行加法的位置 | [`server.py`](linux/server.py) 通过 `ctypes` 调用 [`add.c`](linux/add.c) 编译出的 Linux 动态库。[`build.sh`](linux/build.sh) 和 [`Dockerfile`](linux/Dockerfile) 定义构建与打包过程。 |
| Qt 能计算，想单独检查监控或 WinHTTP | [`monitor.html`](linux/monitor.html) 从 `/calls` 获取记录，[`add_client.c`](windows/add_client.c) 实现同步 HTTP 客户端。 |
