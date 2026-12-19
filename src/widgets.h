#pragma once
#include <QFrame>
#include <QPushButton>
#include <QString>
#include <functional>

class QLabel;
class QVBoxLayout;
class QHBoxLayout;

namespace ui {

// 卡片容器（深色圆角块）
class Card : public QFrame
{
    Q_OBJECT
public:
    explicit Card(QWidget *parent = nullptr, int radius = 8);
    QVBoxLayout *body() const { return m_body; }
    QHBoxLayout *row() const { return m_row; }

private:
    QVBoxLayout *m_body = nullptr;
    QHBoxLayout *m_row = nullptr;
};

// 可折叠分组：标题行（标题 + 右侧计数/箭头）+ 内容区
class Section : public QFrame
{
    Q_OBJECT
public:
    explicit Section(const QString &title, QWidget *parent = nullptr);
    void setCount(int n);
    void setExpanded(bool on);
    bool expanded() const { return m_expanded; }
    QVBoxLayout *content() const { return m_content; }
    QPushButton *headerButton() const { return m_header; }

    // 懒加载：内容在第一次展开时才构建（Minecraft 版本有上千条，
    // 提前建控件会让列表打开卡好几秒）
    void setLazyBuilder(std::function<void(QVBoxLayout *)> fn);

private:
    void refreshArrow();
    void ensureBuilt();
    std::function<void(QVBoxLayout *)> m_lazyBuild;
    bool m_built = false;
    QPushButton *m_header = nullptr;
    QLabel      *m_title = nullptr;
    QLabel      *m_count = nullptr;
    QLabel      *m_arrow = nullptr;
    QWidget     *m_body = nullptr;
    QVBoxLayout *m_content = nullptr;
    bool m_expanded = false;
};

// 胶囊按钮（筛选）
class Chip : public QPushButton
{
    Q_OBJECT
public:
    explicit Chip(const QString &text, QWidget *parent = nullptr);
};

// 一行「图标 + 主标题 + 副标题 + 右侧说明」，用于加载器列表/文件列表
class ItemRow : public QFrame
{
    Q_OBJECT
public:
    ItemRow(const QString &badge, const QString &title, const QString &sub,
            const QString &rightText, QWidget *parent = nullptr);
    void setRightText(const QString &t);
    QLabel *rightLabel() const { return m_right; }
    void setClickable(bool on);

signals:
    void clicked();

protected:
    void mouseReleaseEvent(QMouseEvent *e) override;

private:
    QLabel *m_right = nullptr;
    bool m_clickable = false;
};

// 资源卡片（模组/资源包/光影列表用）
class ResourceCard : public QFrame
{
    Q_OBJECT
public:
    ResourceCard(const QString &badge, const QString &title, const QString &tags,
                 const QString &desc, const QString &meta, QWidget *parent = nullptr);

signals:
    void clicked();

protected:
    void mouseReleaseEvent(QMouseEvent *e) override;
    void enterEvent(QEnterEvent *e) override;
    void leaveEvent(QEvent *e) override;
};

} // namespace ui
