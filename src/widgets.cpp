#include "widgets.h"

#include <QEnterEvent>
#include <QFont>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QVBoxLayout>

namespace ui {

// ---------------------------------------------------------------- Card
Card::Card(QWidget *parent, int radius) : QFrame(parent)
{
    setObjectName("card");
    setProperty("radius", radius);
    m_row = new QHBoxLayout(this);
    m_row->setContentsMargins(16, 12, 16, 12);
    m_row->setSpacing(12);
    m_body = new QVBoxLayout;
    m_body->setContentsMargins(0, 0, 0, 0);
    m_body->setSpacing(4);
    m_row->addLayout(m_body, 1);
}

// ---------------------------------------------------------------- Section
Section::Section(const QString &title, QWidget *parent) : QFrame(parent)
{
    setObjectName("section");
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    m_header = new QPushButton(this);
    m_header->setObjectName("sectionHeader");
    m_header->setCursor(Qt::PointingHandCursor);
    m_header->setMinimumHeight(46);
    auto *h = new QHBoxLayout(m_header);
    h->setContentsMargins(16, 0, 14, 0);
    m_title = new QLabel(title, m_header);
    QFont tf = m_title->font();
    tf.setPointSize(11);
    tf.setBold(true);
    m_title->setFont(tf);
    h->addWidget(m_title);
    h->addStretch(1);
    m_count = new QLabel(m_header);
    m_count->setObjectName("mutedSmall");
    h->addWidget(m_count);
    h->addSpacing(10);
    m_arrow = new QLabel(m_header);
    m_arrow->setObjectName("arrow");
    m_arrow->setFixedWidth(16);
    m_arrow->setAlignment(Qt::AlignCenter);
    h->addWidget(m_arrow);
    v->addWidget(m_header);

    m_body = new QWidget(this);
    m_content = new QVBoxLayout(m_body);
    m_content->setContentsMargins(10, 0, 10, 10);
    m_content->setSpacing(6);
    m_body->setVisible(false);
    v->addWidget(m_body);

    connect(m_header, &QPushButton::clicked, this, [this] { setExpanded(!m_expanded); });
    refreshArrow();
}

void Section::setCount(int n)
{
    m_count->setText(QString("(%1)").arg(n));
}

void Section::setLazyBuilder(std::function<void(QVBoxLayout *)> fn)
{
    m_lazyBuild = std::move(fn);
    m_built = false;
}

void Section::ensureBuilt()
{
    if (m_built || !m_lazyBuild)
        return;
    m_built = true;
    m_lazyBuild(m_content);
}

void Section::setExpanded(bool on)
{
    m_expanded = on;
    if (on)
        ensureBuilt();
    m_body->setVisible(on);
    refreshArrow();
}

void Section::refreshArrow()
{
    m_arrow->setText(m_expanded ? "v" : ">");
    // 简单起见：箭头用右侧文字提示
    m_title->setText(m_title->text());
}

// ---------------------------------------------------------------- Chip
Chip::Chip(const QString &text, QWidget *parent) : QPushButton(text, parent)
{
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setMinimumHeight(28);
    setObjectName("chip");
}

// ---------------------------------------------------------------- ItemRow
ItemRow::ItemRow(const QString &badge, const QString &title, const QString &sub,
                 const QString &rightText, QWidget *parent) : QFrame(parent)
{
    setObjectName("itemRow");
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(14, 10, 14, 10);
    h->setSpacing(12);

    auto *bd = new QLabel(badge, this);
    bd->setFixedSize(34, 34);
    bd->setAlignment(Qt::AlignCenter);
    bd->setStyleSheet("background:#3A6B3A; color:#FFFFFF; border-radius:8px; font-weight:700;");
    h->addWidget(bd);

    auto *col = new QVBoxLayout;
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(2);
    auto *t = new QLabel(title, this);
    QFont tf = t->font();
    tf.setPointSize(10);
    tf.setBold(true);
    t->setFont(tf);
    col->addWidget(t);
    if (!sub.isEmpty()) {
        auto *s = new QLabel(sub, this);
        s->setObjectName("muted");
        col->addWidget(s);
    }
    h->addLayout(col, 1);

    m_right = new QLabel(rightText, this);
    m_right->setObjectName("muted");
    h->addWidget(m_right);
    auto *arrow = new QLabel(">", this);
    arrow->setObjectName("arrow");
    h->addWidget(arrow);

    setObjectName("itemRow");
}

void ItemRow::setRightText(const QString &t) { m_right->setText(t); }

void ItemRow::setClickable(bool on)
{
    m_clickable = on;
    setCursor(on ? Qt::PointingHandCursor : Qt::ArrowCursor);
}

void ItemRow::mouseReleaseEvent(QMouseEvent *e)
{
    if (m_clickable && e->button() == Qt::LeftButton)
        emit clicked();
    QFrame::mouseReleaseEvent(e);
}

// ---------------------------------------------------------------- ResourceCard
ResourceCard::ResourceCard(const QString &badge, const QString &title, const QString &tags,
                           const QString &desc, const QString &meta, QWidget *parent)
    : QFrame(parent)
{
    setObjectName("resCard");
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(16, 12, 16, 12);
    h->setSpacing(14);

    auto *ic = new QLabel(badge, this);
    ic->setFixedSize(48, 48);
    ic->setAlignment(Qt::AlignCenter);
    ic->setStyleSheet("background:#3A6B3A; color:#FFFFFF; border-radius:10px;"
                      " font-size:18px; font-weight:700;");
    h->addWidget(ic);

    auto *col = new QVBoxLayout;
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(3);

    auto *tl = new QHBoxLayout;
    tl->setSpacing(8);
    auto *t = new QLabel(title, this);
    QFont tf = t->font();
    tf.setPointSize(10);
    tf.setBold(true);
    t->setFont(tf);
    tl->addWidget(t);
    if (!tags.isEmpty()) {
        auto *tag = new QLabel(tags, this);
        tag->setObjectName("tag");
        tl->addWidget(tag);
    }
    tl->addStretch(1);
    col->addLayout(tl);

    auto *d = new QLabel(desc, this);
    d->setObjectName("desc");
    d->setWordWrap(false);
    col->addWidget(d);

    auto *m = new QLabel(meta, this);
    m->setObjectName("muted");
    col->addWidget(m);

    h->addLayout(col, 1);

    setObjectName("resCard");
}

void ResourceCard::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton)
        emit clicked();
    QFrame::mouseReleaseEvent(e);
}

void ResourceCard::enterEvent(QEnterEvent *e)
{
    setStyleSheet("#resCard { background:#333333; border-radius:10px; }");
    QFrame::enterEvent(e);
}

void ResourceCard::leaveEvent(QEvent *e)
{
    setObjectName("resCard");
    QFrame::leaveEvent(e);
}

} // namespace ui
