#pragma once
#include <QString>
class QApplication;

namespace theme {

enum class Mode { Light, Dark, System };

void    apply(QApplication &app, Mode mode);
bool    isDark(Mode mode);                     // System 时跟随系统配色
Mode    fromString(const QString &s);
QString toString(Mode m);

QString headerBg(bool dark);
QString headerText(bool dark);
QString headerSubText(bool dark);

} // namespace theme
