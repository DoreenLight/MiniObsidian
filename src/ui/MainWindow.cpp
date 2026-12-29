#include "ui/MainWindow.h"

#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTextBrowser>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWidget>

namespace miniobsidian {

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

    // 1. Left Ribbon (icon-style navigation bar, no verbose instructional text)
    auto* ribbon = new QWidget(root);
    ribbon->setObjectName(QStringLiteral("RibbonBar"));
    ribbon->setFixedWidth(44);
    auto* ribbonLayout = new QVBoxLayout(ribbon);
    ribbonLayout->setContentsMargins(4, 10, 4, 10);
    ribbonLayout->setSpacing(8);

    auto* filesBtn = new QToolButton(ribbon);
    filesBtn->setText(QStringLiteral("F"));
    filesBtn->setToolTip(QStringLiteral("文件"));
    filesBtn->setFixedSize(34, 34);

    auto* searchBtn = new QToolButton(ribbon);
    searchBtn->setText(QStringLiteral("S"));
    searchBtn->setToolTip(QStringLiteral("搜索"));
    searchBtn->setFixedSize(34, 34);

    auto* graphBtn = new QToolButton(ribbon);
    graphBtn->setText(QStringLiteral("G"));
    graphBtn->setToolTip(QStringLiteral("图谱"));
    graphBtn->setFixedSize(34, 34);

    auto* aiBtn = new QToolButton(ribbon);
    aiBtn->setText(QStringLiteral("AI"));
    aiBtn->setToolTip(QStringLiteral("Claudian"));
    aiBtn->setFixedSize(34, 34);

    ribbonLayout->addWidget(filesBtn);
    ribbonLayout->addWidget(searchBtn);
    ribbonLayout->addWidget(graphBtn);
    ribbonLayout->addStretch();
    ribbonLayout->addWidget(aiBtn);

    // 2. Main 3-pane splitter (Left Sidebar | Center Workspace | Right Panel)
    m_mainSplitter = new QSplitter(Qt::Horizontal, root);
    m_mainSplitter->setHandleWidth(1);

    // Left Sidebar
    auto* leftContainer = new QWidget(m_mainSplitter);
    auto* leftLayout = new QVBoxLayout(leftContainer);
    leftLayout->setContentsMargins(8, 8, 8, 8);
    leftLayout->setSpacing(6);

    auto* vaultRow = new QHBoxLayout();
    m_vaultLabel = new QLabel(QStringLiteral("未打开知识库"), leftContainer);
    m_vaultLabel->setObjectName(QStringLiteral("VaultTitle"));
    m_openVaultBtn = new QPushButton(QStringLiteral("打开"), leftContainer);
    m_openVaultBtn->setFixedHeight(26);
    vaultRow->addWidget(m_vaultLabel, 1);
    vaultRow->addWidget(m_openVaultBtn);
    leftLayout->addLayout(vaultRow);

    m_leftSidebarStack = new QStackedWidget(leftContainer);
    m_fileTree = new QTreeWidget(m_leftSidebarStack);
    m_fileTree->setHeaderHidden(true);
    m_leftSidebarStack->addWidget(m_fileTree);
    leftLayout->addWidget(m_leftSidebarStack, 1);

    // Center Workspace
    m_centerTabs = new QTabWidget(m_mainSplitter);
    m_centerTabs->setTabsClosable(true);
    m_centerTabs->setMovable(true);

    auto* welcomePane = new QWidget(m_centerTabs);
    auto* welcomeLayout = new QVBoxLayout(welcomePane);
    welcomeLayout->setContentsMargins(24, 24, 24, 24);
    m_editorPlaceholder = new QPlainTextEdit(welcomePane);
    m_editorPlaceholder->setPlaceholderText(QStringLiteral("选择或新建一篇 Markdown 笔记开始记录，使用 [[标题]] 建立双链…"));
    m_previewPlaceholder = new QTextBrowser(welcomePane);
    m_previewPlaceholder->setOpenLinks(false);
    m_previewPlaceholder->hide();
    welcomeLayout->addWidget(m_editorPlaceholder);
    welcomeLayout->addWidget(m_previewPlaceholder);
    m_centerTabs->addTab(welcomePane, QStringLiteral("新标签页"));

    // Right Panel
    m_rightPanelStack = new QStackedWidget(m_mainSplitter);
    m_backlinksList = new QListWidget(m_rightPanelStack);
    m_rightPanelStack->addWidget(m_backlinksList);

    m_mainSplitter->addWidget(leftContainer);
    m_mainSplitter->addWidget(m_centerTabs);
    m_mainSplitter->addWidget(m_rightPanelStack);
    m_mainSplitter->setSizes({240, 820, 260});

    rootLayout->addWidget(ribbon);
    rootLayout->addWidget(m_mainSplitter, 1);
    setCentralWidget(root);

    connect(m_openVaultBtn, &QPushButton::clicked, this, [this]() {
        const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("选择知识库目录"));
        if (!dir.isEmpty()) {
            emit openVaultRequested(dir);
        }
    });
}

void MainWindow::applyObsidianDarkTheme()
{
    setStyleSheet(QStringLiteral(R"(
        QMainWindow, QWidget {
            background-color: #1e1e1e;
            color: #dcddde;
            font-family: "Microsoft YaHei UI", "Segoe UI", sans-serif;
            font-size: 13px;
        }
        #RibbonBar {
            background-color: #161616;
            border-right: 1px solid #2a2a2a;
        }
        QToolButton {
            background-color: transparent;
            color: #999999;
            border: none;
            border-radius: 6px;
            font-weight: 600;
        }
        QToolButton:hover {
            background-color: #2b2b2b;
            color: #ffffff;
        }
        QSplitter::handle {
            background-color: #2a2a2a;
        }
        QTreeWidget, QListWidget, QPlainTextEdit, QTextBrowser {
            background-color: #1e1e1e;
            border: none;
            selection-background-color: #36324d;
        }
        QTabWidget::pane {
            border-top: 1px solid #2a2a2a;
        }
        QTabBar::tab {
            background-color: #181818;
            color: #999999;
            padding: 6px 14px;
            border-right: 1px solid #2a2a2a;
        }
        QTabBar::tab:selected {
            background-color: #1e1e1e;
            color: #ffffff;
        }
        QPushButton {
            background-color: #7c3aed;
            color: #ffffff;
            border: none;
            border-radius: 4px;
            padding: 4px 10px;
        }
        QPushButton:hover {
            background-color: #8b5cf6;
        }
        #VaultTitle {
            color: #b4b4b4;
            font-weight: 600;
        }
    )"));
}

void MainWindow::setVaultPath(const QString& vaultRootPath)
{
    m_vaultLabel->setText(vaultRootPath.isEmpty() ? QStringLiteral("未打开知识库") : vaultRootPath);
}

void MainWindow::setNoteTree(const QVector<NoteMeta>& notes, const QHash<QString, int>& folderCounts)
{
    Q_UNUSED(folderCounts);
    m_fileTree->clear();
    for (const auto& note : notes) {
        auto* item = new QTreeWidgetItem(m_fileTree);
        item->setText(0, note.title);
        item->setData(0, Qt::UserRole, note.relPath);
    }
}

void MainWindow::openNoteTab(const NoteDocument& doc, const QString& previewMarkdown)
{
    Q_UNUSED(previewMarkdown);
    m_editorPlaceholder->setPlainText(doc.content);
}

void MainWindow::setBacklinks(const QString& relPath,
                              const QVector<NoteLink>& outgoing,
                              const QVector<NoteLink>& incoming)
{
    Q_UNUSED(relPath);
    m_backlinksList->clear();
    for (const auto& link : outgoing) {
        m_backlinksList->addItem(QStringLiteral("→ ") + link.targetTitle);
    }
    for (const auto& link : incoming) {
        m_backlinksList->addItem(QStringLiteral("← ") + link.sourcePath);
    }
}

void MainWindow::setGraphData(const GraphData& graphData)
{
    Q_UNUSED(graphData);
}

void MainWindow::setSearchHits(const QVector<SearchHit>& hits)
{
    Q_UNUSED(hits);
}

void MainWindow::setTagStats(const QVector<TagStat>& tags)
{
    Q_UNUSED(tags);
}

void MainWindow::showExternalChangedBanner(const QString& relPath)
{
    Q_UNUSED(relPath);
}

void MainWindow::hideExternalChangedBanner(const QString& relPath)
{
    Q_UNUSED(relPath);
}

void MainWindow::appendAiChunk(const QString& delta)
{
    Q_UNUSED(delta);
}

void MainWindow::setAiStatus(const QString& status)
{
    Q_UNUSED(status);
}

} // namespace miniobsidian
