#include "AddService.h"
#include "CallWindow.h"

#include <QApplication>
#include <QDir>
#include <QLibrary>
#include <QMessageBox>
#include <QPluginLoader>
#include <QTimer>
#include <memory>

#ifdef Q_OS_WIN
#include "ContainerStartup.h"
#include <QDebug>
#include <QProgressDialog>
#endif

int main(int argc, char *argv[])
{
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication app(argc, argv);
    const auto arguments = app.arguments();
    const bool verify = arguments.contains(QStringLiteral("--verify"));
    // 以可执行文件所在目录为基准，避免从 Visual Studio 和终端启动时的工作目录差异。
    // 这里加载的是和 Qt 主程序同平台的 HTTP 插件。容器中的 libadd.so 由 Python 加载。
    const QDir appDir(QCoreApplication::applicationDirPath());
#ifdef Q_OS_WIN
    const auto pluginPath = appDir.filePath(QStringLiteral("plugins/ContainerAddHttpPlugin.dll"));
#else
    const auto pluginPath = appDir.filePath(QStringLiteral("plugins/ContainerAddHttpPlugin.so"));
#endif
    QPluginLoader loader(pluginPath);
    loader.setLoadHints(QLibrary::ResolveAllSymbolsHint);
    // instance() 创建插件对象，qobject_cast 再按已声明的接口标识获取 AddService。
    auto *service = qobject_cast<AddService *>(loader.instance());
    if (!service) {
        if (!verify) {
            QMessageBox::critical(nullptr, QStringLiteral(u"无法加载 Qt 调用插件"),
                QStringLiteral(u"请重新生成解决方案。\n%1\n%2").arg(pluginPath, loader.errorString()));
        }
        return 2;
    }

#ifdef Q_OS_WIN
    const int startupArgument = arguments.indexOf(QStringLiteral("--start-container"));
    if (startupArgument >= 0) {
        std::unique_ptr<QProgressDialog> progress;
        if (!verify) {
            progress = std::make_unique<QProgressDialog>();
            progress->setWindowTitle(QStringLiteral(u"准备演示容器"));
            progress->setLabelText(QStringLiteral(u"正在检查 Linux 容器，首次构建镜像可能需要一些时间。"));
            progress->setRange(0, 0);
            progress->setCancelButton(nullptr);
            progress->show();
        }
        const QString error = ensureDemoContainer(arguments.value(startupArgument + 1));
        progress.reset();
        if (!error.isEmpty()) {
            qWarning().noquote() << error;
            if (!verify) {
                QMessageBox::critical(nullptr, QStringLiteral(u"无法启动 Qt 演示所需的容器"), error);
            }
            loader.unload();
            return 4;
        }
    }
#endif

    std::unique_ptr<CallWindow> window;
    if (verify) {
        // 验证模式在事件循环启动后走同一条异步请求链路，用进程退出码报告结果。
        QTimer::singleShot(0, &app, [&app, service] {
            service->add(2, 3, &app, [&app](int value, const QString &error) {
                app.exit(error.isEmpty() && value == 5 ? 0 : 3);
            });
        });
    } else {
        window = std::make_unique<CallWindow>(*service);
        window->show();
    }

    const int status = app.exec();
    // 窗口持有插件服务的引用。先销毁窗口，再请求卸载插件。
    window.reset();
    loader.unload();
    return status;
}
