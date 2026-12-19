#include "theme.h"

#include <QApplication>
#include <QGuiApplication>
#include <QPalette>
#include <QStyle>
#include <QStyleHints>
#include <QStyleFactory>

namespace theme {

Mode fromString(const QString &s)
{
    if (s == "dark")   return Mode::Dark;
    if (s == "system") return Mode::System;
    return Mode::Light;
}

QString toString(Mode m)
{
    if (m == Mode::Dark)   return "dark";
    if (m == Mode::System) return "system";
    return "light";
}

bool isDark(Mode mode)
{
    if (mode == Mode::Dark)   return true;
    if (mode == Mode::Light)  return false;
    // 跟随系统：Qt 6.5+ 能读到系统配色
    if (QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark)
        return true;
    const QColor w = QGuiApplication::palette().color(QPalette::Window);
    return w.lightness() < 128;
}

QString headerBg(bool dark)      { return dark ? "#1E6FD9" : "#0078D4"; }
QString headerText(bool dark)    { return "#FFFFFF"; }
QString headerSubText(bool dark) { return dark ? "#9CA3AF" : "#CFE8FF"; }

void apply(QApplication &app, Mode mode)
{
    const bool dark = isDark(mode);
    // 基础风格：浅色保持 Windows 原生观感；深色在 Fusion 上套调色板更稳
    if (dark)
        app.setStyle(QStyleFactory::create("Fusion"));
    else
        app.setStyle(QStyleFactory::create("windowsvista"));

    QPalette p;
    if (dark) {
        p.setColor(QPalette::Window,          QColor("#1B1B1B"));
        p.setColor(QPalette::WindowText,      QColor("#E6E6E6"));
        p.setColor(QPalette::Base,            QColor("#232323"));
        p.setColor(QPalette::AlternateBase,   QColor("#2A2A2B"));
        p.setColor(QPalette::ToolTipBase,     QColor("#2A2A2B"));
        p.setColor(QPalette::ToolTipText,     QColor("#E6E6E6"));
        p.setColor(QPalette::Text,            QColor("#E6E6E6"));
        p.setColor(QPalette::Button,          QColor("#2B2B2B"));
        p.setColor(QPalette::ButtonText,      QColor("#E6E6E6"));
        p.setColor(QPalette::BrightText,      QColor("#FF6B6B"));
        p.setColor(QPalette::Link,            QColor("#4EA1F3"));
        p.setColor(QPalette::Highlight,       QColor("#1E6FD9"));
        p.setColor(QPalette::HighlightedText, QColor("#FFFFFF"));
        p.setColor(QPalette::PlaceholderText, QColor("#8A8A8A"));
        p.setColor(QPalette::Disabled, QPalette::Text,       QColor("#6E6E6E"));
        p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor("#6E6E6E"));
        p.setColor(QPalette::Disabled, QPalette::WindowText, QColor("#6E6E6E"));
    } else {
        p = app.style()->standardPalette();
        p.setColor(QPalette::Highlight,       QColor("#0078D4"));
        p.setColor(QPalette::HighlightedText, QColor("#FFFFFF"));
    }
    app.setPalette(p);

    // 圆角按钮 + 统一控件观感（两套主题都用同一套几何，只换颜色）
    const QString bg      = dark ? "#333335" : "#FBFBFB";
    const QString bgHover = dark ? "#3E3E41" : "#F0F6FC";
    const QString bgPress = dark ? "#2A2A2C" : "#E1EEF9";
    const QString border  = dark ? "#4A4A4D" : "#C9C9C9";
    const QString text    = dark ? "#E6E6E6" : "#1B1B1B";
    const QString accent  = "#1E6FD9";
    const QString accentHi = dark ? "#3B9BE8" : "#1A88DB";
    const QString base    = dark ? "#1E1E1E" : "#FFFFFF";
    const QString panel   = dark ? "#232323" : "#F3F3F3";
    const QString muted   = dark ? "#9A9A9A" : "#6B6B6B";

    const QString qss = QString(R"(
QPushButton {
    background: %1;
    color: %5;
    border: 1px solid %4;
    border-radius: 6px;
    padding: 6px 14px;
    min-height: 18px;
}
QPushButton:hover   { background: %2; border-color: %6; }
QPushButton:pressed { background: %3; }
QPushButton:disabled{ color: %9; }
QPushButton:checked { background: %6; color: #FFFFFF; border-color: %6; }
QPushButton:default { border-color: %6; }

QPushButton#accent {
    background: %6; color: #FFFFFF; border: 1px solid %6; font-weight: 600;
}
QPushButton#accent:hover   { background: %7; border-color: %7; }
QPushButton#accent:pressed { background: #005A9E; border-color: #005A9E; }

QLineEdit, QComboBox, QSpinBox {
    background: %8;
    color: %5;
    border: 1px solid %4;
    border-radius: 6px;
    padding: 5px 8px;
    selection-background-color: %6;
}
QLineEdit:focus, QComboBox:focus { border-color: %6; }
QComboBox::drop-down { border: none; width: 20px; }
QComboBox QAbstractItemView {
    background: %8; color: %5; border: 1px solid %4;
    selection-background-color: %6; selection-color: #FFFFFF;
}

QGroupBox {
    background: %10;
    border: 1px solid %4;
    border-radius: 8px;
    margin-top: 10px;
    padding: 10px 10px 8px 10px;
    color: %5;
}
QGroupBox::title {
    subcontrol-origin: margin;
    left: 10px;
    padding: 0 4px;
}

QTableWidget, QListWidget, QPlainTextEdit, QTextEdit {
    background: %8;
    color: %5;
    border: 1px solid %4;
    border-radius: 8px;
    gridline-color: %4;
}
QHeaderView::section {
    background: %10;
    color: %5;
    border: none;
    border-right: 1px solid %4;
    border-bottom: 1px solid %4;
    padding: 6px 8px;
}
QTableWidget::item:selected, QListWidget::item:selected {
    background: %6; color: #FFFFFF;
}

QProgressBar {
    background: %10;
    border: 1px solid %4;
    border-radius: 6px;
    text-align: center;
    height: 18px;
}
QProgressBar::chunk { background: %6; border-radius: 5px; }

QListWidget#nav {
    background: %10;
    border: none;
    border-radius: 0;
}
QListWidget#nav::item { padding: 9px 14px; border-radius: 6px; margin: 1px 8px; }
QListWidget#nav::item:selected { background: %6; color: #FFFFFF; }

QLabel#hint { color: %9; }
QStatusBar { color: %9; }
QScrollBar:vertical {
    background: transparent; width: 12px; margin: 2px;
}
QScrollBar::handle:vertical {
    background: %4; border-radius: 5px; min-height: 24px;
}
QScrollBar::add-line, QScrollBar::sub-line { height: 0; }
)")
        .arg(bg, bgHover, bgPress, border, text, accent, accentHi, base,
             QString(dark ? "#6E6E6E" : "#9A9A9A"))
        .arg(panel);
    // 卡片 / 分组 / 胶囊 等自定义组件的配色（跟随主题，避免写死在控件里）
    const QString extra = QString(R"(
QFrame#card, QFrame#itemRow, QFrame#resCard {
    background: %1; border-radius: 8px;
}
QFrame#itemRow:hover, QFrame#resCard:hover { background: %2; }
QPushButton#sectionHeader {
    background: %1; border: none; border-radius: 8px;
    text-align: left; padding: 0 14px; color: %4;
}
QPushButton#sectionHeader:hover { background: %2; }
QPushButton#chip {
    background: transparent; color: %3; border: none;
    border-radius: 14px; padding: 4px 14px;
}
QPushButton#chip:hover { background: %2; color: %4; }
QPushButton#chip:checked { background: %5; color: #FFFFFF; font-weight: 600; }
QLabel#muted, QLabel#mutedSmall, QLabel#arrow { color: %3; }
QLabel#desc { color: %4; }
QLabel#tag { color: %6; }
QPushButton#moreBtn {
    background: transparent; color: %6; border: 1px dashed %3;
    border-radius: 6px; padding: 7px 12px; margin-top: 2px;
}
QPushButton#moreBtn:hover { background: %2; color: %4; }
QPushButton#iconBtn {
    background: transparent; color: %4; border: none;
    border-radius: 15px; font-size: 15px;
}
QPushButton#iconBtn:hover { background: %2; }
QLineEdit#versionEdit {
    background: %7; border: 1px solid %4; border-radius: 6px;
    padding: 4px 10px; font-size: 13px;
}
QFrame#itemRow[selected="true"] { background: %5; }
QFrame#itemRow[selected="true"] QLabel { color: #FFFFFF; }
)")
        .arg(panel, bgHover, muted, text, accent,
             dark ? "#8FB8E8" : "#1E6FD9", base);
    app.setStyleSheet(qss + extra);
}

} // namespace theme
