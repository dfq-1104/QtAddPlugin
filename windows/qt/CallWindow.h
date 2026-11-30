#pragma once

#include <QWidget>

class AddService;
class QLabel;
class QPushButton;
class QSpinBox;

// 管理输入、结果与状态显示，通过 AddService 发起计算。
class CallWindow final : public QWidget
{
public:
    explicit CallWindow(AddService &service);

private:
    void invokeAdd();
    void setStatus(const QString &message, bool failed = false);

    // 服务由外层插件加载器持有，其他控件在加入布局后由 Qt 父子对象树管理。
    AddService &service;
    QSpinBox *first;
    QSpinBox *second;
    QPushButton *invoke;
    QLabel *result;
    QLabel *expression;
    QLabel *status;
};
