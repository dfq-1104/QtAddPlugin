#include "CallWindow.h"
#include "AddService.h"

#include <QDesktopServices>
#include <QElapsedTimer>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QUrl>
#include <limits>

namespace {
// 对象名供样式表选择具体控件，多个标签可以共用同一组样式。
QLabel *label(const QString &text, const char *name = "")
{
    auto *widget = new QLabel(text);
    widget->setObjectName(QString::fromLatin1(name));
    return widget;
}

QSpinBox *input(int value, const QString &name)
{
    auto *widget = new QSpinBox;
    // 输入框允许完整的有符号 int 范围。两个输入的和需要在点击时单独检查。
    widget->setRange(std::numeric_limits<int>::min(), std::numeric_limits<int>::max());
    widget->setValue(value);
    widget->setAlignment(Qt::AlignCenter);
    widget->setAccessibleName(name);
    widget->setMinimumWidth(125);
    return widget;
}
}

CallWindow::CallWindow(AddService &addService)
    : service(addService),
      first(input(2, QStringLiteral(u"参数 a"))), second(input(3, QStringLiteral(u"参数 b"))),
      invoke(new QPushButton(QStringLiteral(u"调用 add"))),
      result(label(QStringLiteral(u"—"), "result")),
      expression(label(QStringLiteral(u"等待调用"), "expression")),
      status(label(QStringLiteral(u"容器地址 127.0.0.1:18085"), "status"))
{
    setObjectName(QStringLiteral("dashboard"));
    setWindowTitle(QStringLiteral(u"Windows 调用 Linux 动态库 · Qt"));
    setFont(QFont(QStringLiteral("Microsoft YaHei UI"), 10));
    resize(740, 376);
    setMinimumSize(670, 350);
    setStyleSheet(QStringLiteral(R"(
        QWidget#dashboard { background: #edf3f7; color: #172d46; }
        QWidget#header { background: #172d46; }
        QLabel#title { color: white; font-size: 25px; font-weight: 700; }
        QLabel#route { color: #cce0eb; }
        QWidget#parameters { background: white; }
        QWidget#response { background: #deefee; }
        QLabel#heading { color: #172d46; font-size: 17px; font-weight: 700; }
        QLabel#caption, QLabel#status { color: #486178; }
        QSpinBox { background: #f7fafc; border: 1px solid #bfceda; padding: 5px; }
        QSpinBox:focus { border: 2px solid #007268; padding: 4px; }
        QPushButton#invoke { background: #007268; color: white; border: 2px solid transparent; padding: 7px; }
        QPushButton#invoke:hover { background: #005e57; }
        QPushButton#invoke:focus { border-color: #172d46; }
        QPushButton#invoke:disabled { background: #486178; }
        QPushButton#monitor { color: #006860; background: transparent; border: 2px solid transparent; padding: 4px; }
        QPushButton#monitor:hover { text-decoration: underline; }
        QPushButton#monitor:focus { border-color: #007268; }
        QLabel#result { color: #007268; font: 700 45px Consolas; }
        QLabel#expression { color: #172d46; font: 15px Consolas; }
    )"));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // 顶部显示本示例的调用路径，中间两列分别放输入控件和响应详情。
    auto *header = new QWidget;
    header->setObjectName(QStringLiteral("header"));
    auto *headerLayout = new QVBoxLayout(header);
    headerLayout->setContentsMargins(24, 15, 24, 17);
    headerLayout->setSpacing(6);
    headerLayout->addWidget(label(QStringLiteral(u"Windows 调用 Linux 动态库"), "title"));
    headerLayout->addWidget(label(QStringLiteral(u"Qt 插件  →  HTTP  →  libadd.so"), "route"));
    root->addWidget(header);

    auto *body = new QHBoxLayout;
    body->setContentsMargins(20, 18, 20, 0);
    body->setSpacing(12);
    auto *parameters = new QWidget;
    parameters->setObjectName(QStringLiteral("parameters"));
    auto *fields = new QGridLayout(parameters);
    fields->setContentsMargins(18, 15, 18, 17);
    fields->setHorizontalSpacing(12);
    fields->setVerticalSpacing(8);
    fields->addWidget(label(QStringLiteral(u"调用参数"), "heading"), 0, 0, 1, 2);
    auto *firstLabel = label(QStringLiteral(u"参数 a"), "caption");
    auto *secondLabel = label(QStringLiteral(u"参数 b"), "caption");
    firstLabel->setBuddy(first);
    secondLabel->setBuddy(second);
    fields->addWidget(firstLabel, 1, 0);
    fields->addWidget(secondLabel, 1, 1);
    fields->addWidget(first, 2, 0);
    fields->addWidget(second, 2, 1);
    invoke->setObjectName(QStringLiteral("invoke"));
    invoke->setMinimumHeight(38);
    fields->addWidget(invoke, 3, 0, 1, 2);
    fields->setRowStretch(4, 1);
    body->addWidget(parameters, 1);

    auto *response = new QWidget;
    response->setObjectName(QStringLiteral("response"));
    auto *answer = new QVBoxLayout(response);
    answer->setContentsMargins(20, 15, 20, 16);
    answer->setSpacing(5);
    answer->addWidget(label(QStringLiteral(u"返回值"), "heading"));
    answer->addWidget(result);
    expression->setWordWrap(true);
    answer->addWidget(expression);
    answer->addStretch();
    body->addWidget(response, 1);
    root->addLayout(body, 1);

    auto *footer = new QHBoxLayout;
    footer->setContentsMargins(20, 9, 20, 9);
    status->setWordWrap(true);
    footer->addWidget(status, 1);
    auto *monitor = new QPushButton(QStringLiteral(u"打开容器调用记录"));
    monitor->setObjectName(QStringLiteral("monitor"));
    footer->addWidget(monitor);
    root->addLayout(footer);

    connect(invoke, &QPushButton::clicked, this, &CallWindow::invokeAdd);
    // 监控网页由容器提供，直接交给系统默认浏览器打开。
    connect(monitor, &QPushButton::clicked, this, [this] {
        if (!QDesktopServices::openUrl(QUrl(QStringLiteral("http://127.0.0.1:18085/monitor")))) {
            setStatus(QStringLiteral(u"请在浏览器打开 127.0.0.1:18085/monitor。"), true);
        }
    });
}

void CallWindow::invokeAdd()
{
    const int a = first->value();
    const int b = second->value();
    // 先把一个操作数提升为 64 位再相加，检查结果时就不会触发 32 位溢出。
    const auto sum = static_cast<qint64>(a) + b;
    const QString call = QStringLiteral("add(%1, %2)").arg(a).arg(b);
    result->setText(QStringLiteral(u"—"));
    expression->setText(call);
    if (sum < std::numeric_limits<int>::min() || sum > std::numeric_limits<int>::max()) {
        setStatus(QStringLiteral(u"结果超出 32 位整数范围，请调整参数。"), true);
        return;
    }

    // 等待期间暂禁按钮，避免同一窗口发起重叠调用。界面仍由 Qt 事件循环驱动。
    invoke->setEnabled(false);
    setStatus(QStringLiteral(u"正在等待容器返回结果…"));
    QElapsedTimer timer;
    timer.start();
    // 按值保存本次表达式和计时器。用户修改输入框后，响应仍对应发出时的参数。
    service.add(a, b, this, [this, call, timer](int value, const QString &error) {
        // 成功和失败都恢复按钮。成功耗时包含整段 HTTP 往返和插件解析。
        invoke->setEnabled(true);
        if (!error.isEmpty()) {
            setStatus(error, true);
            return;
        }
        result->setNum(value);
        expression->setText(call + QStringLiteral(" = %1").arg(value));
        setStatus(QStringLiteral(u"HTTP 调用成功 · %1 ms").arg(timer.elapsed()));
    });
}

void CallWindow::setStatus(const QString &message, bool failed)
{
    status->setStyleSheet(failed ? QStringLiteral("color: #8b431d") : QString());
    status->setText(message);
}
