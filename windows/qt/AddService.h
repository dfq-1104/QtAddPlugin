#pragma once

#include <QString>
#include <QtPlugin>
#include <functional>

// Qt 主程序与可动态加载插件共用的异步加法接口。
class AddService
{
public:
    // error 为空时 value 才表示有效结果，调用者据此选择显示结果或错误。
    using Completion = std::function<void(int value, const QString &error)>;

    virtual ~AddService() = default;
    // context 为完成回调提供 Qt 对象生命周期。HTTP 插件在它销毁后不再回调。
    virtual void add(int a, int b, QObject *context, Completion complete) = 0;
};

// 版本化的接口标识供宿主识别插件实现，必须与插件元数据和接口声明对应。
#define AddService_iid "org.containeradd.AddService/1.0"
Q_DECLARE_INTERFACE(AddService, AddService_iid)

#ifdef CONTAINER_ADD_HTTP_PLUGIN
#include <QNetworkAccessManager>

// 只有插件目标编译具体实现。CMake 把此头文件加入启用 AUTOMOC 的插件目标。
// Qt 5's moc must see both declarations when source paths contain non-ASCII characters.
class AddHttpPlugin final : public QObject, public AddService
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID AddService_iid)
    Q_INTERFACES(AddService)

public:
    AddHttpPlugin();
    void add(int a, int b, QObject *context, Completion complete) override;

private:
    // 网络管理器随插件存活，可用于它发起的多次异步请求。
    QNetworkAccessManager network;
};
#endif
