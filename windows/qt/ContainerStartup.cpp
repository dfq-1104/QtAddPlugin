#include "ContainerStartup.h"

#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QTimer>
#include <qt_windows.h>

namespace {
void configureProcess(QProcess &process, const QString &exe)
{
    const QDir systemDir(qEnvironmentVariable("SystemRoot", QStringLiteral("C:/Windows"))
                         + QStringLiteral("/System32"));
    process.setProgram(systemDir.filePath(exe));
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
        args->flags &= ~(CREATE_NEW_CONSOLE | DETACHED_PROCESS);
        args->flags |= CREATE_NO_WINDOW;
    });
}

bool runWithDeadline(QProcess &process, int timeoutMs)
{
    QEventLoop loop;
    QTimer deadline;
    deadline.setSingleShot(true);
    QObject::connect(&process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                     &loop, &QEventLoop::quit);
    QObject::connect(&process, &QProcess::errorOccurred, &loop, &QEventLoop::quit);
    QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
    deadline.start(timeoutMs);
    process.start();
    if (process.state() != QProcess::NotRunning) {
        loop.exec();
    }
    if (process.state() != QProcess::NotRunning) {
        process.kill();
        process.waitForFinished(1000);
        return false;
    }
    return process.error() != QProcess::FailedToStart
        && process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
}
}

QString ensureDemoContainer(const QString &linuxSourceDir)
{
    const QDir source(linuxSourceDir);
    if (linuxSourceDir.isEmpty() || !QFileInfo(source.filePath(QStringLiteral("start-visual.sh"))).isFile()) {
        return QStringLiteral(u"找不到容器启动脚本。请检查 Visual Studio 调试参数中的 linux 目录。");
    }

    const QStringList wslArgs{QStringLiteral("-d"), QStringLiteral("Ubuntu"), QStringLiteral("-u"),
                              QStringLiteral("root"), QStringLiteral("--exec")};
    QProcess start;
    configureProcess(start, QStringLiteral("wsl.exe"));
    start.setWorkingDirectory(source.absolutePath());
    start.setArguments(wslArgs + QStringList{QStringLiteral("bash"), QStringLiteral("./start-visual.sh"),
                                             QStringLiteral("ensure")});
    const bool started = runWithDeadline(start, 300000);
    // WSL 自己的诊断可能使用 UTF-16，启动脚本的 stdout 单独读取，用于提取容器 ID。
    const auto output = QString::fromUtf8(start.readAllStandardOutput());
    const auto id = QRegularExpression(QStringLiteral(R"((?:^|\n)CONTAINER_ADD_ID=([0-9a-f]{64})(?:\r?\n|$))"))
                        .match(output);
    if (!started || !id.hasMatch()) {
        const auto errors = start.readAllStandardError();
        const auto details = (QString::fromUtf8(errors.constData(), errors.size()).remove(QChar::Null) + output).trimmed();
        return QStringLiteral(u"请检查 Ubuntu WSL、Docker 和本机端口 18085。\n%1")
            .arg(details.isEmpty() ? start.errorString() : details.right(2000));
    }

    // 按容器 ID 加锁，只保留一个 Windows 侧 WSL 会话。Docker wait 在该容器停止时退出。
    const auto containerId = id.captured(1);
    QProcess keepAlive;
    configureProcess(keepAlive, QStringLiteral("wsl.exe"));
    keepAlive.setStandardOutputFile(QProcess::nullDevice());
    keepAlive.setStandardErrorFile(QProcess::nullDevice());
    keepAlive.setArguments(wslArgs + QStringList{QStringLiteral("flock"), QStringLiteral("-n"),
        QStringLiteral("/run/lock/container-add-%1.lock").arg(containerId), QStringLiteral("docker"),
        QStringLiteral("wait"), containerId});
    if (!keepAlive.startDetached()) {
        return QStringLiteral(u"无法建立保持容器运行的 WSL 会话。\n%1").arg(keepAlive.errorString());
    }

    // 从 Windows 探测只读接口，等回环端口转发和 Python 服务就绪，不产生调用记录。
    QProcess probe;
    configureProcess(probe, QStringLiteral("curl.exe"));
    probe.setArguments({QStringLiteral("--noproxy"), QStringLiteral("*"), QStringLiteral("--fail"),
        QStringLiteral("--silent"), QStringLiteral("--show-error"), QStringLiteral("--retry"),
        QStringLiteral("9"), QStringLiteral("--retry-connrefused"), QStringLiteral("--retry-delay"),
        QStringLiteral("1"), QStringLiteral("--max-time"), QStringLiteral("2"),
        QStringLiteral("http://127.0.0.1:18085/calls")});
    if (runWithDeadline(probe, 15000)) {
        const auto snapshot = QJsonDocument::fromJson(probe.readAllStandardOutput()).object();
        if (snapshot.value(QStringLiteral("count")).isDouble() && snapshot.value(QStringLiteral("calls")).isArray()) {
            return {};
        }
    }
    return QStringLiteral(u"容器已启动，但 Windows 无法读取 http://127.0.0.1:18085/calls。\n%1")
        .arg(QString::fromLocal8Bit(probe.readAllStandardError()).trimmed());
}
