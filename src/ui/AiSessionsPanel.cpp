#include "ui/AiSessionsPanel.h"

#include "ui/Icons.h"

#include <QBrush>
#include <QDateTime>
#include <QFont>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMenu>
#include <QPainter>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

namespace miniobsidian {

namespace {

QString sessionGroupName(qint64 updatedAtMs, qint64 nowMs)
{
    if (updatedAtMs <= 0) {
        return QStringLiteral("Today");
    }
    const qint64 diffSec = qMax<qint64>(0, (nowMs - updatedAtMs) / 1000);
    const QDateTime nowDt = QDateTime::fromMSecsSinceEpoch(nowMs);
    const QDateTime upDt = QDateTime::fromMSecsSinceEpoch(updatedAtMs);
    if (upDt.date() == nowDt.date() || diffSec < 24 * 3600) {
        return QStringLiteral("Today");
    }
    const qint64 days = diffSec / (24 * 3600);
    if (days <= 14) {
        return QStringLiteral("Past 2 weeks");
    }
    if (days <= 30) {
        return QStringLiteral("Past month");
    }
    return QStringLiteral("Older");
}

} // namespace

AiContextRing::AiContextRing(QWidget* parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("AiContextRing"));
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setUsage(0, QStringLiteral("上下文占用估算: 0%"));
}

void AiContextRing::setUsage(int percent, const QString& detailTooltip)
{
    m_percent = qBound(0, percent, 100);
    if (!detailTooltip.isEmpty()) {
        setToolTip(detailTooltip);
    }
    updateGeometry();
    update();
}

void AiContextRing::setTheme(const ThemeColors& colors)
{
    m_colors = colors;
    update();
}

QSize AiContextRing::sizeHint() const
{
    return QSize(48, 20);
}

QSize AiContextRing::minimumSizeHint() const
{
    return QSize(44, 20);
}

void AiContextRing::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF ringRect(2.0, (height() - 12.0) / 2.0, 12.0, 12.0);
    QColor track = m_colors.muted;
    track.setAlpha(75);
    QPen trackPen(track, 2.0);
    p.setPen(trackPen);
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(ringRect);

    QColor arcColor = m_colors.accent.isValid() ? m_colors.accent : QColor(0x7b, 0x6c, 0xd9);
    if (m_percent >= 90) {
        arcColor = QColor(0xdc, 0x26, 0x26);
    } else if (m_percent >= 75) {
        arcColor = QColor(0xd9, 0x77, 0x06);
    }

    if (m_percent > 0) {
        QPen arcPen(arcColor, 2.1, Qt::SolidLine, Qt::RoundCap);
        p.setPen(arcPen);
        const int span16 = -qRound((m_percent / 100.0) * 360.0 * 16.0);
        p.drawArc(ringRect, 90 * 16, span16);
    }

    QFont f = font();
    f.setPointSizeF(9.0);
    p.setFont(f);
    p.setPen(m_colors.muted);
    const QRect textRect(18, 0, width() - 18, height());
    p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("%1%").arg(m_percent));
}

// ---------------------------------------------------------------------------

AiSessionsPanel::AiSessionsPanel(QWidget* parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("AiSessionsRail"));
    setMinimumWidth(145);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 2, 4, 4);
    layout->setSpacing(4);

    auto makeActionBtn = [this](const QString& text, UiIcon icon, bool checkable, const QString& tip) {
        auto* btn = new QToolButton(this);
        btn->setObjectName(QStringLiteral("AiRailActionBtn"));
        btn->setText(text);
        btn->setIcon(makeIcon(icon));
        btn->setIconSize(QSize(13, 13));
        btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        btn->setCheckable(checkable);
        btn->setFixedHeight(24);
        btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setToolTip(tip);
        return btn;
    };

    m_newBtn = makeActionBtn(QStringLiteral(" New"), UiIcon::Pencil, false, QStringLiteral("开启新的多轮对话"));
    m_searchBtn = makeActionBtn(QStringLiteral(" Search"), UiIcon::Search, true, QStringLiteral("筛选历史对话"));
    m_archiveBtn = makeActionBtn(QStringLiteral(" Archive"), UiIcon::Folder, true, QStringLiteral("切换查看已归档会话"));

    connect(m_newBtn, &QToolButton::clicked, this, &AiSessionsPanel::newSessionRequested);
    connect(m_searchBtn, &QToolButton::toggled, this, [this](bool visible) {
        if (!m_searchEdit) {
            return;
        }
        m_searchEdit->setVisible(visible);
        if (visible) {
            m_searchEdit->setFocus();
        } else {
            m_searchEdit->clear();
        }
    });
    connect(m_archiveBtn, &QToolButton::toggled, this, [this](bool checked) {
        m_showArchived = checked;
        rebuildList();
    });

    layout->addWidget(m_newBtn);
    layout->addWidget(m_searchBtn);
    layout->addWidget(m_archiveBtn);

    m_searchEdit = new QLineEdit(this);
    m_searchEdit->setObjectName(QStringLiteral("AiSessionSearchInput"));
    m_searchEdit->setPlaceholderText(QStringLiteral("搜索对话..."));
    m_searchEdit->setClearButtonEnabled(true);
    m_searchEdit->setFixedHeight(23);
    m_searchEdit->hide();
    connect(m_searchEdit, &QLineEdit::textChanged, this, [this](const QString&) { rebuildList(); });
    layout->addWidget(m_searchEdit);

    auto* headerRow = new QHBoxLayout();
    headerRow->setContentsMargins(4, 6, 2, 0);
    headerRow->setSpacing(4);
    auto* headerLbl = new QLabel(QStringLiteral("SESSIONS"), this);
    headerLbl->setObjectName(QStringLiteral("AiSessionGroupLabel"));
    m_moreBtn = new QToolButton(this);
    m_moreBtn->setObjectName(QStringLiteral("IconButton"));
    m_moreBtn->setIcon(makeIcon(UiIcon::More));
    m_moreBtn->setIconSize(QSize(13, 13));
    m_moreBtn->setFixedSize(20, 20);
    m_moreBtn->setCursor(Qt::PointingHandCursor);
    m_moreBtn->setToolTip(QStringLiteral("会话管理操作"));
    connect(m_moreBtn, &QToolButton::clicked, this, [this]() {
        QMenu menu(this);
        if (!m_activeSessionId.isEmpty()) {
            bool isArch = false;
            for (const AiSessionMeta& s : m_sessions) {
                if (s.id == m_activeSessionId) {
                    isArch = s.archived;
                    break;
                }
            }
            QAction* archAct = menu.addAction(isArch ? QStringLiteral("取消归档当前对话")
                                                     : QStringLiteral("归档当前对话"));
            connect(archAct, &QAction::triggered, this, [this]() {
                emit toggleArchiveSessionRequested(m_activeSessionId);
            });
            QAction* exportAct = menu.addAction(QStringLiteral("将当前对话导出为笔记"));
            connect(exportAct, &QAction::triggered, this, &AiSessionsPanel::exportSessionRequested);
        } else {
            QAction* noneAct = menu.addAction(QStringLiteral("暂无活动会话"));
            noneAct->setEnabled(false);
        }
        menu.exec(QCursor::pos());
    });
    headerRow->addWidget(headerLbl);
    headerRow->addStretch(1);
    headerRow->addWidget(m_moreBtn);
    layout->addLayout(headerRow);

    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("AiSessionList"));
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        if (!item) {
            return;
        }
        const QString id = item->data(Qt::UserRole).toString();
        if (!id.isEmpty()) {
            emit sessionSelected(id);
        }
    });
    connect(m_list, &QListWidget::customContextMenuRequested, this, &AiSessionsPanel::showContextMenu);
    layout->addWidget(m_list, 1);

    refreshIcons();
}

void AiSessionsPanel::setSessions(const QVector<AiSessionMeta>& sessions,
                                  const QString& activeSessionId)
{
    m_sessions = sessions;
    m_activeSessionId = activeSessionId;
    rebuildList();
}

void AiSessionsPanel::setTheme(const ThemeColors& colors)
{
    m_colors = colors;
    refreshIcons();
    rebuildList();
}

void AiSessionsPanel::refreshIcons()
{
    const QColor iconColor = m_colors.dark ? QColor(0x9a, 0x9a, 0x9f) : QColor(0x5f, 0x5f, 0x66);
    if (m_newBtn) {
        m_newBtn->setIcon(makeIcon(UiIcon::Pencil, iconColor));
    }
    if (m_searchBtn) {
        m_searchBtn->setIcon(makeIcon(UiIcon::Search, iconColor));
    }
    if (m_archiveBtn) {
        m_archiveBtn->setIcon(makeIcon(UiIcon::Folder, iconColor));
    }
    if (m_moreBtn) {
        m_moreBtn->setIcon(makeIcon(UiIcon::More, iconColor));
    }
}

void AiSessionsPanel::rebuildList()
{
    if (!m_list) {
        return;
    }
    const QSignalBlocker blocker(m_list);
    m_list->clear();

    const QString query = m_searchEdit ? m_searchEdit->text().trimmed() : QString();
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();

    auto addHeader = [this](const QString& label) {
        auto* hdr = new QListWidgetItem(label, m_list);
        hdr->setFlags(Qt::NoItemFlags);
        QFont f = hdr->font();
        f.setPointSizeF(9.0);
        f.setBold(true);
        hdr->setFont(f);
        hdr->setForeground(QBrush(m_colors.muted));
    };

    auto addSessionItem = [this](const AiSessionMeta& s) {
        const QString title = s.title.trimmed().isEmpty() ? QStringLiteral("新对话") : s.title.trimmed();
        auto* item = new QListWidgetItem(title, m_list);
        item->setData(Qt::UserRole, s.id);
        item->setData(Qt::UserRole + 1, s.archived);
        item->setToolTip(title);
        if (s.id == m_activeSessionId) {
            QFont f = item->font();
            f.setBold(true);
            item->setFont(f);
            m_list->setCurrentItem(item);
        }
    };

    if (m_showArchived) {
        QVector<AiSessionMeta> archived;
        for (const AiSessionMeta& s : m_sessions) {
            if (!s.archived) {
                continue;
            }
            const QString t = s.title.isEmpty() ? QStringLiteral("新对话") : s.title;
            if (!query.isEmpty() && !t.contains(query, Qt::CaseInsensitive)) {
                continue;
            }
            archived.push_back(s);
        }
        addHeader(QStringLiteral("Archived"));
        if (archived.isEmpty()) {
            auto* empty = new QListWidgetItem(QStringLiteral("暂无归档会话"), m_list);
            empty->setFlags(Qt::NoItemFlags);
            empty->setForeground(QBrush(m_colors.muted));
            return;
        }
        for (const AiSessionMeta& s : archived) {
            addSessionItem(s);
        }
        return;
    }

    const QStringList groupOrder = {
        QStringLiteral("Today"),
        QStringLiteral("Past 2 weeks"),
        QStringLiteral("Past month"),
        QStringLiteral("Older")
    };
    QHash<QString, QVector<AiSessionMeta>> buckets;
    for (const AiSessionMeta& s : m_sessions) {
        if (s.archived) {
            continue;
        }
        const QString t = s.title.isEmpty() ? QStringLiteral("新对话") : s.title;
        if (!query.isEmpty() && !t.contains(query, Qt::CaseInsensitive)) {
            continue;
        }
        const QString grp = sessionGroupName(s.updatedAtMs, nowMs);
        buckets[grp].push_back(s);
    }

    bool any = false;
    for (const QString& grp : groupOrder) {
        const QVector<AiSessionMeta> items = buckets.value(grp);
        if (items.isEmpty()) {
            continue;
        }
        any = true;
        addHeader(grp);
        for (const AiSessionMeta& s : items) {
            addSessionItem(s);
        }
    }
    if (!any) {
        auto* empty = new QListWidgetItem(
            query.isEmpty() ? QStringLiteral("暂无会话") : QStringLiteral("无匹配会话"),
            m_list);
        empty->setFlags(Qt::NoItemFlags);
        empty->setForeground(QBrush(m_colors.muted));
    }
}

void AiSessionsPanel::showContextMenu(const QPoint& pos)
{
    if (!m_list) {
        return;
    }
    QListWidgetItem* item = m_list->itemAt(pos);
    if (!item) {
        return;
    }
    const QString id = item->data(Qt::UserRole).toString();
    if (id.isEmpty()) {
        return;
    }
    const bool archived = item->data(Qt::UserRole + 1).toBool();

    QMenu menu(this);
    QAction* renameAct = menu.addAction(QStringLiteral("重命名…"));
    QAction* archAct = menu.addAction(archived ? QStringLiteral("取消归档") : QStringLiteral("归档"));
    QAction* exportAct = (id == m_activeSessionId)
        ? menu.addAction(QStringLiteral("导出为笔记"))
        : nullptr;
    menu.addSeparator();
    QAction* delAct = menu.addAction(QStringLiteral("删除对话"));

    QAction* chosen = menu.exec(m_list->viewport()->mapToGlobal(pos));
    if (!chosen) {
        return;
    }
    if (chosen == renameAct) {
        bool ok = false;
        const QString next = QInputDialog::getText(
            this, QStringLiteral("重命名对话"), QStringLiteral("新标题:"),
            QLineEdit::Normal, item->text(), &ok).trimmed();
        if (ok && !next.isEmpty()) {
            emit renameSessionRequested(id, next);
        }
    } else if (chosen == archAct) {
        emit toggleArchiveSessionRequested(id);
    } else if (exportAct && chosen == exportAct) {
        emit exportSessionRequested();
    } else if (chosen == delAct) {
        emit deleteSessionRequested(id);
    }
}

} // namespace miniobsidian
