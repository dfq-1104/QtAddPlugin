# Qt 插件开发规范：从一个 Windows 调用 Linux 动态库的 Demo 说起

在 Windows 的 Qt 窗口输入 2 和 3，点一下「调用 `add`」，右侧显示 5。背后发生了两次动态加载和一次 HTTP 往返。Windows 程序用 `QPluginLoader` 加载 Qt 插件，插件通过本机端口访问 WSL 中的 Linux 容器，容器里的 Python 再用 `ctypes` 调用 C 函数。

这个例子的业务很小，恰好能把 Qt 插件工程的关键问题看清楚。宿主和插件共用哪些代码？几个宏各自负责什么？DLL 已经生成，为什么仍然可能无法加载？窗口关闭时，请求和回调由谁收尾？

本文以仓库中的 Qt Widgets、Qt 5、CMake 和 MSVC x64 项目为例。文中称 Qt 主程序为**宿主**，称通过 `QPluginLoader` 加载的模块为**应用插件**。示例节选标出对应源码，工程改进部分另外给出可复用的写法。

[进程边界](#1-先分清两个进程和三种边界) · [接口与插件宏](#2-共享头文件先写接口契约) · [构建与加载](#4-用-cmake-把宿主和插件编译成两个目标) · [异步请求和生命周期](#6-从-qspinboxvalue-到异步-http-回调) · [版本与部署](#8-给-iid-版本插件版本和-abi-分别定规则) · [验证与排查](#10-用退出码日志和-http-探针逐层排查) · [评审清单](#11-评审清单)

## 1. 先分清两个进程和三种边界

![运行边界图。Windows Qt 进程加载应用插件，插件经 HTTP 访问容器，容器内的 Python 进程借助 ctypes 调用 libadd.so。](qt-plugin-blog-assets/01-runtime-boundaries.svg)

*图 1　Windows 进程内有一次 Qt 插件加载，Linux 容器进程内有一次 C 动态库加载。18085 是宿主侧访问端口，8080 是容器侧监听端口。*

| 边界 | 实际用的接口 | 两侧需要约定什么 |
| --- | --- | --- |
| Qt 宿主 → Windows 应用插件 | C++ 抽象类 `AddService` | IID、C++ 二进制接口、线程、回调、所有权 |
| Windows 插件 → Linux HTTP 服务 | `GET /add?a=2&b=3` | 路径、参数、整数范围、HTTP 状态、正文格式、超时 |
| Python → 容器内 C 动态库 | `ctypes` 调用 `int add(int, int)` | 参数类型、返回类型、调用约定、进程平台 |

Windows 进程装载 `ContainerAddHttpPlugin.dll`，Linux 进程装载 `libadd.so`。跨进程传递的是 HTTP 请求和响应里的数据，C++ 对象一直留在 Qt 进程中。仓库里还有一条 `verify.exe` → `windows_add.dll` → HTTP 的独立验证路径，使用 WinHTTP 和普通导出函数。它与 Qt 插件访问同一个服务，可以单独验证 HTTP 链路。源码入口见 [项目 README](README.md)、[Linux 服务](linux/server.py) 和 [WinHTTP 客户端](windows/add_client.c)。

| 常见扩展形式 | 谁负责加载 | 适用场景 |
| --- | --- | --- |
| 应用自定义 Qt 插件 | 宿主用 `QPluginLoader`，按共享接口调用 | 在同一个 Qt 应用中替换业务实现 |
| Qt 框架插件 | Qt 自己按类别和约定查找，如 `platforms` 或 `imageformats` | 加入平台集成、图像格式、SQL 驱动等 |
| 普通动态库 | 通过链接器导入，或用 `QLibrary::resolve` 等接口动态取符号 | 提供普通 C/C++ 库函数 |
| Qt 静态插件 | 构建时链接，按 Qt 对应构建机制导入 | 插件随程序交付，扩展集合在构建时确定 |
| 独立服务 | 由操作系统或容器启动，宿主经过 HTTP 等协议访问 | 跨平台、进程隔离、独立部署 |

对于这个 demo，Qt 插件提供了更换加法服务实现的接口，HTTP 提供了 Windows 与 Linux 的进程间通信。两者解决不同层面的问题。判断一个 DLL 能否由 `QPluginLoader` 使用，可以看它是否按 Qt 插件机制构建，并核对宿主需要的接口。参见 [Qt 插件开发指南](https://doc.qt.io/qt-6/plugins-howto.html) 和 [Qt 5 QLibrary 文档](https://doc.qt.io/archives/qt-5.15/qlibrary.html)。

## 2. 共享头文件先写接口契约

当前 demo 的 [AddService.h](windows/qt/AddService.h) 同时容纳共享接口和受条件编译保护的插件类声明。文件前半段如下。

~~~cpp
#pragma once

#include <QString>
#include <QtPlugin>
#include <functional>

class AddService
{
public:
    using Completion = std::function<void(int value, const QString &error)>;

    virtual ~AddService() = default;
    virtual void add(int a, int b, QObject *context, Completion complete) = 0;
};

#define AddService_iid "org.containeradd.AddService/1.0"
Q_DECLARE_INTERFACE(AddService, AddService_iid)
~~~

| 代码 | 作用 |
| --- | --- |
| `class AddService` | 约定宿主可以调用的操作。纯虚函数 `add` 由插件实现。 |
| `virtual ~AddService()` | 给多态接口提供虚析构。插件根对象仍由插件加载机制管理。 |
| `Completion` | 将异步结果交给调用者。`error` 为空时 `value` 有效，0 可以是成功结果。 |
| `QObject *context` | 给完成回调绑定 Qt 对象的生命周期。窗口调用时传 `this`，验证模式传应用对象。 |
| `AddService_iid` | 集中定义 IID，即接口标识。反域名、接口名和版本号是便于管理的命名习惯。 |
| `Q_DECLARE_INTERFACE` | 将接口类型与 IID 关联，使宿主能用 `qobject_cast` 查询这个非 `QObject` 接口。 |

接口头文件相当于双方共享的 SDK。除了签名，至少要写清楚以下行为。

1. **调用线程。** 当前 demo 的宿主、插件、网络管理器和回调上下文都在 GUI 线程。将来若引入工作线程，重新规定调用入口与回调交付线程。
2. **完成时机。** 当前插件由 `QNetworkReply::finished` 驱动，一次正常结束只走一个完成分支。上下文提前销毁时，调用者收不到完成通知。若接口允许同步完成、用户取消或主动关闭服务，也应把这些规则写进契约。
3. **所有权。** 调用者提供有效的 `QObject` 上下文和可调用的 `Completion`。插件借用上下文，按值持有回调。跨越异步边界使用的参数需要自己的副本，引用形参 `error` 仅在本次回调期间使用。
4. **成功和失败。** 当前实现用空 `QString` 区分成功，错误文案用于展示。多个调用方若需要按失败原因处理，可设计明确的错误码，并同时保留可读诊断。

例如，`add(2, -2)` 成功时返回 0 和空错误，失败时也可能把 0 作为占位值。宿主判定成功要看 `error.isEmpty()`。把这些规则写进共享接口，后续的本地实现、HTTP 实现和测试实现才能被同一调用方正确使用。

若接口定义在命名空间中，`Q_DECLARE_INTERFACE` 放在命名空间外，传入完整限定类型名，例如 `Q_DECLARE_INTERFACE(example::AddService, AddService_iid)`。普通 C++ 类名用于编译阶段的类型检查，IID 用于这里的运行时接口查询。参见 [Qt 5 插件宏说明](https://doc.qt.io/archives/qt-5.15/qtplugin.html)。

## 3. 插件实现类与四个宏

下面是同一头文件的后半段。`CONTAINER_ADD_HTTP_PLUGIN` 由 CMake 只为插件目标定义。

~~~cpp
#ifdef CONTAINER_ADD_HTTP_PLUGIN
#include <QNetworkAccessManager>

class AddHttpPlugin final : public QObject, public AddService
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID AddService_iid)
    Q_INTERFACES(AddService)

public:
    AddHttpPlugin();
    void add(int a, int b, QObject *context, Completion complete) override;

private:
    QNetworkAccessManager network;
};
#endif
~~~

**继承关系。** `QObject` 提供 Qt 元对象机制和 `QObject` 的生命周期语义，`AddService` 提供业务方法契约。对带 `Q_OBJECT` 的多继承类，moc 要求 `QObject` 或其派生类位于第一基类，且只有这一条 `QObject` 继承链。`final` 禁止继续派生，`override` 会让编译器检查签名确实覆盖了虚函数，两者都是 C++ 语言功能。参见 [Qt moc 的多继承约束](https://doc.qt.io/qt-6/moc.html#multiple-inheritance-requires-qobject-to-be-first)。

**构造函数。** Qt 的插件根类必须能被默认构造。demo 的 `AddHttpPlugin()` 只把网络代理设为 `NoProxy`，以便直连本机转发端口。可以在加载后通过明确的初始化操作做耗时工作，例如校验配置或和外部服务握手。这样宿主可以分别记录加载与初始化失败的原因。参见 [Qt 5 Q_PLUGIN_METADATA](https://doc.qt.io/archives/qt-5.15/qtplugin.html#Q_PLUGIN_METADATA)。

| 宏 | 写在哪里 | 负责什么 |
| --- | --- | --- |
| `Q_DECLARE_INTERFACE(AddService, AddService_iid)` | 共享头文件，接口类定义后 | 为 C++ 接口类型关联 IID，供宿主查询。 |
| `Q_OBJECT` | 插件实现类内部 | 让 moc 为该类生成元对象代码。 |
| `Q_PLUGIN_METADATA(IID AddService_iid)` | 插件实现类内部 | 让构建产物带上 Qt 插件元数据，并由 moc 生成插件入口相关代码。 |
| `Q_INTERFACES(AddService)` | 插件实现类内部 | 让该实例的元对象能按已声明的 IID 返回对应接口。 |

这里有两条容易混淆的运行时路径。

- **读取模块元数据。** `loader.metaData()` 可以在实例化之前读取模块宣称的 IID、类名及可选元数据。宿主可以据此筛选候选模块。
- **查询对象接口。** `qobject_cast<AddService *>(obj)` 使用 `Q_DECLARE_INTERFACE` 提供的标识，向实例查询它通过 `Q_INTERFACES` 暴露的接口。按当前 demo 的写法，`main.cpp` 没有另做元数据 IID 匹配。只改 `Q_PLUGIN_METADATA` 里的 IID，在能正常创建实例的前提下，接口查询仍可能成功。反过来，元数据 IID 正确，类遗漏 `Q_INTERFACES(AddService)`，实例也可能无法转换为 `AddService *`。

因此，同一份接口 IID 字符串在 demo 中只定义一次，并给两个宏引用。新增接口时，在共享头文件分别声明标识，在实现类的 `Q_INTERFACES` 中列出支持的接口。一个插件类的 `Q_PLUGIN_METADATA` 入口仍然只有一个，可用其 JSON 元数据表示额外能力。参见 [Qt 5 插件宏说明](https://doc.qt.io/archives/qt-5.15/qtplugin.html)、[QObject 的接口宏](https://doc.qt.io/qt-6/qobject.html#Q_INTERFACES) 和 [QPluginLoader::metaData()](https://doc.qt.io/qt-6/qpluginloader.html#metaData)。

### 文件拆分与条件编译

新项目通常可以把稳定契约和插件私有实现放进不同目录。下面是常见组织方式，便于让宿主仅包含接口头文件。

~~~text
my-app/
├── interfaces/
│   └── AddService.h
├── app/
│   ├── main.cpp
│   └── CallWindow.cpp
└── plugins/
    └── http/
        ├── AddHttpPlugin.h
        ├── AddHttpPlugin.cpp
        └── CMakeLists.txt
~~~

当前项目选择把两个类的声明放进同一个头文件，以适配项目所用 Qt 5 moc 与含非 ASCII 字符的源码路径，再用目标私有宏控制可见范围。宿主看见 `AddService`，插件目标额外看见 `AddHttpPlugin` 和 Qt Network 头文件。这个布局是 demo 的构建适配。采用独立头文件时，把包含 `Q_OBJECT` 的实现头文件加入对应目标，并确认 moc 的输入、包含路径和目标编译定义。

## 4. 用 CMake 把宿主和插件编译成两个目标

以下节选保留了 [CMakeLists.txt](windows/qt/CMakeLists.txt) 中直接影响插件交付的部分。项目声明的最低版本为 CMake 3.15 和 Qt 5.12，使用 C++14。仓库脚本默认指向 Qt 5.14.2 的 MSVC 2017 x64 套件。

~~~cmake
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>")
find_package(Qt5 5.12 REQUIRED COMPONENTS Core Network Widgets)

add_library(ContainerAddHttpPlugin MODULE AddHttpPlugin.cpp AddService.h)
target_link_libraries(ContainerAddHttpPlugin PRIVATE Qt5::Network)
target_compile_definitions(ContainerAddHttpPlugin PRIVATE CONTAINER_ADD_HTTP_PLUGIN)
set_target_properties(ContainerAddHttpPlugin PROPERTIES
    AUTOMOC ON
    PREFIX ""
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/plugins"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/plugins"
)

add_executable(ContainerAddQt WIN32 main.cpp CallWindow.cpp CallWindow.h AddService.h)
target_link_libraries(ContainerAddQt PRIVATE Qt5::Widgets)
add_dependencies(ContainerAddQt ContainerAddHttpPlugin)
~~~

- **`MODULE`** 表达运行时加载用途。宿主目标链接 `Qt5::Widgets`，插件目标链接 `Qt5::Network`。两个目标共享 `AddService.h` 中的接口声明。
- **`add_dependencies`** 建立构建顺序。选择构建宿主目标时，CMake 会一并构建插件。
- **`AUTOMOC`** 请 CMake 识别目标源码中的 Qt 宏，执行 moc，再让生成的 C++ 代码参与编译和链接。插件声明位于 `AddService.h`，所以把这个头文件明确列在插件目标的源文件里。
- **`PREFIX` 与输出目录** 共同配合宿主的路径规则。插件目标去掉默认前缀，Windows 的 DLL 和 Linux 分支中的同平台模块输出到可执行文件旁的 `plugins` 子目录。运行时查找路径与构建或安装路径要成对修改。
- **目标私有编译定义** 让插件目标编译器和 moc 看见 `AddHttpPlugin`，避免将插件私有编译条件传播给宿主。
- **Visual Studio 是入口，CMake 描述目标。** 仓库提供的 `.sln` 通过 NMake 包装项目调用 `build.cmd`，生成真正的 CMake 构建树。应在 `CMakeLists.txt` 修改插件目标，避免修改随后会重新生成的 `.vcxproj`。

当看到 `Undefined interface`、`vtable`、`staticMetaObject` 等相关报错，先确认报错发生在 moc、编译还是链接阶段。对于本例，可查看构建日志中 `Automatic MOC` 是否处理了 `ContainerAddHttpPlugin`，同时检查构建目录内生成的 `moc_AddService.cpp` 和编译定义。参见 [CMake AUTOMOC](https://cmake.org/cmake/help/latest/prop_tgt/AUTOMOC.html) 和 [demo 构建脚本](windows/qt/build.cmd)。

如果新建的是 Qt 6 工程，可以使用 Qt 的 `qt_add_plugin` 命令创建插件目标，目标名与实现类名不同时可指定 `CLASS_NAME AddHttpPlugin`。按采用的 Qt 6 次版本核对命令参数，并重新构建宿主及插件二进制。参见 [Qt 6 qt_add_plugin](https://doc.qt.io/qt-6/qt-add-plugin.html)。

## 5. 宿主加载要区分路径、实例化和接口转换

![加载流程图。先定位模块，再创建插件根对象，最后查询接口；每一步有各自的诊断信息。](qt-plugin-blog-assets/02-plugin-loading.svg)

*图 2　文件路径错误、Qt 无法实例化插件、插件对象未暴露目标接口，分别在三处检查。*

[main.cpp](windows/qt/main.cpp) 用 `QCoreApplication::applicationDirPath()` 构造插件文件路径。这项约定允许可执行文件从 Visual Studio、快捷方式或不同终端目录启动。Windows 分支固定寻找 `plugins/ContainerAddHttpPlugin.dll`，Linux 分支使用同平台的 `ContainerAddHttpPlugin.so`。若要支持替换插件，宿主需要继续遵守现有文件名约定，或增加新的插件发现策略。

当前 demo 把 `instance()` 和 `qobject_cast` 写在一行，两种失败情况都对应退出码 2。需要细分日志的工程可以这样写。示例放在已经创建 `QApplication` 的 `main()` 中。

~~~cpp
const QDir appDir(QCoreApplication::applicationDirPath());
#ifdef Q_OS_WIN
const auto pluginPath = appDir.filePath(
    QStringLiteral("plugins/ContainerAddHttpPlugin.dll"));
#else
const auto pluginPath = appDir.filePath(
    QStringLiteral("plugins/ContainerAddHttpPlugin.so"));
#endif

QPluginLoader loader(pluginPath);
loader.setLoadHints(QLibrary::ResolveAllSymbolsHint);

QObject *plugin = loader.instance();
if (!plugin) {
    qCritical() << "Cannot instantiate plugin"
                << pluginPath << loader.errorString();
    return 2;
}

auto *service = qobject_cast<AddService *>(plugin);
if (!service) {
    qCritical() << "Plugin does not expose the required interface"
                << pluginPath << plugin->metaObject()->className()
                << "expected IID" << AddService_iid
                << "metadata" << loader.metaData();
    return 2;
}
~~~

该节选需要 `QDir`、`QDebug`、`QJsonObject`、`QLibrary`、`QPluginLoader` 和共享接口头文件。日志版与 demo 一样，可保持退出码 2 的对外约定，同时从日志识别失败原因。`instance()` 在必要时会先加载模块，常规写法直接调用即可。转换成功后用 `AddService *` 调用虚函数，宿主只需包含接口头文件。

固定加载一个可信模块时，明确路径已经够用。如果以后做目录发现，可以在实例化之前读取 `metaData()` 并核对预期的主 IID、能力或版本字段，再在加载后做接口转换校验。`Q_PLUGIN_METADATA` 的 `FILE` 参数可嵌入附加 JSON，构建时该文件要位于 moc 能找到的位置。IID 和元数据由模块提供，插件来源仍须由发布流程或安装策略控制，因为 Qt 应用插件在宿主进程内执行。参见 [QPluginLoader 文档](https://doc.qt.io/qt-6/qpluginloader.html) 和 [Qt 5 插件宏说明](https://doc.qt.io/archives/qt-5.15/qtplugin.html)。

## 6. 从 QSpinBox::value() 到异步 HTTP 回调

[CallWindow.h](windows/qt/CallWindow.h) 将 `first` 和 `second` 声明成 `QSpinBox *`，[CallWindow.cpp](windows/qt/CallWindow.cpp) 用 `new QSpinBox` 创建控件，并把范围设成 `int` 的最小值和最大值。因此 `first->value()` 调的是 `QSpinBox::value()`，返回 `int`。`setBuddy()` 负责关联标签和控件。`QSpinBox` 自带的默认范围是 0 到 99，本项目用 `setRange()` 改了这一范围。参见 [QSpinBox 文档](https://doc.qt.io/qt-6/qspinbox.html)。

~~~cpp
const int a = first->value();
const int b = second->value();
const auto sum = static_cast<qint64>(a) + b;
~~~

`a、b` 是发起调用时的参数快照。加法检查先提升一个操作数，再做加法，避免使用已经以 `int` 计算溢出的结果。窗口预检查后再发送请求，容器还会独立检查输入和结果范围，所以直接访问 HTTP 也受相同的数值边界约束。

![异步调用时序图。窗口把参数交给插件，插件向容器发送 HTTP 请求，容器调用 C 函数，插件解析响应后回调窗口并清理 reply。](qt-plugin-blog-assets/03-async-call.svg)

*图 3　主路径以 2 + 3 为例。超时时计时器触发 abort()，同一个 finished 处理过程收尾。*

[AddHttpPlugin.cpp](windows/qt/AddHttpPlugin.cpp) 使用 `QUrlQuery` 构造参数，复用插件成员 `network` 发送请求。该管理器可以为插件发起多次异步请求，使用时遵守其 `QObject` 线程归属。demo 将管理器作为普通成员、保持对象在创建线程，因此没有跨线程转移这一层。若将来把插件根对象移到工作线程，普通成员 `QObject` 不会随着外层对象自动移线程，设计时应让网络管理器在正确线程创建并在其所属线程使用。参见 [Qt 5 QNetworkAccessManager](https://doc.qt.io/archives/qt-5.15/qnetworkaccessmanager.html) 和 [QObject 线程归属](https://doc.qt.io/qt-6/qobject.html#thread-affinity)。

每次请求有独立的 `QNetworkReply` 和单次 `QTimer`。下面保留了计时和清理的关键代码。源码在停止计时器与调用 `deleteLater()` 的两个连接之间，另外连接了一个 lambda 处理响应。

~~~cpp
QNetworkReply *reply = network.get(request);
auto *timeout = new QTimer(reply);
timeout->setSingleShot(true);

connect(timeout, &QTimer::timeout, reply, &QNetworkReply::abort);
connect(reply, &QNetworkReply::finished, timeout, &QTimer::stop);

// 完成处理以调用者提供的 QObject 为上下文连接。
// 上下文有效时，在 finished 中读取并校验响应，再执行 complete。

connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
timeout->start(5000);
~~~

这里的 5000 毫秒是由事件循环驱动的单次请求计时。计时器随 `reply` 存活，`finished` 时停止，`reply` 通过 `deleteLater()` 延迟清理。插件完成处理使用带上下文的 `connect(reply, …, context, lambda)`。窗口已销毁时，这条连接随之断开。清理连接以 `reply` 为上下文，仍可正常执行。上下文销毁只影响 UI 回调交付，请求本身仍会继续，直到完成或由计时器中止。

处理完 HTTP 状态和网络错误后，插件用以下代码解析正文。`toInt(&ok)` 报告解析结果，插件通过回调的第二个参数给出空字符串或错误文案。

~~~cpp
bool ok = false;
const int value = reply->readAll().trimmed().toInt(&ok);
complete(value, ok ? QString() : QStringLiteral(u"容器返回的内容不是整数。"));
~~~

| 当前判断顺序 | 当前行为 | 扩展时的设计要点 |
| --- | --- | --- |
| 有 HTTP 状态且状态不等于 200 | 报告容器返回的 HTTP 状态，如 400 或 302。 | 接口只接受 200 时，可以明确要求存在状态码，并把重定向策略当作接口约定。 |
| `reply->error()` 是 `OperationCanceledError` | 显示请求超时。 | 若加入手动取消，计时器调用 `abort()` 前可记录超时标志，分别诊断超时和取消。 |
| 有其他网络错误 | 显示无法连接容器。 | 日志可同时保留 Qt 错误枚举、`errorString()` 和目标地址。 |
| 正文经 `trimmed().toInt(&ok)` 解析 | `ok` 为真则成功，格式错误或数值越界则报告响应无效。 | 用 `ok` 判定，保留 0 与负数等合法值。协议扩展后继续校验格式和范围。 |

源码先判断已有的非 200 状态，再判断请求是否被中止。若后续引入多种取消来源，先规定多个信号同时存在时的错误优先级。Qt 的 `OperationCanceledError` 表示操作被 `abort()` 或 `close()` 取消，demo 把它映射为超时，是因为已有的主动中止路径来自计时器。参见 [QNetworkReply 错误枚举](https://doc.qt.io/qt-6/qnetworkreply.html#NetworkError-enum)。

窗口用 `[this, call, timer]` 按值保存本次调用描述和计时器，等待期间只禁用调用按钮，事件循环继续处理界面。回调持有的 `this` 由上述上下文保护，其他捕获对象仍需要自己的生命周期规则。若未来改成跨线程回调，应先在 `reply` 归属线程读取并保存结果，再传递普通值给接收线程。回调投递后继续解引用原始 `reply`，会同时面临线程访问和对象销毁问题。

## 7. 对象的生命周期比 DLL 的寿命更值得先厘清

| 对象 | 谁管理 | 需要遵守的时序 |
| --- | --- | --- |
| 插件根对象 `AddHttpPlugin` | Qt 插件加载机制 | 宿主借用 `instance()` 返回的指针和转换出的 `AddService *`。 |
| CallWindow | main() 中的 `std::unique_ptr` | 窗口持有 `AddService &`，要在插件退出使用前销毁。 |
| `QNetworkAccessManager` | 插件对象的 C++ 成员 | 跟随插件生命周期，负责其请求所需的网络资源。 |
| `QNetworkReply` | Qt Network 创建，代码在 `finished` 后安排删除 | 在所属线程处理，完成后用 `deleteLater()`。 |
| `QTimer` | `reply` 的 `QObject` 子对象 | `reply` 销毁时由父子对象关系回收。 |
| 完成回调 | `finished` 连接持有 lambda，窗口或应用对象是上下文 | 上下文提前销毁时，Qt 会自动断开该连接。 |

demo 退出事件循环后先 `window.reset()`，再 `loader.unload()`。直接 `delete` 根对象或经 `AddService *` 删除都违反当前的所有权约定。由 Qt 负责根对象销毁，窗口和其他接口借用方先结束使用。参见 [QPluginLoader::unload()](https://doc.qt.io/qt-6/qpluginloader.html#unload)。

如果应用确实要运行时切换或卸载插件，应该把停机变成显式流程。在事件循环还能处理异步任务时阻止新请求，取消或排空在途请求，收回信号连接、定时器和待执行回调，停止并回收插件启动的线程，释放宿主侧保存的插件对象、接口指针与函数对象，最后请求卸载并检查返回值。多个加载器同时使用一个插件也会影响卸载。

Qt 自 5.7 起为 `QPluginLoader` 默认设置 `PreventUnloadHint`。demo 在加载前显式设置 `ResolveAllSymbolsHint`；工程中配置这些标志时，应明确决定是否保留默认提示。即使显式调用 `unload()`，也要把返回值、进程中仍存活的对象以及系统模块映射行为分别看待。当前 demo 的卸载发生在退出流程，没有设计运行中热替换。参见 [QPluginLoader 加载提示](https://doc.qt.io/qt-6/qpluginloader.html#loadHints-prop) 和 [Qt 5 QLibrary 加载提示](https://doc.qt.io/archives/qt-5.15/qlibrary.html#LoadHint-enum)。

## 8. 给 IID 版本、插件版本和 ABI 分别定规则

IID、插件实现版本、HTTP 协议版本、Qt 版本各自负责一件事。`org.containeradd.AddService/1.0` 标识此接口契约，插件实现可以修复超时文案或改进日志而继续支持它。HTTP 路径或响应格式发生变化时，首先评估 HTTP 客户端与服务之间的协议兼容性。如果连 `AddService` 的行为约定也发生变化，再处理 Qt 接口版本。

| 变化 | 对补发 DLL 的影响 |
| --- | --- |
| 在保持签名和行为的前提下改写 HTTP 实现 | 可沿用接口 IID，仍需使用受支持的编译套件构建并回归测试。 |
| 修改虚方法参数、返回值或顺序，或给旧接口直接增添虚方法 | 按 ABI 变更处理。旧插件和新宿主没有自动兼容保证。 |
| 把异步调用改成可能同步完成，或改动回调的线程 | 即使签名不变，也要审核调用方是否依赖旧行为，必要时引入新契约。 |
| 换 Qt 主版本、编译器家族、架构或 ABI 相关构建选项 | 重新构建并验证整个二进制组合。换 IID 不能解决平台加载问题。 |

若需要在过渡期兼容旧插件，可保留 V1 的声明和 IID，为新能力定义独立的 V2 接口和 IID，再让插件按需同时实现两套接口。宿主明确选择接口和降级行为。只改版本字符串不会修复已经变化的虚表、对象布局或运行库行为。

本例跨 DLL 传递 `QString` 和 `std::function`，适合由同一工程、同一套工具链共同构建的主程序与插件。对于独立分发的 SDK，应公开支持矩阵，固定二进制约定，并检查创建和释放是否由适当的一侧完成。若业务需要跨编译器、跨语言或独立部署，可以评估明确调用约定和内存所有权的 C 接口，或用 HTTP 等进程间协议。Qt 自身的插件版本检查只是装载条件之一。参见 [Qt 5 插件部署与版本兼容](https://doc.qt.io/archives/qt-5.15/deployment-plugins.html)。

## 9. Windows 部署要验三类文件

仓库脚本的 Debug 构建以 `build/qt-msvc2017/bin/Debug` 为运行目录，最关键的运行文件布局如下。

~~~text
build/qt-msvc2017/bin/Debug/
├── ContainerAddQt.exe
├── Qt5Cored.dll
├── Qt5Guid.dll
├── Qt5Widgetsd.dll
├── Qt5Networkd.dll
├── platforms/
│   └── qwindowsd.dll
└── plugins/
    └── ContainerAddHttpPlugin.dll
~~~

1. **应用本体和 Qt 运行库。** `QApplication` 启动需要相应的 Qt Core、Gui、Widgets。应用插件还需要 Qt Network。主程序链接 Qt Widgets，因此项目部署命令显式为插件补充 `--network`。
2. **Qt 自己的框架插件。** `platforms/qwindowsd.dll` 是用于 Windows GUI 的平台插件。它在 `QApplication` 构造时就可能被用到，出错会早于 demo 中加载业务插件的代码。
3. **业务插件。** `plugins/ContainerAddHttpPlugin.dll` 的目录和文件名由宿主代码决定。它由 CMake 的插件目标产生，打包时也要按这个相对路径交付。`windeployqt` 用于收集 Qt 相关依赖，业务插件自身及其额外依赖要在发布清单中核对。

按照项目用同一套 Qt、MSVC、x64 和构建配置编译宿主与插件。Debug 与 Release 分开交付，生产包使用 Release，并验证目标机器的 VC++ 运行库。项目的开发构建使用 `--no-compiler-runtime`，发布包需要由安装流程满足相应依赖。Windows 上还应在未配置开发机 Qt `PATH` 的环境中验证，避免缺失文件被开发环境掩盖。参见 [Qt 5 Windows 部署](https://doc.qt.io/archives/qt-5.15/windows-deployment.html) 和 [Qt 5 插件查找路径](https://doc.qt.io/archives/qt-5.15/deployment-plugins.html)。

## 10. 用退出码、日志和 HTTP 探针逐层排查

Windows 构建与运行前提见 [项目 README](README.md)。从 container-http-demo 目录执行下面的 PowerShell 命令。若服务已经在 `127.0.0.1:18085` 就绪，可以直接运行验证程序。若需要由程序启动容器，使用下文的附加参数。

~~~powershell
.\windows\qt\build.cmd Debug
if ($LASTEXITCODE -ne 0) { throw 'Qt build failed' }

$exe = '.\build\qt-msvc2017\bin\Debug\ContainerAddQt.exe'
$run = Start-Process -FilePath $exe -ArgumentList '--verify' -Wait -PassThru
$run.ExitCode
~~~

也可以让验证程序带上容器启动参数。该模式需要 demo 指定的 Ubuntu WSL 发行版及 Docker 等依赖。Visual Studio F5 已在项目调试配置中传入相应的启动参数。

~~~powershell
$linux = (Resolve-Path .\linux).Path
$arguments = "--verify --start-container " + '"' + $linux + '"'
$run = Start-Process -FilePath $exe -ArgumentList $arguments -Wait -PassThru
$run.ExitCode
~~~

| 观察到的现象 | 下一步 |
| --- | --- |
| Qt 提示无法初始化 Windows 平台插件 | 查同一套件的 Qt 运行库和 `platforms` 目录。打开 Qt 插件诊断，确认程序读取了哪个路径。 |
| `--verify` 退出 2，或 GUI 提示无法加载 Qt 调用插件 | 查宿主计算出的绝对路径、DLL 架构、Qt 依赖和编译配置。将 `instance()` 与接口转换拆开确认失败阶段。 |
| `--verify` 退出 4 | 带 `--start-container` 的启动检查失败。看 WSL 发行版、Docker 启动输出和 Windows 是否能读取 `/calls`。 |
| `--verify` 退出 3 | 已进入异步验证，发生请求错误或结果不等于 5。用 `curl` 单独查服务和响应，并查看插件完成分支。 |
| `--verify` 退出 0 | Qt 路径上的 `add(2, 3)` 返回了预期结果 5。此结果覆盖这次用到的构建、运行库、加载和通信组合。 |
| HTTP 已返回 400 | 服务可达。检查参数是否恰好各出现一次、能否解析为整数，以及输入和结果是否能用带符号 32 位整数表示。 |

查看 Qt 的插件查找和加载诊断，可以在临时 PowerShell 会话把 `QT_DEBUG_PLUGINS` 设为 1，随后从该会话运行同一个 exe。对于配置为 Windows GUI 子系统的程序，在 Visual Studio 调试输出或能收集 Qt 日志的环境查看诊断。再用下面的 HTTP 请求把服务层与 Qt 加载层分开验证。

~~~powershell
# 正常结果，期望 HTTP 200 和正文 5
curl.exe -i 'http://127.0.0.1:18085/add?a=2&b=3'

# 0 也是有效结果，期望 HTTP 200 和正文 0
curl.exe -i 'http://127.0.0.1:18085/add?a=2&b=-2'

# 单个输入合法，但和越界，期望 HTTP 400
curl.exe -i 'http://127.0.0.1:18085/add?a=2147483647&b=1'

# 调用记录为 JSON；浏览器页面位于 /monitor
curl.exe 'http://127.0.0.1:18085/calls'
~~~

Qt 窗口显示的耗时包括 HTTP 往返、服务处理和插件解析。监控页的「库内耗时」用 Python 在 `ctypes` 调用前后计时，还包含 Python 到 C 的调用开销。用这两个计时值比较时，先核对测量区间。源码见 [CallWindow.cpp](windows/qt/CallWindow.cpp) 和 [server.py](linux/server.py)。

实测中，仓库的 Debug 构建成功，Qt 验证复用已经运行的容器，退出码为 0。直接访问 HTTP 接口时，`2 + 3` 和 `2 + (-2)` 分别返回 5 和 0。结果超出 32 位范围，以及重复传入 `a` 并省略 `b` 的请求，均返回 HTTP 400。监控接口能读到成功的调用记录。

## 11. 评审清单

- [ ] 共享头文件能独立包含，包含接口类型、IID 和行为契约，宿主只依赖共享接口。
- [ ] 插件实现类把 `QObject` 放在第一基类，声明 `Q_OBJECT`、`Q_PLUGIN_METADATA`、`Q_INTERFACES`，并能默认构造。
- [ ] 插件目标的 moc 能看到正确的类声明、编译定义与可选元数据文件。宿主与插件有明确的构建和部署路径。
- [ ] 宿主分别诊断插件文件、Qt 插件实例化和接口转换失败，日志能指出实际路径和阶段。
- [ ] 接口文档规定调用与回调线程、成功和错误语义、取消规则和对象所有权。
- [ ] 正常结果、0、负数、越界、失败响应、超时、窗口提前关闭都可按实际契约验证。
- [ ] 插件依赖按目标平台、架构、Qt 套件、编译器和配置一起打包，并在目标环境运行验证。
- [ ] 如支持运行时卸载，退出时能追踪在途请求、回调、线程与接口引用，并检查卸载结果。
- [ ] 更新接口前评估 IID、ABI 与行为契约，维护宿主和插件的兼容组合。

阅读这个 demo 时，可以依次打开 [AddService.h](windows/qt/AddService.h)、[CMakeLists.txt](windows/qt/CMakeLists.txt)、[main.cpp](windows/qt/main.cpp)、[CallWindow.cpp](windows/qt/CallWindow.cpp) 和 [AddHttpPlugin.cpp](windows/qt/AddHttpPlugin.cpp)。从契约出发，跟过构建、加载和一次调用，就能定位代码究竟发生在宿主、插件还是容器。
