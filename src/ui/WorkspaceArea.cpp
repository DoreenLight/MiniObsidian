#include "ui/WorkspaceArea.h"

#include <QApplication>
#include <QEvent>
#include <QJsonArray>
#include <QSplitter>
#include <QTabBar>
#include <QTabWidget>
#include <QVBoxLayout>

namespace miniobsidian {

WorkspaceArea::WorkspaceArea(QWidget* parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("WorkspaceArea"));
    m_rootLayout = new QVBoxLayout(this);
    m_rootLayout->setContentsMargins(0, 0, 0, 0);
    m_rootLayout->setSpacing(0);

    m_primaryPane = createPaneWidget(QStringLiteral("CenterTabs"), this);
    m_activePane = m_primaryPane;
    m_rootWidget = m_primaryPane;
    m_panes.push_back(m_primaryPane);
    m_rootLayout->addWidget(m_rootWidget);

    if (qApp) {
        connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) {
            if (!now) {
                return;
            }
            QWidget* cur = now;
            while (cur && cur != this) {
                if (auto* tabs = qobject_cast<QTabWidget*>(cur)) {
                    if (m_panes.contains(tabs)) {
                        setActivePane(tabs);
                        return;
                    }
                }
                cur = cur->parentWidget();
            }
        });
    }
    refreshPaneStyles();
}

QTabWidget* WorkspaceArea::createPaneWidget(const QString& objectName, QWidget* parent)
{
    auto* pane = new QTabWidget(parent);
    pane->setObjectName(objectName);
    pane->setDocumentMode(true);
    pane->setTabsClosable(true);
    pane->setMovable(true);
    if (QTabBar* bar = pane->tabBar()) {
        bar->setExpanding(false);
        bar->setDrawBase(false);
        bar->setContextMenuPolicy(Qt::CustomContextMenu);
        bar->installEventFilter(this);
    }
    pane->installEventFilter(this);
    return pane;
}

QString WorkspaceArea::nextSplitPaneName()
{
    bool hasSecondary = false;
    for (QTabWidget* pane : m_panes) {
        if (pane && pane->objectName() == QLatin1String("SecondaryTabs")) {
            hasSecondary = true;
            break;
        }
    }
    if (!hasSecondary) {
        return QStringLiteral("SecondaryTabs");
    }
    while (true) {
        const QString candidate = QStringLiteral("SplitTabs_%1").arg(m_nextSplitId++);
        bool clash = false;
        for (QTabWidget* pane : m_panes) {
            if (pane && pane->objectName() == candidate) {
                clash = true;
                break;
            }
        }
        if (!clash) {
            return candidate;
        }
    }
}

QTabWidget* WorkspaceArea::activePane() const
{
    if (m_activePane && m_panes.contains(m_activePane) && !m_activePane->isHidden()) {
        return m_activePane;
    }
    return m_primaryPane;
}

void WorkspaceArea::setActivePane(QTabWidget* pane)
{
    if (!pane || !m_panes.contains(pane) || m_activePane == pane) {
        return;
    }
    m_activePane = pane;
    refreshPaneStyles();
    emit activePaneChanged(m_activePane);
}

QTabWidget* WorkspaceArea::paneForWidget(const QWidget* page) const
{
    if (!page) {
        return nullptr;
    }
    for (QTabWidget* pane : m_panes) {
        if (pane && pane->indexOf(const_cast<QWidget*>(page)) >= 0) {
            return pane;
        }
    }
    return nullptr;
}

QTabWidget* WorkspaceArea::createSplitPaneFor(QTabWidget* sourcePane, Qt::Orientation orientation)
{
    if (!sourcePane || !m_panes.contains(sourcePane)) {
        return nullptr;
    }
    const QString name = nextSplitPaneName();
    QTabWidget* newPane = nullptr;

    if (sourcePane == m_rootWidget || sourcePane->parentWidget() == this) {
        const int total = qMax(400, orientation == Qt::Horizontal ? width() : height());
        auto* splitter = new QSplitter(orientation, this);
        splitter->setObjectName(QStringLiteral("WorkspaceSplitter"));
        splitter->setHandleWidth(2);
        splitter->setChildrenCollapsible(false);

        m_rootLayout->removeWidget(sourcePane);
        splitter->addWidget(sourcePane);
        newPane = createPaneWidget(name, splitter);
        splitter->addWidget(newPane);
        m_rootLayout->addWidget(splitter);
        m_rootWidget = splitter;
        splitter->setSizes({total / 2, total / 2});
    } else if (auto* parentSplitter = qobject_cast<QSplitter*>(sourcePane->parentWidget())) {
        const int idx = parentSplitter->indexOf(sourcePane);
        if (idx < 0) {
            return nullptr;
        }
        const QList<int> oldSizes = parentSplitter->sizes();
        if (parentSplitter->orientation() == orientation) {
            newPane = createPaneWidget(name, parentSplitter);
            parentSplitter->insertWidget(idx + 1, newPane);
            if (oldSizes.size() == parentSplitter->count() - 1) {
                QList<int> nextSizes = oldSizes;
                const int half = qMax(120, nextSizes.value(idx, 400) / 2);
                nextSizes[idx] = half;
                nextSizes.insert(idx + 1, half);
                parentSplitter->setSizes(nextSizes);
            }
        } else {
            const int extent = qMax(
                240, orientation == Qt::Horizontal ? sourcePane->width() : sourcePane->height());
            auto* sub = new QSplitter(orientation, nullptr);
            sub->setObjectName(QStringLiteral("WorkspaceSplitter"));
            sub->setHandleWidth(2);
            sub->setChildrenCollapsible(false);

            parentSplitter->replaceWidget(idx, sub);
            sub->addWidget(sourcePane);
            newPane = createPaneWidget(name, sub);
            sub->addWidget(newPane);
            sub->setSizes({extent / 2, extent / 2});
            if (oldSizes.size() == parentSplitter->count()) {
                parentSplitter->setSizes(oldSizes);
            }
        }
    }

    if (newPane) {
        m_panes.push_back(newPane);
        emit paneCreated(newPane);
        refreshPaneStyles();
    }
    return newPane;
}

void WorkspaceArea::collapseSplitterChain(QSplitter* splitter)
{
    while (splitter && splitter->count() <= 1) {
        if (splitter->count() == 0) {
            QWidget* gp = splitter->parentWidget();
            if (gp == this || splitter == m_rootWidget) {
                m_rootLayout->removeWidget(splitter);
                m_rootWidget = nullptr;
            }
            splitter->setParent(nullptr);
            splitter->deleteLater();
            splitter = (gp == this) ? nullptr : qobject_cast<QSplitter*>(gp);
            continue;
        }
        QWidget* survivor = splitter->widget(0);
        QWidget* gp = splitter->parentWidget();
        if (gp == this || splitter == m_rootWidget) {
            m_rootLayout->removeWidget(splitter);
            survivor->setParent(this);
            m_rootLayout->addWidget(survivor);
            m_rootWidget = survivor;
            splitter->setParent(nullptr);
            splitter->deleteLater();
            break;
        }
        if (auto* parentSplitter = qobject_cast<QSplitter*>(gp)) {
            const int idx = parentSplitter->indexOf(splitter);
            const QList<int> savedSizes = parentSplitter->sizes();
            survivor->setParent(nullptr);
            if (idx >= 0) {
                parentSplitter->replaceWidget(idx, survivor);
                if (savedSizes.size() == parentSplitter->count()) {
                    parentSplitter->setSizes(savedSizes);
                }
            } else {
                survivor->setParent(parentSplitter);
            }
            splitter->setParent(nullptr);
            splitter->deleteLater();
            splitter = parentSplitter;
            continue;
        }
        break;
    }
}

void WorkspaceArea::pruneEmptyPane(QTabWidget* pane)
{
    if (!pane || pane->count() > 0 || m_panes.size() <= 1 || !m_panes.contains(pane)) {
        return;
    }
    auto* parentSplitter = qobject_cast<QSplitter*>(pane->parentWidget());
    const bool wasPrimary = (pane == m_primaryPane);
    const bool wasActive = (pane == m_activePane);

    m_panes.removeAll(pane);
    pane->removeEventFilter(this);
    if (QTabBar* bar = pane->tabBar()) {
        bar->removeEventFilter(this);
    }
    pane->hide();
    pane->setParent(nullptr);
    pane->deleteLater();

    if (parentSplitter) {
        collapseSplitterChain(parentSplitter);
    }

    if (wasPrimary && !m_panes.isEmpty()) {
        m_primaryPane = m_panes.first();
        m_primaryPane->setObjectName(QStringLiteral("CenterTabs"));
    }
    if (wasActive || !m_panes.contains(m_activePane)) {
        m_activePane = m_primaryPane;
        emit activePaneChanged(m_activePane);
    }
    refreshPaneStyles();
}

void WorkspaceArea::resetToSinglePane()
{
    QWidget* oldRoot = m_rootWidget;
    m_rootWidget = nullptr;
    m_primaryPane = nullptr;
    m_activePane = nullptr;
    m_panes.clear();
    m_nextSplitId = 3;

    if (oldRoot) {
        m_rootLayout->removeWidget(oldRoot);
        oldRoot->hide();
        oldRoot->setParent(nullptr);
        oldRoot->deleteLater();
    }

    m_primaryPane = createPaneWidget(QStringLiteral("CenterTabs"), this);
    m_activePane = m_primaryPane;
    m_rootWidget = m_primaryPane;
    m_panes.push_back(m_primaryPane);
    m_rootLayout->addWidget(m_rootWidget);

    emit paneCreated(m_primaryPane);
    emit activePaneChanged(m_activePane);
    refreshPaneStyles();
}

void WorkspaceArea::setTheme(const ThemeColors& colors)
{
    m_colors = colors;
    refreshPaneStyles();
}

void WorkspaceArea::refreshPaneStyles()
{
    const bool showIndicator = (m_panes.size() > 1);
    for (QTabWidget* pane : m_panes) {
        if (!pane) {
            continue;
        }
        if (!showIndicator) {
            pane->setStyleSheet(QString());
        } else if (pane == activePane()) {
            pane->setStyleSheet(
                QStringLiteral("QTabWidget { border-top: 2px solid %1; }").arg(m_colors.accent.name()));
        } else {
            pane->setStyleSheet(QStringLiteral("QTabWidget { border-top: 2px solid transparent; }"));
        }
    }
}

bool WorkspaceArea::eventFilter(QObject* watched, QEvent* event)
{
    if (event && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::FocusIn)) {
        for (QTabWidget* pane : m_panes) {
            if (!pane) {
                continue;
            }
            if (watched == pane || watched == pane->tabBar()) {
                setActivePane(pane);
                break;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

QJsonObject WorkspaceArea::saveLayoutTree(const SerializeTabCallback& serializeTab) const
{
    if (!m_rootWidget || !serializeTab) {
        return {};
    }
    return serializeNode(m_rootWidget, serializeTab);
}

QJsonObject WorkspaceArea::serializeNode(const QWidget* node,
                                         const SerializeTabCallback& serializeTab) const
{
    if (!node) {
        return {};
    }
    if (const auto* splitter = qobject_cast<const QSplitter*>(node)) {
        QJsonObject obj;
        obj.insert(QStringLiteral("type"), QStringLiteral("split"));
        obj.insert(QStringLiteral("direction"),
                   splitter->orientation() == Qt::Vertical ? QStringLiteral("vertical")
                                                           : QStringLiteral("horizontal"));
        QJsonArray childrenArr;
        QJsonArray sizesArr;
        const QList<int> sizes = splitter->sizes();
        for (int i = 0; i < splitter->count(); ++i) {
            const QJsonObject childObj = serializeNode(splitter->widget(i), serializeTab);
            if (!childObj.isEmpty()) {
                childrenArr.append(childObj);
                sizesArr.append(sizes.value(i, 300));
            }
        }
        obj.insert(QStringLiteral("sizes"), sizesArr);
        obj.insert(QStringLiteral("children"), childrenArr);
        return obj;
    }

    if (const auto* tabs = qobject_cast<const QTabWidget*>(node)) {
        QJsonObject obj;
        obj.insert(QStringLiteral("type"), QStringLiteral("tabs"));
        obj.insert(QStringLiteral("objectName"), tabs->objectName());
        obj.insert(QStringLiteral("active"), tabs == activePane());

        QJsonArray tabsArr;
        int adjustedCurrent = 0;
        for (int i = 0; i < tabs->count(); ++i) {
            const QJsonObject tabObj = serializeTab(tabs->widget(i));
            if (tabObj.isEmpty()) {
                continue;
            }
            if (i == tabs->currentIndex()) {
                adjustedCurrent = tabsArr.size();
            }
            tabsArr.append(tabObj);
        }
        obj.insert(QStringLiteral("currentIndex"), adjustedCurrent);
        obj.insert(QStringLiteral("tabs"), tabsArr);
        return obj;
    }
    return {};
}

QWidget* WorkspaceArea::deserializeNode(const QJsonObject& node,
                                        QWidget* parent,
                                        const TabFactory& tabFactory,
                                        const PostAddTabCallback& postAddTab,
                                        QVector<QTabWidget*>& outPanes,
                                        QTabWidget*& activeCandidate,
                                        int& splitSeq)
{
    const QString type = node.value(QStringLiteral("type")).toString();
    if (type == QLatin1String("tabs")) {
        const QString savedName = node.value(QStringLiteral("objectName")).toString().trimmed();
        bool savedInUse = false;
        if (!savedName.isEmpty()) {
            for (const QTabWidget* p : outPanes) {
                if (p && p->objectName() == savedName) {
                    savedInUse = true;
                    break;
                }
            }
        }
        QString name;
        if (!savedName.isEmpty() && !savedInUse) {
            name = savedName;
            if (savedName.startsWith(QLatin1String("SplitTabs_"))) {
                bool okNum = false;
                const int n = savedName.mid(10).toInt(&okNum);
                if (okNum && n >= splitSeq) {
                    splitSeq = n + 1;
                }
            }
        } else if (outPanes.isEmpty()) {
            name = QStringLiteral("CenterTabs");
        } else if (outPanes.size() == 1) {
            name = QStringLiteral("SecondaryTabs");
        } else {
            name = QStringLiteral("SplitTabs_%1").arg(splitSeq++);
        }

        QTabWidget* pane = createPaneWidget(name, parent);
        outPanes.push_back(pane);

        const QJsonArray tabsArr = node.value(QStringLiteral("tabs")).toArray();
        for (const QJsonValue& val : tabsArr) {
            const QJsonObject tabSpec = val.toObject();
            QString title;
            QString tooltip;
            QWidget* page = tabFactory(pane, tabSpec, &title, &tooltip);
            if (!page) {
                continue;
            }
            const int idx = pane->addTab(page, title);
            if (!tooltip.isEmpty()) {
                pane->setTabToolTip(idx, tooltip);
            }
            if (postAddTab) {
                postAddTab(pane, idx);
            }
        }
        if (pane->count() > 0) {
            const int cur = qBound(0, node.value(QStringLiteral("currentIndex")).toInt(0), pane->count() - 1);
            pane->setCurrentIndex(cur);
        }
        if (node.value(QStringLiteral("active")).toBool(false)) {
            activeCandidate = pane;
        }
        return pane;
    }

    if (type == QLatin1String("split")) {
        const Qt::Orientation orientation =
            (node.value(QStringLiteral("direction")).toString() == QLatin1String("vertical"))
            ? Qt::Vertical
            : Qt::Horizontal;
        auto* splitter = new QSplitter(orientation, parent);
        splitter->setObjectName(QStringLiteral("WorkspaceSplitter"));
        splitter->setHandleWidth(2);
        splitter->setChildrenCollapsible(false);

        const QJsonArray childrenArr = node.value(QStringLiteral("children")).toArray();
        const QJsonArray sizesArr = node.value(QStringLiteral("sizes")).toArray();
        QList<int> keptSizes;
        for (int i = 0; i < childrenArr.size(); ++i) {
            QWidget* child = deserializeNode(
                childrenArr.at(i).toObject(), splitter, tabFactory, postAddTab,
                outPanes, activeCandidate, splitSeq);
            if (child) {
                splitter->addWidget(child);
                const int rawSize = (i < sizesArr.size()) ? sizesArr.at(i).toInt(300) : 300;
                keptSizes.push_back(qMax(120, rawSize));
            }
        }
        if (splitter->count() == 0) {
            splitter->setParent(nullptr);
            splitter->deleteLater();
            return nullptr;
        }
        if (splitter->count() == 1) {
            QWidget* only = splitter->widget(0);
            only->setParent(parent);
            splitter->setParent(nullptr);
            splitter->deleteLater();
            return only;
        }
        if (keptSizes.size() == splitter->count()) {
            splitter->setSizes(keptSizes);
        }
        return splitter;
    }
    return nullptr;
}

bool WorkspaceArea::restoreLayoutTree(const QJsonObject& root,
                                      const TabFactory& tabFactory,
                                      const PostAddTabCallback& postAddTab)
{
    if (root.isEmpty() || !tabFactory) {
        return false;
    }
    QVector<QTabWidget*> newPanes;
    QTabWidget* activeCandidate = nullptr;
    int splitSeq = 3;

    QWidget* built = deserializeNode(
        root, this, tabFactory, postAddTab, newPanes, activeCandidate, splitSeq);
    if (!built || newPanes.isEmpty()) {
        if (built) {
            built->setParent(nullptr);
            built->deleteLater();
        }
        return false;
    }

    int totalTabs = 0;
    for (QTabWidget* pane : newPanes) {
        if (pane) {
            totalTabs += pane->count();
        }
    }
    if (totalTabs == 0) {
        built->setParent(nullptr);
        built->deleteLater();
        return false;
    }

    QWidget* oldRoot = m_rootWidget;
    m_rootWidget = built;
    m_panes = newPanes;
    m_primaryPane = m_panes.first();
    m_primaryPane->setObjectName(QStringLiteral("CenterTabs"));
    m_nextSplitId = qMax(3, splitSeq);
    m_activePane = (activeCandidate && m_panes.contains(activeCandidate)) ? activeCandidate
                                                                        : m_primaryPane;

    if (oldRoot) {
        m_rootLayout->removeWidget(oldRoot);
        oldRoot->hide();
        oldRoot->setParent(nullptr);
        oldRoot->deleteLater();
    }
    m_rootLayout->addWidget(m_rootWidget);

    // Prune any restored leaf pane whose tabs failed to resolve (e.g. deleted files).
    const QVector<QTabWidget*> snapshot = m_panes;
    for (QTabWidget* pane : snapshot) {
        if (pane && pane->count() == 0 && m_panes.size() > 1) {
            pruneEmptyPane(pane);
        }
    }

    for (QTabWidget* pane : m_panes) {
        if (pane) {
            emit paneCreated(pane);
        }
    }

    if (!m_panes.contains(m_activePane) && !m_panes.isEmpty()) {
        m_activePane = m_panes.first();
    }
    refreshPaneStyles();
    emit activePaneChanged(activePane());
    return true;
}

} // namespace miniobsidian
