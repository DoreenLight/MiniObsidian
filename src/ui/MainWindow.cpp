#include "ui/MainWindow.h"

#include "ui/GraphView.h"
#include "ui/Icons.h"
#include "ui/NoteTab.h"

#include <QAction>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMenu>
#include <QMessageBox>
#include <QPair>
#include <QSize>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabBar>
#include <QTabWidget>
#include <QTextCursor>
#include <QTextEdit>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>
#include <QWidget>
#include <algorithm>

namespace miniobsidian {

namespace {

// Two-line sidebar entry (title + muted snippet / count) with no instructional text.
QWidget* makeListEntry(const QString& primary, const QString& secondary, QWidget* parent)
{
    auto* widget = new QWidget(parent);
    widget->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    widget->setStyleSheet(QStringLiteral("background: transparent;"));

    auto* layout = new QVBoxLayout(widget);
    layout->setContentsMargins(6, 3, 6, 3);
    layout->setSpacing(1);

    auto* title = new QLabel(primary, widget);
    title->setStyleSheet(QStringLiteral("color: #c9c9cd; font-size: 13px;"));
    layout->addWidget(title);

    if (!secondary.isEmpty()) {
        auto* snippet = new QLabel(secondary, widget);
        snippet->setStyleSheet(QStringLiteral("color: #76767c; font-size: 11px;"));
        layout->addWidget(snippet);
    }
    return widget;
}

QWidget* makeTagEntry(const QString& tagName, int noteCount, QWidget* parent)
{
    auto* widget = new QWidget(parent);
    widget->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    widget->setStyleSheet(QStringLiteral("background: transparent;"));

    auto* layout = new QHBoxLayout(widget);
    layout->setContentsMargins(6, 2, 6, 2);
    layout->setSpacing(8);

    auto* name = new QLabel(QLatin1Char('#') + tagName, widget);
    name->setStyleSheet(QStringLiteral("color: #c9c9cd; font-size: 13px;"));
    auto* count = new QLabel(QString::number(noteCount), widget);
    count->setStyleSheet(QStringLiteral("color: #6b6b71; font-size: 11px;"));

    layout->addWidget(name);
    layout->addStretch();
    layout->addWidget(count);
    return widget;
}

QString noteTitleFromPath(const QString& relPath)
{
    return QFileInfo(relPath).completeBaseName();
}

} // namespace

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
{
    setupUi();
    applyObsidianDarkTheme();
}

void MainWindow::setupUi()
{
    setWindowTitle(QStringLiteral("MiniObsidian"));
    resize(1360, 840);

    auto* root = new QWidget(this);
    auto* rootLayout = new QHBoxLayout(root);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    rootLayout->addWidget(createRibbon());

    m_leftSidebar = createLeftSidebar();
    m_centerTabs = qobject_cast<QTabWidget*>(createCenterTabs());
    m_rightPanel = createRightPanel();

    m_mainSplitter = new QSplitter(Qt::Horizontal, root);
    m_mainSplitter->setHandleWidth(1);
    m_mainSplitter->setChildrenCollapsible(false);
    m_mainSplitter->addWidget(m_leftSidebar);
    m_mainSplitter->addWidget(m_centerTabs);
    m_mainSplitter->addWidget(m_rightPanel);
    m_mainSplitter->setStretchFactor(0, 0);
    m_mainSplitter->setStretchFactor(1, 1);
    m_mainSplitter->setStretchFactor(2, 0);
    m_mainSplitter->setSizes({236, 880, 256});

    rootLayout->addWidget(m_mainSplitter, 1);
    setCentralWidget(root);

    showLeftPanel(0);
}

QWidget* MainWindow::createRibbon()
{
    auto* ribbon = new QWidget(this);
    ribbon->setObjectName(QStringLiteral("RibbonBar"));
    ribbon->setFixedWidth(44);

    auto* layout = new QVBoxLayout(ribbon);
    layout->setContentsMargins(5, 10, 5, 12);
    layout->setSpacing(4);

    const QVector<QPair<UiIcon, QString>> panelButtons = {
        {UiIcon::Files, QStringLiteral("文件")},
        {UiIcon::Search, QStringLiteral("搜索")},
        {UiIcon::Tag, QStringLiteral("标签")},
    };

    for (int i = 0; i < panelButtons.size(); ++i) {
        auto* button = new QToolButton(ribbon);
        button->setObjectName(QStringLiteral("RibbonButton"));
        button->setIcon(makeIcon(panelButtons[i].first));
        button->setIconSize(QSize(19, 19));
        button->setToolTip(panelButtons[i].second);
        button->setFixedSize(34, 34);
        button->setCheckable(true);
        connect(button, &QToolButton::clicked, this, [this, i](bool checked) {
            if (checked) {
                showLeftPanel(i);
            } else {
                m_leftSidebar->hide();
            }
        });
        m_panelButtons.append(button);
        layout->addWidget(button);
    }

    auto* graphButton = new QToolButton(ribbon);
    graphButton->setObjectName(QStringLiteral("RibbonButton"));
    graphButton->setIcon(makeIcon(UiIcon::Graph));
    graphButton->setIconSize(QSize(19, 19));
    graphButton->setToolTip(QStringLiteral("图谱"));
    graphButton->setFixedSize(34, 34);
    connect(graphButton, &QToolButton::clicked, this, &MainWindow::showGraphTab);
    layout->addSpacing(4);
    layout->addWidget(graphButton);

    layout->addStretch();

    auto* aiButton = new QToolButton(ribbon);
    aiButton->setObjectName(QStringLiteral("RibbonButton"));
    aiButton->setIcon(makeIcon(UiIcon::Sparkle));
    aiButton->setIconSize(QSize(19, 19));
    aiButton->setToolTip(QStringLiteral("Claudian"));
    aiButton->setFixedSize(34, 34);
    aiButton->setCheckable(true);
    aiButton->setChecked(true);
    connect(aiButton, &QToolButton::toggled, this, [this](bool visible) {
        m_rightPanel->setVisible(visible);
    });
    layout->addWidget(aiButton);

    return ribbon;
}

QWidget* MainWindow::createLeftSidebar()
{
    auto* panel = new QWidget(this);
    panel->setObjectName(QStringLiteral("SidePanel"));
    panel->setMinimumWidth(180);

    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(10, 12, 8, 8);
    layout->setSpacing(8);

    auto* header = new QHBoxLayout();
    header->setSpacing(4);
    m_vaultLabel = new QLabel(QStringLiteral("未打开知识库"), panel);
    m_vaultLabel->setObjectName(QStringLiteral("VaultTitle"));
    auto* openButton = new QToolButton(panel);
    openButton->setObjectName(QStringLiteral("IconButton"));
    openButton->setIcon(makeIcon(UiIcon::Folder));
    openButton->setIconSize(QSize(16, 16));
    openButton->setToolTip(QStringLiteral("打开知识库"));
    openButton->setFixedSize(24, 24);
    header->addWidget(m_vaultLabel, 1);
    header->addWidget(openButton);
    layout->addLayout(header);

    m_leftSidebarStack = new QStackedWidget(panel);
    m_leftSidebarStack->addWidget(createFileTreePage());
    m_leftSidebarStack->addWidget(createSearchPage());
    m_leftSidebarStack->addWidget(createTagsPage());
    layout->addWidget(m_leftSidebarStack, 1);

    connect(openButton, &QToolButton::clicked, this, &MainWindow::chooseVaultDirectory);
    return panel;
}

QWidget* MainWindow::createFileTreePage()
{
    auto* page = new QWidget(m_leftSidebarStack);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto* actions = new QHBoxLayout();
    actions->setContentsMargins(4, 0, 2, 4);
    actions->setSpacing(2);
    actions->addStretch();

    auto* newNoteButton = new QToolButton(page);
    newNoteButton->setObjectName(QStringLiteral("IconButton"));
    newNoteButton->setIcon(makeIcon(UiIcon::Plus));
    newNoteButton->setIconSize(QSize(15, 15));
    newNoteButton->setToolTip(QStringLiteral("新建笔记"));
    newNoteButton->setFixedSize(22, 22);
    connect(newNoteButton, &QToolButton::clicked, this, [this]() {
        createNoteInFolder(QString());
    });

    auto* deleteButton = new QToolButton(page);
    deleteButton->setObjectName(QStringLiteral("IconButton"));
    deleteButton->setIcon(makeIcon(UiIcon::Trash));
    deleteButton->setIconSize(QSize(15, 15));
    deleteButton->setToolTip(QStringLiteral("删除笔记"));
    deleteButton->setFixedSize(22, 22);
    connect(deleteButton, &QToolButton::clicked, this, [this]() {
        const QTreeWidgetItem* item = m_fileTree->currentItem();
        deleteNoteAt(item ? item->data(0, Qt::UserRole).toString() : QString());
    });

    actions->addWidget(newNoteButton);
    actions->addWidget(deleteButton);
    layout->addLayout(actions);

    m_fileTree = new QTreeWidget(page);
    m_fileTree->setHeaderHidden(true);
    m_fileTree->setFrameShape(QFrame::NoFrame);
    m_fileTree->setIndentation(12);
    m_fileTree->setIconSize(QSize(15, 15));
    m_fileTree->setContextMenuPolicy(Qt::CustomContextMenu);

    connect(m_fileTree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int) {
        const QString relPath = item->data(0, Qt::UserRole).toString();
        if (!relPath.isEmpty()) {
            emit noteSelected(relPath);
        }
    });
    connect(m_fileTree, &QTreeWidget::customContextMenuRequested,
            this, &MainWindow::showTreeContextMenu);

    layout->addWidget(m_fileTree);
    return page;
}

QWidget* MainWindow::createSearchPage()
{
    auto* page = new QWidget(m_leftSidebarStack);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);

    m_searchEdit = new QLineEdit(page);
    m_searchEdit->setObjectName(QStringLiteral("SearchInput"));
    m_searchEdit->setPlaceholderText(QStringLiteral("搜索"));
    m_searchEdit->setClearButtonEnabled(true);
    connect(m_searchEdit, &QLineEdit::textChanged, this, [this](const QString& text) {
        emit searchRequested(text, QString());
    });

    m_searchList = new QListWidget(page);
    m_searchList->setWordWrap(true);
    m_searchList->setUniformItemSizes(false);
    connect(m_searchList, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        const QString relPath = item->data(Qt::UserRole).toString();
        if (!relPath.isEmpty()) {
            emit noteSelected(relPath);
        }
    });

    layout->addWidget(m_searchEdit);
    layout->addWidget(m_searchList, 1);
    return page;
}

QWidget* MainWindow::createTagsPage()
{
    auto* page = new QWidget(m_leftSidebarStack);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_tagList = new QListWidget(page);
    connect(m_tagList, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        emit searchRequested(QString(), item->data(Qt::UserRole).toString());
    });

    layout->addWidget(m_tagList);
    return page;
}

QWidget* MainWindow::createCenterTabs()
{
    m_centerTabs = new QTabWidget(this);
    m_centerTabs->setObjectName(QStringLiteral("CenterTabs"));
    m_centerTabs->setDocumentMode(true);
    m_centerTabs->setTabsClosable(true);
    m_centerTabs->setMovable(true);
    m_centerTabs->tabBar()->setExpanding(false);
    m_centerTabs->tabBar()->setDrawBase(false);

    connect(m_centerTabs, &QTabWidget::tabCloseRequested, this, &MainWindow::closeTab);

    createWelcomeTab();
    return m_centerTabs;
}

QWidget* MainWindow::createWelcomeTab()
{
    auto* page = new QWidget(m_centerTabs);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);

    auto* hint = new QLabel(QStringLiteral("无打开的笔记"), page);
    hint->setObjectName(QStringLiteral("EmptyHint"));
    hint->setAlignment(Qt::AlignCenter);
    layout->addWidget(hint, 1, Qt::AlignCenter);

    m_welcomePage = page;
    const int index = m_centerTabs->addTab(page, QStringLiteral("新标签页"));
    attachTabCloseButton(index);
    m_centerTabs->setCurrentIndex(index);
    return page;
}

QWidget* MainWindow::createRightPanel()
{
    auto* panel = new QWidget(this);
    panel->setObjectName(QStringLiteral("RightPanel"));
    panel->setMinimumWidth(200);

    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(12, 12, 10, 10);
    layout->setSpacing(6);

    auto* outgoingLabel = new QLabel(QStringLiteral("出链"), panel);
    outgoingLabel->setObjectName(QStringLiteral("SectionLabel"));
    m_outgoingList = new QListWidget(panel);
    m_outgoingList->setFrameShape(QFrame::NoFrame);
    connect(m_outgoingList, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        const QString targetPath = item->data(Qt::UserRole).toString();
        if (targetPath.isEmpty()) {
            emit wikilinkClicked(item->data(Qt::UserRole + 1).toString());
        } else {
            emit noteSelected(targetPath);
        }
    });

    auto* backlinkLabel = new QLabel(QStringLiteral("反向链接"), panel);
    backlinkLabel->setObjectName(QStringLiteral("SectionLabel"));
    m_backlinkList = new QListWidget(panel);
    m_backlinkList->setFrameShape(QFrame::NoFrame);
    connect(m_backlinkList, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        emit noteSelected(item->data(Qt::UserRole).toString());
    });

    layout->addWidget(outgoingLabel);
    layout->addWidget(m_outgoingList, 2);
    layout->addWidget(backlinkLabel);
    layout->addWidget(m_backlinkList, 3);

    auto* aiPanel = new QWidget(panel);
    aiPanel->setObjectName(QStringLiteral("AiPanel"));
    auto* aiLayout = new QVBoxLayout(aiPanel);
    aiLayout->setContentsMargins(0, 8, 0, 0);
    aiLayout->setSpacing(4);

    auto* aiHeader = new QHBoxLayout();
    aiHeader->setSpacing(6);
    auto* aiTitle = new QLabel(QStringLiteral("Claudian"), aiPanel);
    aiTitle->setObjectName(QStringLiteral("SectionLabel"));
    m_aiStatusLabel = new QLabel(QStringLiteral("空闲"), aiPanel);
    m_aiStatusLabel->setObjectName(QStringLiteral("AiStatus"));
    m_aiStatusLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    aiHeader->addWidget(aiTitle);
    aiHeader->addStretch();
    aiHeader->addWidget(m_aiStatusLabel);
    aiLayout->addLayout(aiHeader);

    m_aiTranscript = new QTextEdit(aiPanel);
    m_aiTranscript->setObjectName(QStringLiteral("AiTranscript"));
    m_aiTranscript->setReadOnly(true);
    m_aiTranscript->setFrameShape(QFrame::NoFrame);
    m_aiTranscript->setPlaceholderText(QStringLiteral("与 Claudian 对话…"));
    aiLayout->addWidget(m_aiTranscript, 1);

    layout->addWidget(aiPanel, 2);
    return panel;
}

void MainWindow::applyObsidianDarkTheme()
{
    setStyleSheet(QStringLiteral(R"(
        QMainWindow, QWidget {
            background-color: #1e1e1e;
            color: #d6d6d8;
            font-family: "Microsoft YaHei UI", "Segoe UI", sans-serif;
            font-size: 13px;
        }
        #RibbonBar {
            background-color: #171717;
            border-right: 1px solid #262626;
        }
        #RibbonButton, #IconButton {
            background-color: transparent;
            border: none;
            border-radius: 6px;
            color: #8a8a8f;
        }
        #RibbonButton:hover, #IconButton:hover {
            background-color: #242424;
            color: #d6d6d8;
        }
        #RibbonButton:checked {
            background-color: #232326;
        }
        #SidePanel {
            background-color: #1a1a1a;
            border-right: 1px solid #262626;
        }
        #RightPanel {
            background-color: #1a1a1a;
            border-left: 1px solid #262626;
        }
        #VaultTitle {
            color: #cfcfd2;
            font-size: 12px;
            font-weight: 600;
        }
        QLabel {
            background: transparent;
        }
        #SectionLabel {
            color: #77777d;
            font-size: 11px;
            letter-spacing: 1px;
        }
        #EmptyHint {
            color: #57575d;
            font-size: 13px;
        }
        QTreeWidget, QListWidget {
            background-color: transparent;
            border: none;
            outline: 0;
        }
        QTreeWidget::item, QListWidget::item {
            padding: 3px 4px;
            border-radius: 4px;
            color: #c6c6ca;
        }
        QTreeWidget::item:hover, QListWidget::item:hover {
            background-color: #232326;
        }
        QTreeWidget::item:selected, QListWidget::item:selected {
            background-color: #2c2c34;
            color: #f2f2f4;
        }
        QLineEdit#SearchInput {
            background-color: #202020;
            border: 1px solid #2c2c2c;
            border-radius: 4px;
            padding: 4px 8px;
            color: #d6d6d8;
            selection-background-color: #38324d;
        }
        QLineEdit#SearchInput:focus {
            border-color: #3d3d46;
        }
        QTabWidget::pane {
            border: none;
        }
        QTabBar::tab {
            background-color: transparent;
            color: #86868c;
            padding: 6px 12px;
            border: none;
            border-bottom: 1px solid transparent;
        }
        QTabBar::tab:hover {
            color: #c5c5c9;
        }
        QTabBar::tab:selected {
            color: #e6e6e9;
            border-bottom: 1px solid #6b5f9e;
        }
        QPlainTextEdit#NoteEditor {
            background-color: #1e1e1e;
            border: none;
            color: #d9d9dc;
            font-size: 14px;
            padding: 18px 26px;
            selection-background-color: #38324d;
        }
        QTextBrowser#NotePreview, QTextEdit#AiTranscript {
            background-color: #1e1e1e;
            border: none;
            color: #d2d2d5;
            selection-background-color: #38324d;
        }
        QToolButton#ModeToggle, QToolButton#SplitToggle {
            background-color: transparent;
            border: none;
            border-radius: 4px;
            color: #8f8f95;
        }
        QToolButton#ModeToggle:hover, QToolButton#SplitToggle:hover {
            background-color: #2a2a2e;
        }
        QToolButton#TabClose {
            background-color: transparent;
            border: none;
            border-radius: 4px;
        }
        QToolButton#TabClose:hover {
            background-color: #33333a;
        }
        QToolButton#SplitToggle:checked {
            background-color: #2a2a2e;
        }
        #EditorToolbar {
            background-color: #1e1e1e;
        }
        #ExternalBanner {
            background-color: #2a2620;
            border-bottom: 1px solid #3a3327;
        }
        #ExternalBanner QLabel {
            color: #cfc4ad;
            font-size: 12px;
        }
        #ExternalBanner QToolButton {
            background-color: transparent;
            border: none;
            border-radius: 4px;
            color: #c3b48d;
            font-size: 12px;
            padding: 2px 8px;
        }
        #ExternalBanner QToolButton:hover {
            background-color: #3a3327;
            color: #ffffff;
        }
        #AiStatus {
            color: #6b6b71;
            font-size: 11px;
        }
        QSplitter::handle {
            background-color: #262626;
        }
        QPushButton {
            background-color: #2a2a2e;
            color: #d6d6d8;
            border: 1px solid #33333a;
            border-radius: 4px;
            padding: 3px 10px;
        }
        QPushButton:hover {
            background-color: #33333a;
        }
        QMenu {
            background-color: #1f1f22;
            border: 1px solid #2e2e33;
            padding: 4px;
        }
        QMenu::item {
            padding: 5px 18px;
            color: #c9c9cd;
        }
        QMenu::item:selected {
            background-color: #2e2e38;
        }
        QMenu::separator {
            height: 1px;
            background-color: #2e2e33;
            margin: 4px 8px;
        }
        QScrollBar:vertical {
            background: transparent;
            width: 10px;
            margin: 0;
        }
        QScrollBar::handle:vertical {
            background: #33333a;
            min-height: 24px;
            border-radius: 4px;
        }
        QScrollBar::handle:vertical:hover {
            background: #45454f;
        }
        QScrollBar:horizontal {
            background: transparent;
            height: 10px;
            margin: 0;
        }
        QScrollBar::handle:horizontal {
            background: #33333a;
            min-width: 24px;
            border-radius: 4px;
        }
        QScrollBar::add-line, QScrollBar::sub-line {
            width: 0;
            height: 0;
        }
        QScrollBar::add-page, QScrollBar::sub-page {
            background: transparent;
        }
    )"));
}

void MainWindow::showLeftPanel(int page)
{
    m_leftSidebar->show();
    m_leftSidebarStack->setCurrentIndex(page);
    for (int i = 0; i < m_panelButtons.size(); ++i) {
        m_panelButtons[i]->setChecked(i == page);
    }
}

void MainWindow::showGraphTab()
{
    createGraphTab();
    m_centerTabs->setCurrentWidget(m_graphPage);
}

void MainWindow::createGraphTab()
{
    if (m_graphPage) {
        return;
    }

    auto* page = new QWidget(m_centerTabs);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_graphView = new GraphView(page);
    layout->addWidget(m_graphView);

    connect(m_graphView, &GraphView::noteSelected, this, &MainWindow::noteSelected);
    connect(m_graphView, &GraphView::wikilinkClicked, this, &MainWindow::wikilinkClicked);

    m_graphPage = page;
    const int index = m_centerTabs->addTab(page, QStringLiteral("图谱"));
    m_centerTabs->setTabToolTip(index, QStringLiteral("全局图谱"));
    attachTabCloseButton(index);

    if (!m_graphData.nodes.isEmpty()) {
        m_graphView->setGraphData(m_graphData);
    }
}

void MainWindow::attachTabCloseButton(int index)
{
    QWidget* page = m_centerTabs->widget(index);
    if (!page) {
        return;
    }

    auto* button = new QToolButton(m_centerTabs->tabBar());
    button->setObjectName(QStringLiteral("TabClose"));
    button->setIcon(makeIcon(UiIcon::Close));
    button->setIconSize(QSize(11, 11));
    button->setFixedSize(16, 16);
    connect(button, &QToolButton::clicked, this, [this, page]() {
        const int current = m_centerTabs->indexOf(page);
        if (current >= 0) {
            closeTab(current);
        }
    });
    m_centerTabs->tabBar()->setTabButton(index, QTabBar::RightSide, button);
}

void MainWindow::chooseVaultDirectory()
{
    const QString dir = QFileDialog::getExistingDirectory(
        this, QStringLiteral("选择知识库目录"), m_vaultRoot);
    if (!dir.isEmpty()) {
        emit openVaultRequested(dir);
    }
}

void MainWindow::showTreeContextMenu(const QPoint& pos)
{
    QTreeWidgetItem* item = m_fileTree->itemAt(pos);
    QString relPath;
    QString folder;
    if (item) {
        relPath = item->data(0, Qt::UserRole).toString();
        QStringList parts;
        for (QTreeWidgetItem* parent = relPath.isEmpty() ? item : item->parent(); parent;
             parent = parent->parent()) {
            parts.prepend(parent->text(0));
        }
        folder = parts.join(QLatin1Char('/'));
    }

    QMenu menu(this);
    QAction* newNoteAction = menu.addAction(QStringLiteral("新建笔记"));
    QAction* deleteAction = relPath.isEmpty() ? nullptr : menu.addAction(QStringLiteral("删除"));
    menu.addSeparator();
    QAction* openDirAction = menu.addAction(QStringLiteral("打开知识库目录…"));

    QAction* chosen = menu.exec(m_fileTree->viewport()->mapToGlobal(pos));
    if (!chosen) {
        return;
    }

    if (chosen == newNoteAction) {
        createNoteInFolder(folder);
    } else if (deleteAction && chosen == deleteAction) {
        deleteNoteAt(relPath);
    } else if (chosen == openDirAction) {
        chooseVaultDirectory();
    }
}

void MainWindow::createNoteInFolder(const QString& folder)
{
    bool confirmed = false;
    const QString title = QInputDialog::getText(this, QStringLiteral("新建笔记"),
                                                 QStringLiteral("标题"), QLineEdit::Normal,
                                                 QString(), &confirmed);
    if (!confirmed || title.trimmed().isEmpty()) {
        return;
    }

    QString fileName = title.trimmed();
    if (!fileName.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive)) {
        fileName += QStringLiteral(".md");
    }
    const QString targetPath =
        folder.isEmpty() ? fileName : folder + QLatin1Char('/') + fileName;
    emit createNoteRequested(targetPath, QString());
}

void MainWindow::deleteNoteAt(const QString& relPath)
{
    if (relPath.isEmpty()) {
        return;
    }

    const auto answer = QMessageBox::question(
        this, QStringLiteral("删除"),
        QStringLiteral("确定删除「%1」？").arg(noteTitleFromPath(relPath)));
    if (answer == QMessageBox::Yes) {
        emit deleteNoteRequested(relPath);
    }
}

void MainWindow::closeTab(int index)
{
    QWidget* page = m_centerTabs->widget(index);
    if (page == m_graphPage) {
        m_graphPage = nullptr;
        m_graphView = nullptr;
    } else if (page == m_welcomePage) {
        m_welcomePage = nullptr;
    }
    m_centerTabs->removeTab(index);
    if (page) {
        page->deleteLater();
    }
    if (m_centerTabs->count() == 0) {
        createWelcomeTab();
    }
}

NoteTab* MainWindow::noteTabAt(const QString& relPath) const
{
    for (int i = 0; i < m_centerTabs->count(); ++i) {
        auto* tab = qobject_cast<NoteTab*>(m_centerTabs->widget(i));
        if (tab && tab->relPath() == relPath) {
            return tab;
        }
    }
    return nullptr;
}

void MainWindow::setVaultPath(const QString& vaultRootPath)
{
    m_vaultRoot = vaultRootPath;
    if (vaultRootPath.isEmpty()) {
        m_vaultLabel->setText(QStringLiteral("未打开知识库"));
        m_vaultLabel->setToolTip(QString());
        setWindowTitle(QStringLiteral("MiniObsidian"));
        return;
    }

    const QString name = QDir(vaultRootPath).dirName();
    m_vaultLabel->setText(name.isEmpty() ? QStringLiteral("知识库") : name);
    m_vaultLabel->setToolTip(vaultRootPath);
    setWindowTitle(QStringLiteral("%1 — MiniObsidian").arg(name));
}

void MainWindow::setNoteTree(const QVector<NoteMeta>& notes,
                             const QHash<QString, int>& folderCounts)
{
    Q_UNUSED(folderCounts);

    m_fileTree->clear();

    QVector<NoteMeta> sorted = notes;
    std::sort(sorted.begin(), sorted.end(), [](const NoteMeta& left, const NoteMeta& right) {
        return QString::localeAwareCompare(left.relPath, right.relPath) < 0;
    });

    QHash<QString, QTreeWidgetItem*> folders;
    for (const NoteMeta& note : sorted) {
        QTreeWidgetItem* parent = nullptr;
        if (!note.folderPath.isEmpty()) {
            QString accumulated;
            const QStringList parts = note.folderPath.split(QLatin1Char('/'), Qt::SkipEmptyParts);
            for (const QString& part : parts) {
                accumulated = accumulated.isEmpty() ? part
                                                    : accumulated + QLatin1Char('/') + part;
                auto found = folders.constFind(accumulated);
                if (found == folders.constEnd()) {
                    auto* folderItem =
                        parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(m_fileTree);
                    folderItem->setText(0, part);
                    folderItem->setIcon(0, makeIcon(UiIcon::Folder));
                    folderItem->setExpanded(true);
                    folderItem->setData(0, Qt::UserRole, QString());
                    folders.insert(accumulated, folderItem);
                    found = folders.constFind(accumulated);
                }
                parent = found.value();
            }
        }

        auto* item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(m_fileTree);
        item->setText(0, note.title.isEmpty() ? noteTitleFromPath(note.relPath) : note.title);
        item->setData(0, Qt::UserRole, note.relPath);
        item->setToolTip(0, note.relPath);
    }

    m_fileTree->expandAll();
}

void MainWindow::openNoteTab(const NoteDocument& doc, const QString& previewMarkdown)
{
    if (doc.meta.relPath.isEmpty()) {
        return;
    }

    if (NoteTab* existing = noteTabAt(doc.meta.relPath)) {
        existing->updateContent(doc, previewMarkdown);
        m_centerTabs->setCurrentWidget(existing);
        return;
    }

    if (m_welcomePage && m_centerTabs->count() == 1) {
        const int index = m_centerTabs->indexOf(m_welcomePage);
        m_centerTabs->removeTab(index);
        m_welcomePage->deleteLater();
        m_welcomePage = nullptr;
    }

    auto* tab = new NoteTab(doc, previewMarkdown, m_centerTabs);
    connect(tab, &NoteTab::saveRequested, this, &MainWindow::noteSaveRequested);
    connect(tab, &NoteTab::wikilinkClicked, this, &MainWindow::wikilinkClicked);
    connect(tab, &NoteTab::reloadRequested, this, &MainWindow::reloadExternalRequested);

    const int index = m_centerTabs->addTab(tab, tab->title());
    m_centerTabs->setTabToolTip(index, doc.meta.relPath);
    attachTabCloseButton(index);
    m_centerTabs->setCurrentIndex(index);
}

void MainWindow::setBacklinks(const QString& relPath,
                              const QVector<NoteLink>& outgoing,
                              const QVector<NoteLink>& incoming)
{
    Q_UNUSED(relPath);

    m_outgoingList->clear();
    for (const NoteLink& link : outgoing) {
        auto* item = new QListWidgetItem(m_outgoingList);
        QString label = link.targetTitle;
        if (!link.alias.isEmpty()) {
            label = QStringLiteral("%1  (%2)").arg(label, link.alias);
        }
        item->setText(label);
        item->setData(Qt::UserRole, link.resolved ? link.targetPath : QString());
        item->setData(Qt::UserRole + 1, link.targetTitle);
        item->setToolTip(link.resolved ? link.targetPath : QStringLiteral("待创建"));
        if (!link.resolved) {
            item->setForeground(QColor(0x6d, 0x6d, 0x73));
        }
    }

    m_backlinkList->clear();
    for (const NoteLink& link : incoming) {
        auto* item = new QListWidgetItem(m_backlinkList);
        item->setText(noteTitleFromPath(link.sourcePath));
        item->setData(Qt::UserRole, link.sourcePath);
        item->setToolTip(link.sourcePath);
    }
}

void MainWindow::setGraphData(const GraphData& graphData)
{
    m_graphData = graphData;
    if (m_graphView) {
        m_graphView->setGraphData(graphData);
    }
}

void MainWindow::setSearchHits(const QVector<SearchHit>& hits)
{
    m_searchList->clear();
    for (const SearchHit& hit : hits) {
        QString snippet = hit.snippet.simplified();
        if (snippet.size() > 38) {
            snippet = snippet.left(38) + QStringLiteral("…");
        }

        auto* item = new QListWidgetItem(m_searchList);
        item->setData(Qt::UserRole, hit.relPath);
        item->setToolTip(hit.relPath);
        item->setSizeHint(QSize(0, 44));
        m_searchList->setItemWidget(item, makeListEntry(hit.title, snippet, m_searchList));
    }
}

void MainWindow::setTagStats(const QVector<TagStat>& tags)
{
    m_tagList->clear();
    for (const TagStat& tag : tags) {
        auto* item = new QListWidgetItem(m_tagList);
        item->setData(Qt::UserRole, tag.tagName);
        item->setSizeHint(QSize(0, 26));
        m_tagList->setItemWidget(item, makeTagEntry(tag.tagName, tag.noteCount, m_tagList));
    }
}

void MainWindow::showExternalChangedBanner(const QString& relPath)
{
    if (NoteTab* tab = noteTabAt(relPath)) {
        tab->showExternalBanner();
    }
}

void MainWindow::hideExternalChangedBanner(const QString& relPath)
{
    if (NoteTab* tab = noteTabAt(relPath)) {
        tab->hideExternalBanner();
    }
}

void MainWindow::appendAiChunk(const QString& delta)
{
    if (!m_aiTranscript) {
        return;
    }
    m_aiTranscript->moveCursor(QTextCursor::End);
    m_aiTranscript->insertPlainText(delta);
}

void MainWindow::setAiStatus(const QString& status)
{
    m_aiStatusLabel->setText(status);
}

} // namespace miniobsidian
