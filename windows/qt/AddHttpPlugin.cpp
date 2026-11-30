#include "AddService.h"

#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrlQuery>

AddHttpPlugin::AddHttpPlugin()
{
    // 容器端口经 WSL 发布到本机回环地址，请求直连，避免受系统代理影响。
    network.setProxy(QNetworkProxy(QNetworkProxy::NoProxy));
}

void AddHttpPlugin::add(int a, int b, QObject *context, Completion complete)
{
    // 通过查询参数把两个整数交给容器服务，Windows 侧只处理 HTTP 协议。
    QUrl url(QStringLiteral("http://127.0.0.1:18085/add"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("a"), QString::number(a));
    query.addQueryItem(QStringLiteral("b"), QString::number(b));
    url.setQuery(query);

    QNetworkRequest request(url);
    // 保留原始 HTTP 状态码，交给下面的完成回调统一处理。
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    QNetworkReply *reply = network.get(request);
    // 定时器由本次 reply 持有。请求完成时停止计时，超过 5 秒则中止请求。
    auto *timeout = new QTimer(reply);
    timeout->setSingleShot(true);
    connect(timeout, &QTimer::timeout, reply, &QNetworkReply::abort);
    connect(reply, &QNetworkReply::finished, timeout, &QTimer::stop);
    // 以调用者提供的 QObject 为连接上下文，窗口或应用销毁后 Qt 会断开此回调。
    connect(reply, &QNetworkReply::finished, context, [reply, complete] {
        // 按现有判断顺序先报告已收到的非 200 状态，再区分超时中止和其他网络错误。
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status && status != 200) {
            complete(0, QStringLiteral(u"容器返回 HTTP %1。请检查参数或容器日志。").arg(status));
            return;
        }
        if (reply->error() == QNetworkReply::OperationCanceledError) {
            complete(0, QStringLiteral(u"请求超时。请检查容器是否运行。"));
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            complete(0, QStringLiteral(u"无法连接容器。请检查容器是否运行。"));
            return;
        }

        bool ok = false;
        // 服务在响应正文中返回纯文本整数。是否解析成功以 ok 为准，0 也是有效结果。
        const int value = reply->readAll().trimmed().toInt(&ok);
        complete(value, ok ? QString() : QStringLiteral(u"容器返回的内容不是整数。"));
    });
    // 即使请求完成时调用者已经销毁，这个独立连接仍会安排清理 reply。
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    timeout->start(5000);
}
