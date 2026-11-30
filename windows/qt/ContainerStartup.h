#pragma once

#include <QString>

// 成功时返回空字符串，否则返回供界面或调试输出显示的启动错误。
QString ensureDemoContainer(const QString &linuxSourceDir);
