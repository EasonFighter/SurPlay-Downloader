#pragma once
#include <QString>
class QApplication;

namespace theme {

// 应用深浅色主题（QPalette + 全局 QSS：圆角按钮 / 输入框 / 表格 / 进度条等）
void apply(QApplication &app, bool dark);

// 供界面取色（顶栏、日志等）
QString headerBg(bool dark);
QString headerText(bool dark);
QString headerSubText(bool dark);

} // namespace theme
