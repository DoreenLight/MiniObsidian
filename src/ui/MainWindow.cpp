#include "ui/MainWindow.h"

#include "ui/FuzzyMatch.h"
#include "ui/GraphView.h"
#include "ui/Icons.h"
#include "ui/MarkdownRenderer.h"
#include "ui/NoteTab.h"
#include "ui/ThemeManager.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QBrush>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QDate>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMenu>
#include <QMessageBox>
#include <QPair>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSize>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTextDocument>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>
#include <QWidget>
#include <QtMath>
#include <algorithm>

namespace miniobsidian {

namespace {

const char* kStyleTemplate = R"(
QMainWindow, QWidget {
    background-color: @editor@;
    color: @text@;
    font-family: "iA Writer Quattro S", "HarmonyOS Sans SC", "Noto Sans SC", "Microsoft YaHei UI", "Segoe UI", sans-serif;
    font-size: 13px;
}
QLabel { background: transparent; }
#RibbonBar { background-color: @ribbon@; border-right: 1px solid @border@; }
#RibbonButton, #IconButton { background: transparent; border: none; border-radius: 6px; }
#RibbonButton:hover, #IconButton:hover { background-color: @hover@; }
#RibbonButton:checked { background-color: @hover@; }
#SidePanel { background-color: @panel@; border-right: 1px solid @border@; }
#RightPanel { background-color: @panel@; border-left: 1px solid @border@; }
#VaultTitle { color: @title@; font-size: 12px; font-weight: 600; }
#SectionLabel { color: @muted@; font-size: 11px; letter-spacing: 1px; }
#EmptyHint { color: @muted@; font-size: 13px; }
QTreeWidget, QListWidget { background: transparent; border: none; outline: 0; }
QTreeWidget::item, QListWidget::item { padding: 3px 4px; border-radius: 4px; color: @text@; }
QTreeWidget::item:hover, QListWidget::item:hover { background-color: @hover@; }
QTreeWidget::item:selected, QListWidget::item:selected {
    background-color: @selected@;
    color: @title@;
}
QLineEdit#SearchInput, QLineEdit#QuickSwitcherInput {
    background-color: @surface@;
    border: 1px solid @border@;
    border-radius: 4px;
    padding: 4px 8px;
    color: @text@;
    selection-background-color: @selection@;
}
QLineEdit#SearchInput:focus, QLineEdit#QuickSwitcherInput:focus { border-color: @link@; }
QTabWidget::pane { border: none; }
QTabBar::tab {
    background: transparent;
    color: @muted@;
    padding: 6px 12px;
    border: none;
    border-bottom: 1px solid transparent;
}
QTabBar::tab:hover { color: @text@; }
QTabBar::tab:selected { color: @title@; border-bottom: 1px solid @accent@; }
QPlainTextEdit#NoteEditor {
    background-color: @editor@;
    border: none;
    color: @text@;
    font-size: 15px;
    padding: 22px 44px;
    selection-background-color: @selection@;
}
QTextBrowser#NotePreview {
    background-color: @editor@;
    border: none;
    color: @text@;
    selection-background-color: @selection@;
}
QToolButton#ModeToggle, QToolButton#SplitToggle {
    background: transparent;
    border: none;
    border-radius: 4px;
    color: @muted@;
    font-size: 11px;
    padding: 0 6px;
}
QToolButton#ModeToggle:hover, QToolButton#SplitToggle:hover {
    background-color: @hover@;
    color: @text@;
}
QToolButton#SplitToggle:checked {
    background-color: @hover@;
    color: @link@;
}
QToolButton#TabClose { background: transparent; border: none; border-radius: 4px; }
QToolButton#TabClose:hover { background-color: @hover@; }
#EditorToolbar { background-color: @editor@; }
#Breadcrumb { color: @muted@; font-size: 11px; }
QToolButton#BacklinkBadge {
    background-color: @badgeBg@;
    color: @badgeText@;
    border: none;
    border-radius: 7px;
    font-size: 11px;
    padding: 0 6px;
}
QToolButton#BacklinkBadge:hover { background-color: @selection@; }
#ExternalBanner { background-color: @bannerBg@; border-bottom: 1px solid @bannerBorder@; }
#ExternalBanner QLabel { color: @bannerText@; font-size: 12px; }
#ExternalBanner QToolButton {
    background: transparent;
    border: none;
    border-radius: 4px;
    color: @bannerAction@;
    font-size: 12px;
    padding: 2px 8px;
}
#ExternalBanner QToolButton:hover { background-color: @bannerBorder@; color: @title@; }
#AiStatus, #StatusLabel { color: @muted@; font-size: 11px; }
#AiTopBar { background: transparent; }
QComboBox#AiModeCombo {
    background-color: @surface@;
    border: 1px solid @border@;
    border-radius: 5px;
    padding: 1px 6px;
    color: @text@;
    font-size: 11px;
}
QComboBox#AiModeCombo::drop-down { width: 0px; border: none; }
QComboBox#AiModeCombo QAbstractItemView {
    background-color: @menuBg@;
    border: 1px solid @border@;
    color: @text@;
    selection-background-color: @hover@;
    outline: 0;
}
QCheckBox#AiToggle { color: @muted@; font-size: 11px; spacing: 5px; }
QCheckBox#AiToggle::indicator {
    width: 13px;
    height: 13px;
    border: 1px solid @aiChipBorder@;
    border-radius: 4px;
    background-color: transparent;
}
QCheckBox#AiToggle::indicator:hover { border-color: @link@; }
QCheckBox#AiToggle::indicator:checked {
    background-color: @accent@;
    border-color: @accent@;
}
QScrollArea#AiScroll { background: transparent; border: none; }
QScrollArea#AiScroll > QWidget#qt_scrollarea_viewport { background: transparent; }
#AiChatBody { background: transparent; }
#AiUserBubble { background-color: @aiUserBg@; border-radius: 8px; }
#AiUserBubble QLabel { color: @aiUserText@; font-size: 12px; }
#AiAssistantBubble {
    background-color: @aiAssistantBg@;
    border: 1px solid @aiAssistantBorder@;
    border-radius: 8px;
}
#AiAssistantBubble QLabel { color: @text@; font-size: 12px; }
#AiActionCard {
    background-color: @aiCardBg@;
    border: 1px solid @border@;
    border-radius: 7px;
}
#AiActionBadge {
    background-color: @aiBadgeBg@;
    color: @aiBadgeText@;
    border-radius: 4px;
    padding: 1px 5px;
    font-size: 10px;
}
#AiActionPath { color: @text@; font-size: 11px; }
#AiActionDesc { color: @muted@; font-size: 11px; }
QToolButton#AiActionApply {
    background-color: @accent@;
    color: #ffffff;
    border: none;
    border-radius: 4px;
    padding: 2px 10px;
    font-size: 11px;
}
QToolButton#AiActionApply:hover { background-color: @link@; }
QToolButton#AiActionApply:disabled { background-color: @aiChipBorder@; color: @muted@; }
QToolButton#AiActionDiscard {
    background: transparent;
    color: @muted@;
    border: 1px solid @border@;
    border-radius: 4px;
    padding: 2px 10px;
    font-size: 11px;
}
QToolButton#AiActionDiscard:hover { color: @text@; background-color: @hover@; }
QToolButton#AiChip {
    background-color: @aiChipBg@;
    color: @muted@;
    border: 1px solid @aiChipBorder@;
    border-radius: 9px;
    padding: 0 7px;
    font-size: 11px;
}
QToolButton#AiChip:hover {
    color: @text@;
    background-color: @aiChipHover@;
    border-color: @link@;
}
QTextEdit#AiInput {
    background-color: transparent;
    border: none;
    color: @text@;
    padding: 3px 4px;
    font-size: 12.5px;
    selection-background-color: @selection@;
}
#AiComposerFrame {
    background-color: @surface@;
    border: 1px solid @border@;
    border-radius: 9px;
}
QToolButton#AiModelBadge {
    background-color: @aiChipBg@;
    color: @muted@;
    border: 1px solid @aiChipBorder@;
    border-radius: 5px;
    padding: 1px 7px;
    font-size: 10.5px;
}
QToolButton#AiModelBadge:hover { color: @text@; border-color: @link@; }
QFrame#AiContextPill {
    background-color: @aiChipBg@;
    border: 1px solid @aiChipBorder@;
    border-radius: 6px;
}
QFrame#AiContextPill[active="true"] {
    background-color: @aiBadgeBg@;
    border-color: @link@;
}
QLabel#AiContextPillText { color: @text@; font-size: 10.5px; }
QToolButton#AiContextPillClose {
    background: transparent;
    border: none;
    color: @muted@;
    font-size: 11px;
    padding: 0 2px;
}
QToolButton#AiContextPillClose:hover { color: @title@; }
QToolButton#AiTinyAction {
    background: transparent;
    border: none;
    border-radius: 4px;
    color: @muted@;
    font-size: 10.5px;
    padding: 1px 5px;
}
QToolButton#AiTinyAction:hover { background-color: @hover@; color: @text@; }
QToolButton#AiThinkToggle {
    background: transparent;
    border: none;
    color: @muted@;
    font-size: 11px;
    text-align: left;
    padding: 1px 2px;
}
QToolButton#AiThinkToggle:hover { color: @text@; }
QLabel#AiThinkBody {
    background-color: @panel@;
    border-left: 2px solid @border@;
    color: @muted@;
    font-size: 11px;
    padding: 4px 7px;
}
QTextBrowser#AiBubbleBrowser {
    background: transparent;
    border: none;
    color: @text@;
    selection-background-color: @selection@;
}
QPlainTextEdit#AiDiffView {
    background-color: @panel@;
    border: 1px solid @border@;
    border-radius: 5px;
    color: @text@;
    font-family: "Cascadia Mono", Consolas, monospace;
    font-size: 11px;
    padding: 4px;
}
QFrame#AiPopupCard {
    background-color: @surface@;
    border: 1px solid @border@;
    border-radius: 7px;
}
QListWidget#AiPopupList { background: transparent; color: @text@; font-size: 12px; outline: 0; }
QListWidget#AiPopupList::item { padding: 3px 8px; border-radius: 4px; }
QListWidget#AiPopupList::item:selected { background-color: @selection@; color: @title@; }
QToolButton#AiSendButton { background-color: @accent@; border: none; border-radius: 6px; }
QToolButton#AiSendButton:hover { background-color: @link@; }
QDialog#AiSettingsDialog { background-color: @panel@; }
QDialog#AiSettingsDialog QLabel { color: @muted@; font-size: 12px; }
QDialog#AiSettingsDialog QLabel#AiTestStatus { font-size: 12px; padding: 2px 0; }
QDialog#AiSettingsDialog QComboBox {
    background-color: @surface@;
    border: 1px solid @border@;
    border-radius: 4px;
    padding: 4px 7px;
    color: @text@;
    font-size: 12px;
}
QDialog#AiSettingsDialog QComboBox QAbstractItemView {
    background-color: @menuBg@;
    border: 1px solid @border@;
    color: @text@;
    selection-background-color: @hover@;
    outline: 0;
}
QDialog#AiSettingsDialog QLineEdit {
    background-color: @surface@;
    border: 1px solid @border@;
    border-radius: 4px;
    padding: 4px 7px;
    color: @text@;
    font-size: 12px;
    selection-background-color: @selection@;
}
QDialog#AiSettingsDialog QLineEdit:focus { border-color: @link@; }
QWidget#FindBar { background-color: @editor@; border-bottom: 1px solid @border@; }
QLineEdit#FindInput {
    background-color: @surface@;
    border: 1px solid @border@;
    border-radius: 4px;
    padding: 2px 7px;
    color: @text@;
    font-size: 12px;
    selection-background-color: @selection@;
}
QLineEdit#FindInput:focus { border-color: @link@; }
QLabel#FindCount { color: @muted@; font-size: 11px; }
QToolButton#FindButton {
    background: transparent;
    border: none;
    border-radius: 4px;
    color: @muted@;
    font-size: 12px;
}
QToolButton#FindButton:hover { background-color: @hover@; color: @text@; }
QToolButton#FindButton:checked { color: @link@; }
QToolButton#SectionToggle {
    background: transparent;
    border: none;
    color: @muted@;
    font-size: 11px;
    letter-spacing: 1px;
    text-align: left;
    padding: 2px;
}
QToolButton#SectionToggle:hover { color: @text@; }
#TagChip { background-color: @badgeBg@; border-radius: 8px; }
QLabel#TagChipLabel { color: @badgeText@; font-size: 11px; }
QToolButton#TagChipClose { background: transparent; border: none; color: @badgeText@; font-size: 12px; }
QToolButton#TagChipClose:hover { color: @title@; }
QToolButton#MentionLink {
    background-color: @surface@;
    border: 1px solid @border@;
    border-radius: 4px;
    color: @muted@;
    font-size: 10px;
    padding: 1px 7px;
}
QToolButton#MentionLink:hover { color: @link@; border-color: @link@; }
QTreeWidget#SearchTree::item, QTreeWidget#BacklinkTree::item { padding: 2px 4px; }
QWidget#GraphPanel {
    background-color: @surface@;
    border: 1px solid @border@;
    border-radius: 7px;
}
QLineEdit#GraphFilterInput {
    background-color: @editor@;
    border: 1px solid @border@;
    border-radius: 4px;
    padding: 2px 6px;
    color: @text@;
    font-size: 11px;
    selection-background-color: @selection@;
}
QLineEdit#GraphFilterInput:focus { border-color: @link@; }
QCheckBox#GraphToggle { color: @muted@; font-size: 11px; spacing: 4px; }
QCheckBox#GraphToggle::indicator {
    width: 12px;
    height: 12px;
    border: 1px solid @aiChipBorder@;
    border-radius: 3px;
    background-color: transparent;
}
QCheckBox#GraphToggle::indicator:checked {
    background-color: @accent@;
    border-color: @accent@;
}
QLabel#GraphLoading { color: @muted@; font-size: 11px; }
QStatusBar { background-color: @panel@; border-top: 1px solid @border@; }
QStatusBar::item { border: none; }
QTabBar#RightTabBar::tab { padding: 4px 10px; font-size: 11px; }
#GraphPill {
    background-color: @surface@;
    color: @muted@;
    border: 1px solid @border@;
    border-radius: 10px;
    padding: 2px 10px;
    font-size: 11px;
}
#GraphPill:hover { color: @text@; }
#GraphPill:checked { color: @link@; border-color: @link@; }
QSplitter::handle { background-color: @border@; }
QPushButton {
    background-color: @hover@;
    color: @text@;
    border: 1px solid @border@;
    border-radius: 4px;
    padding: 3px 10px;
}
QPushButton:hover { background-color: @selected@; }
QMenu { background-color: @menuBg@; border: 1px solid @border@; padding: 4px; }
QMenu::item { padding: 5px 18px; color: @text@; }
QMenu::item:selected { background-color: @hover@; }
QMenu::separator { height: 1px; background-color: @border@; margin: 4px 8px; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }
QScrollBar::handle:vertical { background: @scroll@; min-height: 24px; border-radius: 4px; }
QScrollBar::handle:vertical:hover { background: @muted@; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 0; }
QScrollBar::handle:horizontal { background: @scroll@; min-width: 24px; border-radius: 4px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
)";

QString highlightQuery(const QString& text, const QString& query, const ThemeColors& colors)
{
    QString escaped = text.toHtmlEscaped();
    const QString trimmed = query.trimmed();
    if (trimmed.isEmpty()) {
        return escaped;
    }

    const QString marker = colors.dark ? QStringLiteral("#3c3358") : QStringLiteral("#ecdfae");
    const QStringList terms = trimmed.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString& term : terms) {
        if (term.isEmpty()) {
            continue;
        }
        const QString needle = term.toHtmlEscaped();
        int index = 0;
        while ((index = escaped.indexOf(needle, index, Qt::CaseInsensitive)) >= 0) {
            const QString wrapped =
                QStringLiteral("<span style=\"background-color:%1;\">%2</span>").arg(marker, needle);
            escaped.replace(index, needle.size(), wrapped);
            index += wrapped.size();
        }
    }
    return escaped;
}

QWidget* makeMatchLine(const QString& lineText,
                       const QString& query,
                       const ThemeColors& colors,
                       QWidget* parent)
{
    auto* label = new QLabel(parent);
    label->setTextFormat(Qt::RichText);
    label->setText(highlightQuery(lineText, query, colors));
    label->setToolTip(lineText);
    label->setWordWrap(false);
    label->setContentsMargins(2, 0, 2, 0);
    label->setStyleSheet(
        QStringLiteral("background: transparent; color: %1; font-size: 11px;")
            .arg(colors.muted.name()));
    return label;
}

QWidget* makeMentionEntry(const UnlinkedMention& mention,
                          const ThemeColors& colors,
                          QToolButton** linkButton,
                          QWidget* parent)
{
    auto* widget = new QWidget(parent);
    widget->setStyleSheet(QStringLiteral("background: transparent;"));

    auto* layout = new QHBoxLayout(widget);
    layout->setContentsMargins(6, 2, 4, 2);
    layout->setSpacing(6);

    QString context = mention.contextSnippet.simplified();
    if (context.isEmpty()) {
        context = mention.matchedTerm;
    }
    if (context.size() > 48) {
        context = context.left(48) + QStringLiteral("…");
    }
    auto* label = new QLabel(widget);
    label->setTextFormat(Qt::RichText);
    label->setText(highlightQuery(context, mention.matchedTerm, colors));
    label->setToolTip(QStringLiteral("%1 · 第 %2 行")
                          .arg(mention.sourcePath)
                          .arg(mention.lineNumber + 1));
    label->setStyleSheet(
        QStringLiteral("background: transparent; color: %1; font-size: 11px;")
            .arg(colors.text.name()));

    auto* button = new QToolButton(widget);
    button->setObjectName(QStringLiteral("MentionLink"));
    button->setText(QStringLiteral("链接"));
    button->setCursor(Qt::PointingHandCursor);
    button->setToolTip(QStringLiteral("改写为 [[%1]]").arg(mention.matchedTerm));
    *linkButton = button;

    layout->addWidget(label, 1);
    layout->addWidget(button);
    return widget;
}

QWidget* makeTagEntry(const QString& tagName, int noteCount, const ThemeColors& colors,
                      QWidget* parent)
{
    auto* widget = new QWidget(parent);
    widget->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    widget->setStyleSheet(QStringLiteral("background: transparent;"));

    auto* layout = new QHBoxLayout(widget);
    layout->setContentsMargins(6, 2, 6, 2);
    layout->setSpacing(8);

    auto* name = new QLabel(QLatin1Char('#') + tagName, widget);
    name->setStyleSheet(QStringLiteral("color: %1; font-size: 13px;").arg(colors.text.name()));
    auto* count = new QLabel(QString::number(noteCount), widget);
    count->setStyleSheet(QStringLiteral("color: %1; font-size: 11px;").arg(colors.muted.name()));

    layout->addWidget(name);
    layout->addStretch();
    layout->addWidget(count);
    return widget;
}

QString noteTitleFromPath(const QString& relPath)
{
    return QFileInfo(relPath).completeBaseName();
}

int countCharacters(const QString& text)
{
    int count = 0;
    for (const QChar character : text) {
        if (!character.isSpace()) {
            ++count;
        }
    }
    return count;
}

} // namespace

QString stripActionBlocksForDisplay(const QString& markdown, bool* hasActionBlock = nullptr)
{
    static const QRegularExpression closedActionRe(
        QStringLiteral("```miniobsidian-action[ \\t]*\\r?\\n[\\s\\S]*?\\r?\\n```"));
    bool found = closedActionRe.match(markdown).hasMatch();
    QString out = markdown;
    out.replace(closedActionRe,
                QStringLiteral("\n> [!note] 已生成笔记修改建议，请查看下方预览卡片确认\n"));

    const int unclosed = out.indexOf(QStringLiteral("```miniobsidian-action"));
    if (unclosed >= 0) {
        found = true;
        out = out.left(unclosed) + QStringLiteral("\n*正在生成笔记修改建议…*\n");
    }
    if (hasActionBlock) {
        *hasActionBlock = found;
    }
    return out;
}

QString buildUnifiedPreviewDiff(const QString& oldText,
                                const QString& newText,
                                AiActionType type)
{
    if (type == AiActionType::CreateNote || oldText.isEmpty()) {
        const QStringList lines = newText.split(QLatin1Char('\n'));
        QStringList preview;
        const int limit = qMin(40, lines.size());
        for (int i = 0; i < limit; ++i) {
            preview.push_back(QStringLiteral("+ ") + lines.at(i));
        }
        if (lines.size() > limit) {
            preview.push_back(QStringLiteral("…（共 %1 行）").arg(lines.size()));
        }
        return preview.join(QLatin1Char('\n'));
    }
    if (type == AiActionType::AppendNote || type == AiActionType::InsertLinks) {
        const QStringList addLines = newText.split(QLatin1Char('\n'));
        QStringList preview;
        preview.push_back(QStringLiteral("@@ 末尾追加 @@"));
        for (int i = 0; i < qMin(35, addLines.size()); ++i) {
            preview.push_back(QStringLiteral("+ ") + addLines.at(i));
        }
        return preview.join(QLatin1Char('\n'));
    }

    const QStringList a = oldText.split(QLatin1Char('\n'));
    const QStringList b = newText.split(QLatin1Char('\n'));
    QStringList diff;
    int prefix = 0;
    while (prefix < a.size() && prefix < b.size() && a.at(prefix) == b.at(prefix)) {
        ++prefix;
    }
    int aTail = a.size() - 1;
    int bTail = b.size() - 1;
    while (aTail >= prefix && bTail >= prefix && a.at(aTail) == b.at(bTail)) {
        --aTail;
        --bTail;
    }
    if (prefix > 0) {
        diff.push_back(QStringLiteral("@@ 第 %1 行起 @@").arg(prefix + 1));
    }
    for (int i = prefix; i <= aTail && diff.size() < 35; ++i) {
        diff.push_back(QStringLiteral("- ") + a.at(i));
    }
    for (int i = prefix; i <= bTail && diff.size() < 70; ++i) {
        diff.push_back(QStringLiteral("+ ") + b.at(i));
    }
    if (diff.isEmpty()) {
        diff.push_back(QStringLiteral("（文件内容无变化）"));
    }
    return diff.join(QLatin1Char('\n'));
}

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
{
    auto& tm = ThemeManager::instance();
    tm.scanThemesDirectory(QCoreApplication::applicationDirPath() + QStringLiteral("/themes"));
    m_colors = tm.themeById(tm.savedThemeId());
    setupUi();
    applyTheme();
    setupShortcuts();
}

void MainWindow::setupUi()
{
    setWindowTitle(QStringLiteral("MiniObsidian"));
    resize(1400, 860);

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
    m_mainSplitter->setSizes({240, 900, 260});

    rootLayout->addWidget(m_mainSplitter, 1);
    setCentralWidget(root);

    auto* barrier = statusBar();
    barrier->setFixedHeight(22);
    barrier->setSizeGripEnabled(false);
    m_statusLabel = new QLabel(barrier);
    m_statusLabel->setObjectName(QStringLiteral("StatusLabel"));
    barrier->addPermanentWidget(m_statusLabel);
    updateStatusBar();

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

    auto addButton = [&](UiIcon icon, const QString& tooltip, bool checkable) {
        auto* button = new QToolButton(ribbon);
        button->setObjectName(QStringLiteral("RibbonButton"));
        button->setIconSize(QSize(19, 19));
        button->setToolTip(tooltip);
        button->setFixedSize(34, 34);
        button->setCheckable(checkable);
        m_iconButtons.append({button, static_cast<int>(icon)});
        return button;
    };

    const QVector<QPair<UiIcon, QString>> panels = {
        {UiIcon::Files, QStringLiteral("文件")},
        {UiIcon::Search, QStringLiteral("搜索")},
        {UiIcon::Tag, QStringLiteral("标签")},
    };
    for (int i = 0; i < panels.size(); ++i) {
        auto* button = addButton(panels[i].first, panels[i].second, true);
        connect(button, &QToolButton::clicked, this, [this, i](bool checked) {
            if (!checked) {
                m_leftSidebar->hide();
                return;
            }
            showLeftPanel(i);
            if (i == 1) {
                m_searchEdit->setFocus();
            }
        });
        m_panelButtons.append(button);
        layout->addWidget(button);
    }

    auto* graphButton = addButton(UiIcon::Graph, QStringLiteral("图谱"), false);
    connect(graphButton, &QToolButton::clicked, this, &MainWindow::showGraphTab);
    layout->addWidget(graphButton);

    auto* dailyButton = addButton(UiIcon::Daily, QStringLiteral("今日日记"), false);
    connect(dailyButton, &QToolButton::clicked, this, &MainWindow::openDailyNote);
    layout->addWidget(dailyButton);

    layout->addStretch();

    auto* aiButton = addButton(UiIcon::Sparkle, QStringLiteral("Claudian"), true);
    aiButton->setChecked(true);
    connect(aiButton, &QToolButton::toggled, this, [this](bool visible) {
        m_rightPanel->setVisible(visible);
        if (visible) {
            showRightPage(2);
        }
    });
    layout->addWidget(aiButton);

    m_themeButton = new QToolButton(ribbon);
    m_themeButton->setObjectName(QStringLiteral("RibbonButton"));
    m_themeButton->setIconSize(QSize(19, 19));
    m_themeButton->setToolTip(QStringLiteral("主题与外观（点击选主题，Ctrl+Shift+B 切换明暗）"));
    m_themeButton->setFixedSize(34, 34);
    connect(m_themeButton, &QToolButton::clicked, this, &MainWindow::openThemeMenu);
    layout->addWidget(m_themeButton);

    return ribbon;
}

QWidget* MainWindow::createLeftSidebar()
{
    auto* panel = new QWidget(this);
    panel->setObjectName(QStringLiteral("SidePanel"));
    panel->setMinimumWidth(190);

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

    auto* templateButton = new QToolButton(page);
    templateButton->setObjectName(QStringLiteral("IconButton"));
    templateButton->setIcon(makeIcon(UiIcon::Book));
    templateButton->setIconSize(QSize(15, 15));
    templateButton->setToolTip(QStringLiteral("模板新建"));
    templateButton->setFixedSize(22, 22);
    templateButton->setPopupMode(QToolButton::InstantPopup);
    m_templateMenu = new QMenu(templateButton);
    templateButton->setMenu(m_templateMenu);
    rebuildTemplateMenu();

    auto* collapseButton = new QToolButton(page);
    collapseButton->setObjectName(QStringLiteral("IconButton"));
    collapseButton->setIcon(makeIcon(UiIcon::Collapse));
    collapseButton->setIconSize(QSize(15, 15));
    collapseButton->setToolTip(QStringLiteral("全部折叠"));
    collapseButton->setFixedSize(22, 22);
    connect(collapseButton, &QToolButton::clicked, this, [this]() {
        m_fileTree->collapseAll();
    });

    actions->addWidget(newNoteButton);
    actions->addWidget(templateButton);
    actions->addWidget(collapseButton);
    layout->addLayout(actions);

    m_fileTree = new QTreeWidget(page);
    m_fileTree->setHeaderHidden(true);
    m_fileTree->setFrameShape(QFrame::NoFrame);
    m_fileTree->setIndentation(12);
    m_fileTree->setIconSize(QSize(15, 15));
    m_fileTree->setColumnCount(2);
    m_fileTree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_fileTree->header()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_fileTree->setColumnWidth(1, 30);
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
    layout->setSpacing(6);

    m_searchEdit = new QLineEdit(page);
    m_searchEdit->setObjectName(QStringLiteral("SearchInput"));
    m_searchEdit->setPlaceholderText(QStringLiteral("搜索"));
    m_searchEdit->setClearButtonEnabled(true);

    m_searchDebounce = new QTimer(this);
    m_searchDebounce->setSingleShot(true);
    m_searchDebounce->setInterval(150);
    connect(m_searchDebounce, &QTimer::timeout, this, [this]() {
        emit searchRequested(m_searchEdit->text(), m_tagFilter);
    });
    connect(m_searchEdit, &QLineEdit::textChanged, this, [this](const QString&) {
        m_searchDebounce->start();
    });
    connect(m_searchEdit, &QLineEdit::returnPressed, this, [this]() {
        m_searchDebounce->stop();
        emit searchRequested(m_searchEdit->text(), m_tagFilter);
    });

    // The active #tag filter used to be invisible and impossible to clear.
    m_tagChipRow = new QWidget(page);
    auto* chipLayout = new QHBoxLayout(m_tagChipRow);
    chipLayout->setContentsMargins(0, 0, 0, 0);
    chipLayout->setSpacing(0);
    auto* chip = new QWidget(m_tagChipRow);
    chip->setObjectName(QStringLiteral("TagChip"));
    chip->setFixedHeight(20);
    auto* chipInner = new QHBoxLayout(chip);
    chipInner->setContentsMargins(8, 0, 4, 0);
    chipInner->setSpacing(2);
    m_tagChipLabel = new QLabel(chip);
    m_tagChipLabel->setObjectName(QStringLiteral("TagChipLabel"));
    auto* chipClose = new QToolButton(chip);
    chipClose->setObjectName(QStringLiteral("TagChipClose"));
    chipClose->setText(QStringLiteral("×"));
    chipClose->setCursor(Qt::PointingHandCursor);
    chipClose->setToolTip(QStringLiteral("清除标签过滤"));
    chipInner->addWidget(m_tagChipLabel);
    chipInner->addWidget(chipClose);
    chipLayout->addWidget(chip);
    chipLayout->addStretch(1);
    m_tagChipRow->hide();

    connect(chipClose, &QToolButton::clicked, this, [this]() {
        m_tagFilter.clear();
        refreshSearchTagChip();
        emit searchRequested(m_searchEdit->text(), m_tagFilter);
    });

    m_searchTree = new QTreeWidget(page);
    m_searchTree->setObjectName(QStringLiteral("SearchTree"));
    m_searchTree->setHeaderHidden(true);
    m_searchTree->setFrameShape(QFrame::NoFrame);
    m_searchTree->setIndentation(10);
    m_searchTree->setColumnCount(2);
    m_searchTree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_searchTree->header()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_searchTree->setColumnWidth(1, 30);
    connect(m_searchTree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int) {
        const QString relPath = item->data(0, Qt::UserRole).toString();
        if (relPath.isEmpty()) {
            return;
        }
        const int lineNumber = item->data(0, Qt::UserRole + 1).toInt();
        const QString term = item->data(0, Qt::UserRole + 2).toString();
        jumpToLine(relPath, lineNumber, term);
    });

    layout->addWidget(m_searchEdit);
    layout->addWidget(m_tagChipRow);
    layout->addWidget(m_searchTree, 1);
    return page;
}

QWidget* MainWindow::createTagsPage()
{
    auto* page = new QWidget(m_leftSidebarStack);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_tagList = new QListWidget(page);
    m_tagList->setObjectName(QStringLiteral("TagList"));
    m_tagList->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_tagList, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        m_tagFilter = item->data(Qt::UserRole).toString();
        refreshSearchTagChip();
        emit searchRequested(QString(), m_tagFilter);
        showLeftPanel(1);
    });
    connect(m_tagList, &QListWidget::customContextMenuRequested,
            this, &MainWindow::showTagContextMenu);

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
    connect(m_centerTabs, &QTabWidget::currentChanged, this, [this](int index) {
        refreshActiveNote();
        refreshOutline();
        updateStatusBar();
        if (m_tabSwitchGuard > 0) {
            // Programmatic switches inside openNoteTab / closeTab must not loop
            // back into the controller.
            return;
        }
        auto* tab = qobject_cast<NoteTab*>(m_centerTabs->widget(index));
        if (tab && !tab->relPath().isEmpty()) {
            // Re-announce the active note so the controller refreshes its
            // content, backlink counts and the relations rail.
            emit noteSelected(tab->relPath());
        }
    });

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
    panel->setMinimumWidth(210);

    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(6);

    m_rightTabBar = new QTabBar(panel);
    m_rightTabBar->setObjectName(QStringLiteral("RightTabBar"));
    m_rightTabBar->setExpanding(true);
    m_rightTabBar->setDrawBase(false);
    m_rightTabBar->addTab(QStringLiteral("关系"));
    m_rightTabBar->addTab(QStringLiteral("大纲"));
    m_rightTabBar->addTab(QStringLiteral("Claudian"));
    layout->addWidget(m_rightTabBar);

    m_rightStack = new QStackedWidget(panel);

    // Relations page: outgoing links, backlinks grouped per source note with
    // their citation context, and a collapsible unlinked-mention list.
    auto* relations = new QWidget(m_rightStack);
    auto* relationsLayout = new QVBoxLayout(relations);
    relationsLayout->setContentsMargins(0, 0, 0, 0);
    relationsLayout->setSpacing(4);

    auto* outgoingLabel = new QLabel(QStringLiteral("出链"), relations);
    outgoingLabel->setObjectName(QStringLiteral("SectionLabel"));
    m_outgoingList = new QListWidget(relations);
    m_outgoingList->setFrameShape(QFrame::NoFrame);
    connect(m_outgoingList, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        const QString targetPath = item->data(Qt::UserRole).toString();
        if (targetPath.isEmpty()) {
            emit wikilinkClicked(item->data(Qt::UserRole + 1).toString());
        } else {
            emit noteSelected(targetPath);
        }
    });

    auto* backlinkLabel = new QLabel(QStringLiteral("反向链接"), relations);
    backlinkLabel->setObjectName(QStringLiteral("SectionLabel"));
    m_backlinkTree = new QTreeWidget(relations);
    m_backlinkTree->setObjectName(QStringLiteral("BacklinkTree"));
    m_backlinkTree->setHeaderHidden(true);
    m_backlinkTree->setFrameShape(QFrame::NoFrame);
    m_backlinkTree->setIndentation(10);
    m_backlinkTree->setColumnCount(2);
    m_backlinkTree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_backlinkTree->header()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_backlinkTree->setColumnWidth(1, 30);
    connect(m_backlinkTree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int) {
        const QString relPath = item->data(0, Qt::UserRole).toString();
        if (relPath.isEmpty()) {
            return;
        }
        const int lineNumber = item->data(0, Qt::UserRole + 1).toInt();
        const QString term = item->data(0, Qt::UserRole + 2).toString();
        jumpToLine(relPath, lineNumber, term);
    });

    m_unlinkedToggle = new QToolButton(relations);
    m_unlinkedToggle->setObjectName(QStringLiteral("SectionToggle"));
    m_unlinkedToggle->setText(QStringLiteral("未链接提及"));
    m_unlinkedToggle->setCheckable(true);
    m_unlinkedToggle->setChecked(true);
    m_unlinkedToggle->setArrowType(Qt::DownArrow);
    m_unlinkedToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_unlinkedToggle->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_unlinkedToggle->setCursor(Qt::PointingHandCursor);
    connect(m_unlinkedToggle, &QToolButton::toggled, this, &MainWindow::setUnlinkedExpanded);

    m_unlinkedList = new QListWidget(relations);
    m_unlinkedList->setFrameShape(QFrame::NoFrame);
    connect(m_unlinkedList, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        const QString relPath = item->data(Qt::UserRole).toString();
        if (!relPath.isEmpty()) {
            jumpToLine(relPath, item->data(Qt::UserRole + 1).toInt(),
                       item->data(Qt::UserRole + 2).toString());
        }
    });

    relationsLayout->addWidget(outgoingLabel);
    relationsLayout->addWidget(m_outgoingList, 2);
    relationsLayout->addWidget(backlinkLabel);
    relationsLayout->addWidget(m_backlinkTree, 3);
    relationsLayout->addWidget(m_unlinkedToggle);
    relationsLayout->addWidget(m_unlinkedList, 2);

    // Outline page
    auto* outlinePage = new QWidget(m_rightStack);
    auto* outlineLayout = new QVBoxLayout(outlinePage);
    outlineLayout->setContentsMargins(0, 0, 0, 0);
    m_outlineList = new QListWidget(outlinePage);
    m_outlineList->setFrameShape(QFrame::NoFrame);
    connect(m_outlineList, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        if (NoteTab* tab = currentNoteTab()) {
            tab->goToLine(item->data(Qt::UserRole).toInt());
        }
    });
    outlineLayout->addWidget(m_outlineList, 1);

    m_rightStack->addWidget(relations);
    m_rightStack->addWidget(outlinePage);
    // Claudian page
    m_rightStack->addWidget(createAiPage());
    layout->addWidget(m_rightStack, 1);

    connect(m_rightTabBar, &QTabBar::currentChanged, this, [this](int index) {
        m_rightStack->setCurrentIndex(index);
    });

    return panel;
}

QWidget* MainWindow::createAiPage()
{
    auto* page = new QWidget(m_rightStack);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);

    // Top bar: New Chat, History picker, Undo (depth), Settings.
    auto* topBar = new QWidget(page);
    topBar->setObjectName(QStringLiteral("AiTopBar"));
    topBar->setFixedHeight(30);
    auto* topLayout = new QHBoxLayout(topBar);
    topLayout->setContentsMargins(0, 0, 0, 0);
    topLayout->setSpacing(4);

    m_aiNewChatButton = new QToolButton(topBar);
    m_aiNewChatButton->setObjectName(QStringLiteral("AiTinyAction"));
    m_aiNewChatButton->setText(QStringLiteral("+ 新对话"));
    m_aiNewChatButton->setToolTip(QStringLiteral("开启新的多轮对话"));
    m_aiNewChatButton->setFixedHeight(22);
    m_aiNewChatButton->setCursor(Qt::PointingHandCursor);
    connect(m_aiNewChatButton, &QToolButton::clicked, this, [this]() {
        emit aiNewConversationRequested();
    });

    m_aiHistoryButton = new QToolButton(topBar);
    m_aiHistoryButton->setObjectName(QStringLiteral("AiTinyAction"));
    m_aiHistoryButton->setText(QStringLiteral("历史 ▾"));
    m_aiHistoryButton->setToolTip(QStringLiteral("切换历史对话"));
    m_aiHistoryButton->setFixedHeight(22);
    m_aiHistoryButton->setCursor(Qt::PointingHandCursor);
    connect(m_aiHistoryButton, &QToolButton::clicked, this, [this]() {
        QMenu menu(this);
        if (m_aiSessions.isEmpty()) {
            QAction* empty = menu.addAction(QStringLiteral("暂无历史会话"));
            empty->setEnabled(false);
        } else {
            for (const auto& s : m_aiSessions) {
                QAction* act = menu.addAction(s.second.isEmpty() ? QStringLiteral("新对话") : s.second);
                act->setCheckable(true);
                act->setChecked(s.first == m_aiActiveSessionId);
                connect(act, &QAction::triggered, this, [this, id = s.first]() {
                    emit aiSelectConversationRequested(id);
                });
            }
        }
        menu.exec(QCursor::pos());
    });

    m_aiModeCombo = new QComboBox(topBar);
    m_aiModeCombo->setObjectName(QStringLiteral("AiModeCombo"));
    m_aiModeCombo->addItem(QStringLiteral("API"));
    m_aiModeCombo->addItem(QStringLiteral("CLI"));
    m_aiModeCombo->setFixedHeight(21);
    m_aiModeCombo->setMinimumWidth(52);
    m_aiModeCombo->setToolTip(QStringLiteral("在 HTTP API 与本地 CLI 之间切换"));
    connect(m_aiModeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int index) {
                const AiBackendType type =
                    index == 1 ? AiBackendType::LocalCli : AiBackendType::HttpApi;
                if (m_aiConfig.backendType == type) {
                    return;
                }
                m_aiConfig.backendType = type;
                emit aiConfigChanged(m_aiConfig);
                applyAiConfigToWidgets();
            });

    m_aiUndoButton = new QToolButton(topBar);
    m_aiUndoButton->setObjectName(QStringLiteral("IconButton"));
    m_aiUndoButton->setIconSize(QSize(15, 15));
    m_aiUndoButton->setFixedSize(22, 22);
    m_aiUndoButton->setToolTip(QStringLiteral("撤销上次 AI 修改"));
    connect(m_aiUndoButton, &QToolButton::clicked, this, [this]() {
        emit aiUndoRequested();
    });

    m_aiGearButton = new QToolButton(topBar);
    m_aiGearButton->setObjectName(QStringLiteral("IconButton"));
    m_aiGearButton->setIconSize(QSize(15, 15));
    m_aiGearButton->setFixedSize(22, 22);
    m_aiGearButton->setToolTip(QStringLiteral("Claudian 设置与连接测试"));
    connect(m_aiGearButton, &QToolButton::clicked, this, &MainWindow::openAiSettings);

    topLayout->addWidget(m_aiNewChatButton);
    topLayout->addWidget(m_aiHistoryButton);
    topLayout->addStretch();
    topLayout->addWidget(m_aiModeCombo);
    topLayout->addWidget(m_aiUndoButton);
    topLayout->addWidget(m_aiGearButton);
    layout->addWidget(topBar);

    // Chat stream
    m_aiScroll = new QScrollArea(page);
    m_aiScroll->setObjectName(QStringLiteral("AiScroll"));
    m_aiScroll->setWidgetResizable(true);
    m_aiScroll->setFrameShape(QFrame::NoFrame);
    m_aiScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_aiScroll->viewport()->installEventFilter(this);
    m_aiChatBody = new QWidget(m_aiScroll);
    m_aiChatBody->setObjectName(QStringLiteral("AiChatBody"));
    m_aiChatLayout = new QVBoxLayout(m_aiChatBody);
    m_aiChatLayout->setContentsMargins(2, 4, 2, 4);
    m_aiChatLayout->setSpacing(8);
    m_aiChatLayout->addStretch();
    m_aiScroll->setWidget(m_aiChatBody);
    layout->addWidget(m_aiScroll, 1);

    // Status + quick slash pills
    auto* statusAndChips = new QHBoxLayout();
    statusAndChips->setContentsMargins(2, 0, 2, 0);
    statusAndChips->setSpacing(4);
    m_aiStatusLabel = new QLabel(QStringLiteral("就绪"), page);
    m_aiStatusLabel->setObjectName(QStringLiteral("AiStatus"));
    m_aiStatusLabel->setMinimumWidth(0);
    statusAndChips->addWidget(m_aiStatusLabel, 1);

    const QVector<QPair<QString, QString>> chipDefs = {
        {QStringLiteral("总结"), QStringLiteral("总结当前笔记的核心要点")},
        {QStringLiteral("双链"), QStringLiteral("分析并推荐与当前笔记相关的 [[双链]]")},
        {QStringLiteral("润色"), QStringLiteral("润色优化当前笔记的表达与结构")},
    };
    for (const auto& chip : chipDefs) {
        auto* button = new QToolButton(page);
        button->setObjectName(QStringLiteral("AiChip"));
        button->setText(chip.first);
        button->setToolTip(chip.second);
        button->setCursor(Qt::PointingHandCursor);
        button->setFixedHeight(19);
        connect(button, &QToolButton::clicked, this, [this, prompt = chip.second]() {
            if (!m_aiInput) {
                return;
            }
            m_aiInput->setPlainText(prompt);
            sendAiInput();
        });
        m_aiChips.append(button);
        statusAndChips->addWidget(button);
    }
    layout->addLayout(statusAndChips);

    // Unified Obsidian-style composer frame (context pills + input + model/send footer)
    m_aiComposerFrame = new QFrame(page);
    m_aiComposerFrame->setObjectName(QStringLiteral("AiComposerFrame"));
    auto* compLayout = new QVBoxLayout(m_aiComposerFrame);
    compLayout->setContentsMargins(8, 6, 8, 6);
    compLayout->setSpacing(5);

    m_aiContextBar = new QWidget(m_aiComposerFrame);
    auto* ctxLayout = new QHBoxLayout(m_aiContextBar);
    ctxLayout->setContentsMargins(0, 0, 0, 0);
    ctxLayout->setSpacing(4);
    compLayout->addWidget(m_aiContextBar);

    m_aiInput = new QTextEdit(m_aiComposerFrame);
    m_aiInput->setObjectName(QStringLiteral("AiInput"));
    m_aiInput->setPlaceholderText(QStringLiteral("提问、@引用笔记、/使用指令…（Enter 发送）"));
    m_aiInput->setFrameShape(QFrame::NoFrame);
    m_aiInput->setFixedHeight(60);
    m_aiInput->installEventFilter(this);
    connect(m_aiInput, &QTextEdit::textChanged, this, &MainWindow::maybeShowAiInputPopup);
    compLayout->addWidget(m_aiInput);

    auto* sendRow = new QHBoxLayout();
    sendRow->setContentsMargins(0, 0, 0, 0);
    sendRow->setSpacing(6);

    m_aiModelBadge = new QToolButton(m_aiComposerFrame);
    m_aiModelBadge->setObjectName(QStringLiteral("AiModelBadge"));
    m_aiModelBadge->setFixedHeight(21);
    m_aiModelBadge->setCursor(Qt::PointingHandCursor);
    m_aiModelBadge->setToolTip(QStringLiteral("点击配置模型或切换预设"));
    connect(m_aiModelBadge, &QToolButton::clicked, this, &MainWindow::openAiSettings);

    m_aiLinkedBox = new QCheckBox(QStringLiteral("含关联"), m_aiComposerFrame);
    m_aiLinkedBox->setObjectName(QStringLiteral("AiToggle"));
    m_aiLinkedBox->setChecked(true);
    m_aiLinkedBox->setToolTip(QStringLiteral("附带当前笔记的出链与反链上下文"));
    connect(m_aiLinkedBox, &QCheckBox::toggled, this, [this](bool) {
        rebuildAiContextPills();
    });

    m_aiAutoApplyBox = new QCheckBox(QStringLiteral("自动"), m_aiComposerFrame);
    m_aiAutoApplyBox->setObjectName(QStringLiteral("AiToggle"));
    m_aiAutoApplyBox->setToolTip(QStringLiteral("开启后修改卡片直接写入磁盘"));
    connect(m_aiAutoApplyBox, &QCheckBox::toggled, this, [this](bool checked) {
        if (m_aiConfig.autoApply == checked) {
            return;
        }
        m_aiConfig.autoApply = checked;
        emit aiConfigChanged(m_aiConfig);
    });

    m_aiSendButton = new QToolButton(m_aiComposerFrame);
    m_aiSendButton->setObjectName(QStringLiteral("AiSendButton"));
    m_aiSendButton->setIconSize(QSize(15, 15));
    m_aiSendButton->setFixedSize(28, 22);
    m_aiSendButton->setCursor(Qt::PointingHandCursor);
    connect(m_aiSendButton, &QToolButton::clicked, this, &MainWindow::sendAiInput);

    sendRow->addWidget(m_aiModelBadge);
    sendRow->addStretch();
    sendRow->addWidget(m_aiLinkedBox);
    sendRow->addWidget(m_aiAutoApplyBox);
    sendRow->addWidget(m_aiSendButton);
    compLayout->addLayout(sendRow);
    layout->addWidget(m_aiComposerFrame);

    // Floating @mention / /slash popup
    m_aiPopupCard = new QFrame(this, Qt::ToolTip | Qt::FramelessWindowHint);
    m_aiPopupCard->setObjectName(QStringLiteral("AiPopupCard"));
    m_aiPopupCard->setAttribute(Qt::WA_ShowWithoutActivating, true);
    auto* popLayout = new QVBoxLayout(m_aiPopupCard);
    popLayout->setContentsMargins(4, 4, 4, 4);
    m_aiPopupList = new QListWidget(m_aiPopupCard);
    m_aiPopupList->setObjectName(QStringLiteral("AiPopupList"));
    m_aiPopupList->setFrameShape(QFrame::NoFrame);
    m_aiPopupList->setFocusPolicy(Qt::NoFocus);
    m_aiPopupList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    popLayout->addWidget(m_aiPopupList);
    m_aiPopupCard->hide();
    connect(m_aiPopupList, &QListWidget::itemClicked, this, [this](QListWidgetItem*) {
        acceptAiPopupItem();
    });

    rebuildAiContextPills();
    refreshAiIcons();
    return page;
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (m_aiScroll && watched == m_aiScroll->viewport() && event && event->type() == QEvent::Resize) {
        resizeAiBubbles();
    }
    if (watched == m_aiInput && event && event->type() == QEvent::KeyPress) {
        auto* keyEvent = static_cast<QKeyEvent*>(event);
        if (m_aiPopupCard && m_aiPopupCard->isVisible()) {
            const int row = m_aiPopupList->currentRow();
            const int count = m_aiPopupList->count();
            if (keyEvent->key() == Qt::Key_Escape) {
                closeAiPopup();
                return true;
            }
            if (keyEvent->key() == Qt::Key_Up && count > 0) {
                m_aiPopupList->setCurrentRow(qMax(0, row - 1));
                return true;
            }
            if (keyEvent->key() == Qt::Key_Down && count > 0) {
                m_aiPopupList->setCurrentRow(qMin(count - 1, row + 1));
                return true;
            }
            if (keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter
                || keyEvent->key() == Qt::Key_Tab) {
                acceptAiPopupItem();
                return true;
            }
        }
        if ((keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter)
            && !(keyEvent->modifiers() & Qt::ShiftModifier)
            && !(keyEvent->modifiers() & Qt::ControlModifier)) {
            sendAiInput();
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::setupShortcuts()
{
    auto bind = [this](const QKeySequence& sequence, void (MainWindow::*slot)()) {
        auto* shortcut = new QShortcut(sequence, this);
        connect(shortcut, &QShortcut::activated, this, slot);
    };

    bind(QKeySequence(Qt::CTRL | Qt::Key_N), &MainWindow::createNoteInFolderShortcut);
    bind(QKeySequence(Qt::CTRL | Qt::Key_O), &MainWindow::openQuickSwitcher);
    bind(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_B), &MainWindow::toggleTheme);
    bind(QKeySequence(Qt::CTRL | Qt::Key_S), &MainWindow::saveCurrentNote);
    bind(QKeySequence(Qt::CTRL | Qt::Key_BracketLeft), &MainWindow::goBack);
    bind(QKeySequence(Qt::CTRL | Qt::Key_BracketRight), &MainWindow::goForward);
}

void MainWindow::applyTheme()
{
    const ThemeColors& colors = m_colors;
    const QColor hover = colors.dark ? QColor(0x32, 0x2d, 0x28) : QColor(0xd9, 0xd0, 0xbd);
    const QColor selected = colors.dark ? QColor(0x41, 0x3a, 0x33) : QColor(0xcf, 0xc5, 0xb0);
    const QColor badgeBg = colors.dark ? QColor(0x35, 0x2e, 0x47) : QColor(0xe6, 0xdf, 0xf2);
    const QColor badgeText = colors.dark ? QColor(0xb8, 0xa3, 0xe0) : QColor(0x69, 0x56, 0xac);
    const QColor bannerBg = colors.dark ? QColor(0x33, 0x2c, 0x22) : QColor(0xf4, 0xeb, 0xd4);
    const QColor bannerBorder = colors.dark ? QColor(0x4a, 0x40, 0x32) : QColor(0xda, 0xcc, 0xaf);
    const QColor bannerText = colors.dark ? QColor(0xcf, 0xc4, 0xad) : QColor(0x70, 0x58, 0x34);
    const QColor bannerAction = colors.dark ? QColor(0xd1, 0xc0, 0x99) : QColor(0x7f, 0x62, 0x35);
    const QColor menuBg = colors.dark ? QColor(0x2d, 0x29, 0x25) : QColor(0xf8, 0xf2, 0xe3);
    const QColor aiUserBg = colors.dark ? QColor(0x36, 0x2f, 0x48) : QColor(0xe5, 0xdd, 0xf0);
    const QColor aiUserText = colors.dark ? QColor(0xe2, 0xdc, 0xf0) : QColor(0x36, 0x27, 0x5e);
    const QColor aiAssistantBg = colors.dark ? QColor(0x2d, 0x29, 0x25) : QColor(0xf5, 0xee, 0xdc);
    const QColor aiAssistantBorder = colors.dark ? QColor(0x40, 0x3a, 0x34) : QColor(0xd8, 0xcf, 0xbc);
    const QColor aiCardBg = colors.dark ? QColor(0x2c, 0x28, 0x24) : QColor(0xf3, 0xeb, 0xd7);
    const QColor aiChipBg = colors.dark ? QColor(0x2f, 0x2a, 0x26) : QColor(0xf4, 0xec, 0xd8);
    const QColor aiChipBorder = colors.dark ? QColor(0x44, 0x3e, 0x37) : QColor(0xd3, 0xc9, 0xb5);
    const QColor aiChipHover = colors.dark ? QColor(0x3a, 0x34, 0x2e) : QColor(0xe8, 0xdf, 0xcb);
    const QColor aiBadgeBg = colors.dark ? QColor(0x35, 0x2e, 0x47) : QColor(0xe6, 0xdf, 0xf2);
    const QColor aiBadgeText = colors.dark ? QColor(0xb8, 0xa3, 0xe0) : QColor(0x69, 0x56, 0xac);

    QString style = QString::fromUtf8(kStyleTemplate);
    const QVector<QPair<QString, QColor>> tokens = {
        {QStringLiteral("@ribbon@"), colors.ribbonBg},
        {QStringLiteral("@panel@"), colors.panelBg},
        {QStringLiteral("@editor@"), colors.editorBg},
        {QStringLiteral("@surface@"), colors.surface},
        {QStringLiteral("@border@"), colors.border},
        {QStringLiteral("@text@"), colors.text},
        {QStringLiteral("@muted@"), colors.muted},
        {QStringLiteral("@accent@"), colors.accent},
        {QStringLiteral("@link@"), colors.link},
        {QStringLiteral("@selection@"), colors.selection},
        {QStringLiteral("@scroll@"), colors.scrollHandle},
        {QStringLiteral("@title@"), colors.titleColor()},
        {QStringLiteral("@hover@"), hover},
        {QStringLiteral("@selected@"), selected},
        {QStringLiteral("@badgeBg@"), badgeBg},
        {QStringLiteral("@badgeText@"), badgeText},
        {QStringLiteral("@bannerBg@"), bannerBg},
        {QStringLiteral("@bannerBorder@"), bannerBorder},
        {QStringLiteral("@bannerText@"), bannerText},
        {QStringLiteral("@bannerAction@"), bannerAction},
        {QStringLiteral("@menuBg@"), menuBg},
        {QStringLiteral("@aiUserBg@"), aiUserBg},
        {QStringLiteral("@aiUserText@"), aiUserText},
        {QStringLiteral("@aiAssistantBg@"), aiAssistantBg},
        {QStringLiteral("@aiAssistantBorder@"), aiAssistantBorder},
        {QStringLiteral("@aiCardBg@"), aiCardBg},
        {QStringLiteral("@aiChipBg@"), aiChipBg},
        {QStringLiteral("@aiChipBorder@"), aiChipBorder},
        {QStringLiteral("@aiChipHover@"), aiChipHover},
        {QStringLiteral("@aiBadgeBg@"), aiBadgeBg},
        {QStringLiteral("@aiBadgeText@"), aiBadgeText},
    };
    for (const auto& token : tokens) {
        style.replace(token.first, token.second.name());
    }
    setStyleSheet(style);

    // The stylesheet does not change the palette, but some style primitives
    // (item decorations, tooltips, disabled text) still read it. Keep the two
    // in sync so the dark theme cannot tint icons against the editor color.
    QPalette palette = this->palette();
    palette.setColor(QPalette::Window, colors.editorBg);
    palette.setColor(QPalette::WindowText, colors.text);
    palette.setColor(QPalette::Base, colors.editorBg);
    palette.setColor(QPalette::AlternateBase, colors.surface);
    palette.setColor(QPalette::Text, colors.text);
    palette.setColor(QPalette::Button, colors.surface);
    palette.setColor(QPalette::ButtonText, colors.text);
    palette.setColor(QPalette::ToolTipBase, colors.surface);
    palette.setColor(QPalette::ToolTipText, colors.text);
    palette.setColor(QPalette::Highlight, colors.selection);
    palette.setColor(QPalette::HighlightedText, colors.titleColor());
    palette.setColor(QPalette::Disabled, QPalette::Text, colors.muted);
    palette.setColor(QPalette::Disabled, QPalette::WindowText, colors.muted);
    setPalette(palette);

    refreshRibbonIcons();
    refreshAiIcons();

    for (int i = 0; i < m_centerTabs->count(); ++i) {
        if (auto* tab = qobject_cast<NoteTab*>(m_centerTabs->widget(i))) {
            tab->setTheme(m_colors);
        }
    }
    if (m_graphView) {
        m_graphView->setTheme(m_colors);
    }
    for (QFrame* bubble : m_aiAssistantBubbles) {
        if (bubble) {
            renderAiAssistantBubbleContent(bubble);
        }
    }

    if (!m_allNotes.isEmpty()) {
        setNoteTree(m_allNotes, m_folderCounts);
    }
    if (!m_lastHits.isEmpty()) {
        setSearchHits(m_lastHits);
    }
    if (!m_lastTags.isEmpty()) {
        setTagStats(m_lastTags);
    }
    refreshSearchTagChip();
    rebuildBacklinkTree(m_lastIncoming);
    rebuildUnlinkedMentions();
    refreshOutline();
}

void MainWindow::toggleTheme()
{
    const ThemeColors next = ThemeManager::instance().counterpartTheme(m_colors);
    selectThemeById(next.id);
}

void MainWindow::selectThemeById(const QString& themeId)
{
    auto& tm = ThemeManager::instance();
    m_colors = tm.themeById(themeId);
    tm.saveSelectedThemeId(m_colors.id);
    applyTheme();
}

void MainWindow::importExternalThemeFile()
{
    const QString file = QFileDialog::getOpenFileName(
        this,
        QStringLiteral("导入 Obsidian 主题或自定义主题 JSON"),
        m_vaultRoot,
        QStringLiteral("主题文件 (theme.css *.css *.json)"));
    if (file.trimmed().isEmpty()) {
        return;
    }

    auto& tm = ThemeManager::instance();
    QString err;
    if (file.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive)) {
        const QString beforeId = m_colors.id;
        Q_UNUSED(beforeId);
        if (!tm.loadJsonThemeFile(file, &err)) {
            QMessageBox::warning(this, QStringLiteral("导入主题失败"), err);
            return;
        }
        const QVector<ThemeColors> all = tm.themes();
        if (!all.isEmpty()) {
            selectThemeById(all.last().id);
        }
        return;
    }

    const QVector<ThemeColors> imported = tm.importObsidianCssTheme(file, QString(), &err);
    if (imported.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("导入主题失败"),
                             err.isEmpty() ? QStringLiteral("未能从 CSS 解析出主题色板。") : err);
        return;
    }
    const QString targetId = imported.first().id;
    for (const ThemeColors& t : imported) {
        if (t.dark == m_colors.dark) {
            selectThemeById(t.id);
            return;
        }
    }
    selectThemeById(targetId);
}

void MainWindow::openThemeMenu()
{
    QMenu menu(this);
    QAction* toggleAct = menu.addAction(QStringLiteral("快速切换明/暗色\tCtrl+Shift+B"));
    connect(toggleAct, &QAction::triggered, this, &MainWindow::toggleTheme);
    menu.addSeparator();

    auto* group = new QActionGroup(&menu);
    group->setExclusive(true);

    const QVector<ThemeColors> all = ThemeManager::instance().themes();
    bool hasExternal = false;
    for (const ThemeColors& t : all) {
        if (t.sourceTag != QLatin1String("内置")) {
            hasExternal = true;
            continue;
        }
        QAction* act = menu.addAction(t.displayName);
        act->setCheckable(true);
        act->setChecked(t.id == m_colors.id);
        group->addAction(act);
        connect(act, &QAction::triggered, this, [this, id = t.id]() {
            selectThemeById(id);
        });
    }

    if (hasExternal) {
        menu.addSeparator();
        QMenu* extMenu = menu.addMenu(QStringLiteral("知识库 / 自定义主题"));
        for (const ThemeColors& t : all) {
            if (t.sourceTag == QLatin1String("内置")) {
                continue;
            }
            QAction* act = extMenu->addAction(
                QStringLiteral("%1 (%2)").arg(t.displayName, t.sourceTag));
            act->setCheckable(true);
            act->setChecked(t.id == m_colors.id);
            group->addAction(act);
            connect(act, &QAction::triggered, this, [this, id = t.id]() {
                selectThemeById(id);
            });
        }
    }

    menu.addSeparator();
    QAction* importAct = menu.addAction(QStringLiteral("导入 Obsidian 主题 (theme.css / .json)…"));
    connect(importAct, &QAction::triggered, this, &MainWindow::importExternalThemeFile);
    menu.exec(QCursor::pos());
}

void MainWindow::refreshRibbonIcons()
{
    const QColor iconColor = m_colors.dark ? QColor(0x9a, 0x9a, 0x9f) : QColor(0x5f, 0x5f, 0x66);
    for (const auto& entry : m_iconButtons) {
        entry.first->setIcon(makeIcon(static_cast<UiIcon>(entry.second), iconColor));
    }
    if (m_themeButton) {
        m_themeButton->setIcon(
            makeIcon(m_colors.dark ? UiIcon::Sun : UiIcon::Moon, iconColor));
    }
}

void MainWindow::showLeftPanel(int page)
{
    m_leftSidebar->show();
    m_leftSidebarStack->setCurrentIndex(page);
    for (int i = 0; i < m_panelButtons.size(); ++i) {
        m_panelButtons[i]->setChecked(i == page);
    }
}

void MainWindow::showRightPage(int page)
{
    m_rightTabBar->setCurrentIndex(page);
    m_rightStack->setCurrentIndex(page);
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
    m_graphView->setTheme(m_colors);
    m_graphView->setActiveNote(m_activeRelPath);
    m_graphView->setOptions(m_graphOptions);
    m_graphView->setLoading(m_graphLoading);
    layout->addWidget(m_graphView);

    connect(m_graphView, &GraphView::noteSelected, this, &MainWindow::noteSelected);
    connect(m_graphView, &GraphView::wikilinkClicked, this, &MainWindow::wikilinkClicked);
    connect(m_graphView, &GraphView::graphOptionsChanged, this,
            [this](const GraphFilterOptions& options) {
                m_graphOptions = options;
                emit graphOptionsChanged(options);
            });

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
    QAction* renameAction = relPath.isEmpty() ? nullptr : menu.addAction(QStringLiteral("重命名"));
    QAction* deleteAction = relPath.isEmpty() ? nullptr : menu.addAction(QStringLiteral("删除"));
    menu.addSeparator();
    QAction* openDirAction = menu.addAction(QStringLiteral("打开知识库目录…"));

    QAction* chosen = menu.exec(m_fileTree->viewport()->mapToGlobal(pos));
    if (!chosen) {
        return;
    }

    if (chosen == newNoteAction) {
        createNoteInFolder(folder);
    } else if (renameAction && chosen == renameAction) {
        renameNoteAt(relPath);
    } else if (deleteAction && chosen == deleteAction) {
        deleteNoteAt(relPath);
    } else if (chosen == openDirAction) {
        chooseVaultDirectory();
    }
}

void MainWindow::showTagContextMenu(const QPoint& pos)
{
    QListWidgetItem* item = m_tagList ? m_tagList->itemAt(pos) : nullptr;
    if (!item) {
        return;
    }
    const QString oldTag = item->data(Qt::UserRole).toString();
    if (oldTag.isEmpty()) {
        return;
    }

    QMenu menu(this);
    QAction* filterAction = menu.addAction(QStringLiteral("按此标签过滤"));
    QAction* renameAction = menu.addAction(QStringLiteral("重命名标签…"));

    QAction* chosen = menu.exec(m_tagList->viewport()->mapToGlobal(pos));
    if (!chosen) {
        return;
    }
    if (chosen == filterAction) {
        m_tagFilter = oldTag;
        refreshSearchTagChip();
        emit searchRequested(QString(), m_tagFilter);
        showLeftPanel(1);
        return;
    }
    if (chosen != renameAction) {
        return;
    }

    bool confirmed = false;
    QString newTag = QInputDialog::getText(this, QStringLiteral("重命名标签"),
                                           QStringLiteral("「#%1」的新名称").arg(oldTag),
                                           QLineEdit::Normal, oldTag, &confirmed);
    newTag = newTag.trimmed();
    while (newTag.startsWith(QLatin1Char('#'))) {
        newTag.remove(0, 1);
    }
    if (!confirmed || newTag.isEmpty() || newTag == oldTag) {
        return;
    }
    emit renameTagRequested(oldTag, newTag);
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

void MainWindow::renameNoteAt(const QString& relPath)
{
    if (relPath.isEmpty()) {
        return;
    }

    bool confirmed = false;
    const QString newTitle =
        QInputDialog::getText(this, QStringLiteral("重命名"), QStringLiteral("标题"),
                              QLineEdit::Normal, noteTitleFromPath(relPath), &confirmed);
    if (!confirmed || newTitle.trimmed().isEmpty()) {
        return;
    }
    if (newTitle.trimmed() == noteTitleFromPath(relPath)) {
        return;
    }
    emit renameNoteRequested(relPath, newTitle.trimmed());
}

void MainWindow::openDailyNote()
{
    const QString date = QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));
    const QString path = date + QStringLiteral(".md");
    if (m_knownNotes.contains(path)) {
        emit noteSelected(path);
        return;
    }
    emit createNoteRequested(path, QStringLiteral("_templates/日记.md"));
}

void MainWindow::closeTab(int index)
{
    if (!m_centerTabs || index < 0 || index >= m_centerTabs->count()) {
        return;
    }
    QWidget* page = m_centerTabs->widget(index);
    const bool wasNote = qobject_cast<NoteTab*>(page) != nullptr;
    if (page == m_graphPage) {
        m_graphPage = nullptr;
        m_graphView = nullptr;
    } else if (page == m_welcomePage) {
        m_welcomePage = nullptr;
    }
    ++m_tabSwitchGuard;
    m_centerTabs->removeTab(index);
    --m_tabSwitchGuard;
    if (page) {
        page->deleteLater();
    }

    if (wasNote && !hasNoteTabs()) {
        // Tell the controller that no note is active any more.
        m_activeRelPath.clear();
        m_charCount = 0;
        m_outgoingCount = 0;
        m_incomingCount = 0;
        if (m_graphView) {
            m_graphView->setActiveNote(QString());
        }
        emit noteSelected(QString());
    }
    if (m_centerTabs->count() == 0) {
        createWelcomeTab();
    }
    refreshActiveNote();
    refreshOutline();
    updateStatusBar();
}

bool MainWindow::hasNoteTabs() const
{
    for (int i = 0; i < m_centerTabs->count(); ++i) {
        if (qobject_cast<NoteTab*>(m_centerTabs->widget(i))) {
            return true;
        }
    }
    return false;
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

NoteTab* MainWindow::currentNoteTab() const
{
    return qobject_cast<NoteTab*>(m_centerTabs->currentWidget());
}

void MainWindow::refreshActiveNote()
{
    // Keep the last opened note sticky so the graph can ring / focus it even
    // while the graph or welcome tab is in front.
    if (NoteTab* tab = currentNoteTab()) {
        m_activeRelPath = tab->relPath();
        m_charCount = countCharacters(tab->content());
    }
    if (m_graphView) {
        m_graphView->setActiveNote(m_activeRelPath);
    }
    rebuildAiContextPills();
}

void MainWindow::refreshOutline()
{
    if (!m_outlineList) {
        return;
    }
    m_outlineList->clear();
    NoteTab* tab = currentNoteTab();
    if (!tab) {
        return;
    }

    const QVector<OutlineEntry> entries = tab->outline();
    for (const OutlineEntry& entry : entries) {
        auto* item = new QListWidgetItem(m_outlineList);
        item->setText(QString(entry.level - 1, QLatin1Char(' ')) + entry.text);
        item->setData(Qt::UserRole, entry.line);
        item->setToolTip(entry.text);
        item->setForeground(QBrush(entry.level == 1 ? m_colors.text : m_colors.muted));
    }
}

void MainWindow::updateStatusBar()
{
    if (!m_statusLabel) {
        return;
    }
    m_statusLabel->setText(QStringLiteral("%1 字  ·  出链 %2  ·  入链 %3")
                               .arg(m_charCount)
                               .arg(m_outgoingCount)
                               .arg(m_incomingCount));
}

void MainWindow::openQuickSwitcher()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("快速切换"));
    dialog.resize(560, 420);

    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(14, 14, 14, 14);
    layout->setSpacing(8);

    auto* input = new QLineEdit(&dialog);
    input->setObjectName(QStringLiteral("QuickSwitcherInput"));
    input->setPlaceholderText(QStringLiteral("搜索笔记"));
    auto* list = new QListWidget(&dialog);
    auto* hint = new QLabel(&dialog);
    hint->setObjectName(QStringLiteral("EmptyHint"));
    hint->hide();

    layout->addWidget(input);
    layout->addWidget(list, 1);
    layout->addWidget(hint);

    auto populate = [this, input, list, hint]() {
        const QString query = input->text().trimmed();
        list->clear();
        hint->hide();

        QVector<QPair<double, QString>> ranked;
        for (const NoteMeta& note : m_allNotes) {
            const QString title =
                note.title.isEmpty() ? noteTitleFromPath(note.relPath) : note.title;
            double score = 1.0;
            if (!query.isEmpty()) {
                // Title beats alias beats path, so "gt" finds 知识图谱说明 first.
                score = fuzzyScore(query, title) * 3.0;
                for (const QString& alias : note.aliases) {
                    score = qMax(score, fuzzyScore(query, alias) * 2.0);
                }
                score = qMax(score, static_cast<double>(fuzzyScore(query, note.relPath)));
                if (score <= 0.0) {
                    continue;
                }
            }
            const int historyIndex = m_history.lastIndexOf(note.relPath);
            if (historyIndex >= 0) {
                score += 12.0 + historyIndex;
            }
            ranked.append({score, note.relPath});
        }
        std::sort(ranked.begin(), ranked.end(),
                  [](const QPair<double, QString>& left, const QPair<double, QString>& right) {
                      if (!qFuzzyCompare(left.first, right.first)) {
                          return left.first > right.first;
                      }
                      return QString::localeAwareCompare(left.second, right.second) < 0;
                  });

        const int limit = qMin(50, ranked.size());
        for (int i = 0; i < limit; ++i) {
            const QString relPath = ranked.at(i).second;
            auto* item = new QListWidgetItem(relPath, list);
            item->setData(Qt::UserRole, relPath);
            item->setToolTip(relPath);
        }

        if (!query.isEmpty()) {
            auto* createItem = new QListWidgetItem(QStringLiteral("新建「%1」").arg(query), list);
            createItem->setData(Qt::UserRole, QString());
            createItem->setData(Qt::UserRole + 1, query);
            createItem->setData(Qt::UserRole + 2, true);
        } else if (list->count() == 0) {
            hint->setText(QStringLiteral("没有笔记"));
            hint->show();
        }
        if (list->count() > 0) {
            list->setCurrentRow(0);
        }
    };

    connect(input, &QLineEdit::textChanged, &dialog, [populate](const QString&) { populate(); });
    connect(input, &QLineEdit::returnPressed, &dialog, &QDialog::accept);
    connect(list, &QListWidget::itemActivated, &dialog, &QDialog::accept);
    connect(list, &QListWidget::itemClicked, &dialog, &QDialog::accept);

    populate();
    input->setFocus();

    QString chosen;
    QString createTitle;
    if (dialog.exec() == QDialog::Accepted) {
        if (QListWidgetItem* item = list->currentItem()) {
            if (item->data(Qt::UserRole + 2).toBool()) {
                createTitle = item->data(Qt::UserRole + 1).toString();
            } else {
                chosen = item->data(Qt::UserRole).toString();
            }
        }
    }

    if (!createTitle.isEmpty()) {
        QString fileName = createTitle.trimmed();
        if (!fileName.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive)) {
            fileName += QStringLiteral(".md");
        }
        emit createNoteRequested(fileName, QString());
        return;
    }
    if (!chosen.isEmpty() && chosen != m_activeRelPath) {
        emit noteSelected(chosen);
    }
}

void MainWindow::recordHistory(const QString& relPath)
{
    if (relPath.isEmpty()) {
        return;
    }
    if (m_historyIndex >= 0 && m_historyIndex < m_history.size()
        && m_history.at(m_historyIndex) == relPath) {
        return;
    }
    while (m_history.size() > m_historyIndex + 1) {
        m_history.removeLast();
    }
    m_history.append(relPath);
    m_historyIndex = m_history.size() - 1;
}

void MainWindow::navigateHistory(int delta)
{
    if (m_history.isEmpty()) {
        return;
    }
    const int next = m_historyIndex + delta;
    if (next < 0 || next >= m_history.size()) {
        return;
    }
    m_historyIndex = next;
    emit noteSelected(m_history.at(m_historyIndex));
}

void MainWindow::createNoteInFolderShortcut()
{
    createNoteInFolder(QString());
}

void MainWindow::saveCurrentNote()
{
    if (NoteTab* tab = currentNoteTab()) {
        emit noteSaveRequested(tab->relPath(), tab->content());
    }
}

void MainWindow::goBack()
{
    navigateHistory(-1);
}

void MainWindow::goForward()
{
    navigateHistory(1);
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
    loadObsidianThemeFonts(vaultRootPath);
    ThemeManager::instance().scanObsidianVaultThemes(vaultRootPath);
    for (int i = 0; i < m_centerTabs->count(); ++i) {
        if (auto* tab = qobject_cast<NoteTab*>(m_centerTabs->widget(i))) {
            tab->setVaultRoot(vaultRootPath);
        }
    }
}

void MainWindow::setNoteTree(const QVector<NoteMeta>& notes,
                             const QHash<QString, int>& folderCounts)
{
    m_allNotes = notes;
    m_folderCounts = folderCounts;
    m_knownNotes.clear();
    for (const NoteMeta& note : notes) {
        m_knownNotes.insert(note.relPath);
    }
    refreshCompletionData();

    // Close tabs whose note is gone from disk (renamed or deleted) so an old
    // title cannot survive next to the fresh one.
    for (int i = m_centerTabs->count() - 1; i >= 0; --i) {
        auto* tab = qobject_cast<NoteTab*>(m_centerTabs->widget(i));
        if (tab && !m_knownNotes.contains(tab->relPath())) {
            closeTab(i);
        }
    }

    m_fileTree->clear();

    QVector<NoteMeta> sorted = notes;
    std::sort(sorted.begin(), sorted.end(), [](const NoteMeta& left, const NoteMeta& right) {
        return QString::localeAwareCompare(left.relPath, right.relPath) < 0;
    });

    const QBrush countBrush(m_colors.muted);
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
                    folderItem->setExpanded(true);
                    folderItem->setData(0, Qt::UserRole, QString());

                    const int count = folderCounts.value(accumulated, 0);
                    if (count > 0) {
                        folderItem->setText(1, QString::number(count));
                        folderItem->setForeground(1, countBrush);
                        folderItem->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
                    }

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

    for (int i = 0; i < m_centerTabs->count(); ++i) {
        if (auto* tab = qobject_cast<NoteTab*>(m_centerTabs->widget(i))) {
            syncTabCompletion(tab);
        }
    }
}

void MainWindow::setTemplates(const QStringList& templateRelPaths)
{
    m_templateRelPaths = templateRelPaths;
    rebuildTemplateMenu();
}

void MainWindow::rebuildTemplateMenu()
{
    if (!m_templateMenu) {
        return;
    }

    m_templateMenu->clear();
    m_templateMenu->addAction(QStringLiteral("空白笔记"), this, [this]() {
        createNoteInFolder(QString());
    });

    QStringList templates = m_templateRelPaths;
    templates.removeDuplicates();
    if (templates.isEmpty()) {
        // No template list from the controller yet: keep the built-in daily entry.
        m_templateMenu->addAction(QStringLiteral("日记"), this, &MainWindow::openDailyNote);
        return;
    }

    for (const QString& templateRelPath : templates) {
        const QString trimmed = templateRelPath.trimmed();
        if (trimmed.isEmpty()) {
            continue;
        }
        m_templateMenu->addAction(QFileInfo(trimmed).completeBaseName(), this,
                                  [this, trimmed]() { createNoteFromTemplate(trimmed); });
    }
}

void MainWindow::createNoteFromTemplate(const QString& templateRelPath)
{
    const QString trimmed = templateRelPath.trimmed();
    if (trimmed.isEmpty()) {
        return;
    }

    bool confirmed = false;
    const QString title =
        QInputDialog::getText(this, QStringLiteral("新建笔记"), QStringLiteral("标题"),
                              QLineEdit::Normal, QFileInfo(trimmed).completeBaseName(), &confirmed);
    if (!confirmed || title.trimmed().isEmpty()) {
        return;
    }

    QString fileName = title.trimmed();
    if (!fileName.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive)) {
        fileName += QStringLiteral(".md");
    }
    emit createNoteRequested(fileName, trimmed);
}

void MainWindow::openNoteTab(const NoteDocument& doc, const QString& previewMarkdown)
{
    if (doc.meta.relPath.isEmpty()) {
        return;
    }

    if (NoteTab* existing = noteTabAt(doc.meta.relPath)) {
        existing->setVaultRoot(m_vaultRoot);
        existing->updateContent(doc, previewMarkdown);
        ++m_tabSwitchGuard;
        m_centerTabs->setCurrentWidget(existing);
        --m_tabSwitchGuard;
        return;
    }

    if (m_welcomePage && m_centerTabs->count() == 1) {
        const int index = m_centerTabs->indexOf(m_welcomePage);
        m_centerTabs->removeTab(index);
        m_welcomePage->deleteLater();
        m_welcomePage = nullptr;
    }

    auto* tab = new NoteTab(doc, previewMarkdown, m_centerTabs);
    tab->setVaultRoot(m_vaultRoot);
    tab->setTheme(m_colors);
    syncTabCompletion(tab);

    connect(tab, &NoteTab::saveRequested, this, &MainWindow::noteSaveRequested);
    connect(tab, &NoteTab::wikilinkClicked, this, &MainWindow::wikilinkClicked);
    connect(tab, &NoteTab::reloadRequested, this, &MainWindow::reloadExternalRequested);
    connect(tab, &NoteTab::refactorRequested, this, &MainWindow::refactorRequested);
    connect(tab, &NoteTab::renameRequested, this, &MainWindow::renameNoteRequested);
    connect(tab, &NoteTab::deleteRequested, this, &MainWindow::deleteNoteAt);
    connect(tab, &NoteTab::wikilinkClickedWithAnchor, this, &MainWindow::wikilinkClickedWithAnchor);
    connect(tab, &NoteTab::livePreviewRequested, this, &MainWindow::livePreviewRequested);
    connect(tab, &NoteTab::hoverPreviewRequested, this, &MainWindow::hoverPreviewRequested);
    connect(tab, &NoteTab::noteHeadingsRequested, this, &MainWindow::noteHeadingsRequested);
    connect(tab, &NoteTab::sendSelectionToAiRequested, this,
            [this](const QString& relPath, const QString& selectedText) {
                if (m_rightPanel) {
                    m_rightPanel->setVisible(true);
                }
                showRightPage(2);
                addAiMentionNote(relPath);
                if (m_aiInput) {
                    const QString quoted = QStringLiteral("> ")
                        + selectedText.trimmed().replace(QLatin1Char('\n'), QStringLiteral("\n> "));
                    m_aiInput->setPlainText(
                        QStringLiteral("针对以下笔记片段：\n%1\n\n请帮我：").arg(quoted));
                    m_aiInput->setFocus();
                    QTextCursor cur = m_aiInput->textCursor();
                    cur.movePosition(QTextCursor::End);
                    m_aiInput->setTextCursor(cur);
                }
            });
    connect(tab, &NoteTab::localGraphRequested, this, [this](const QString& relPath) {
        showGraphTab();
        if (m_graphView) {
            m_graphView->setActiveNote(relPath);
            m_graphView->setLocalMode(true);
        }
    });
    connect(tab, &NoteTab::backlinkBadgeClicked, this, [this]() { showRightPage(0); });
    connect(tab, &NoteTab::outlineChanged, this, [this, tab](const QVector<OutlineEntry>&) {
        if (tab == currentNoteTab()) {
            refreshOutline();
        }
    });
    connect(tab, &NoteTab::statusChanged, this, [this, tab](int characters) {
        if (tab == currentNoteTab()) {
            m_charCount = characters;
            updateStatusBar();
        }
    });

    ++m_tabSwitchGuard;
    const int index = m_centerTabs->addTab(tab, tab->title());
    m_centerTabs->setTabToolTip(index, doc.meta.relPath);
    attachTabCloseButton(index);
    m_centerTabs->setCurrentIndex(index);
    --m_tabSwitchGuard;

    recordHistory(doc.meta.relPath);
    refreshActiveNote();
    refreshOutline();
    updateStatusBar();
}

void MainWindow::setBacklinks(const QString& relPath,
                              const QVector<NoteLink>& outgoing,
                              const QVector<NoteLink>& incoming)
{
    Q_UNUSED(relPath);

    m_outgoingCount = outgoing.size();
    m_incomingCount = incoming.size();
    updateStatusBar();

    m_lastOutgoing = outgoing;
    m_lastIncoming = incoming;

    if (NoteTab* tab = noteTabAt(m_activeRelPath)) {
        tab->updateBacklinkCount(incoming.size());
    }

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
            item->setForeground(m_colors.danglingLink);
        }
    }

    rebuildBacklinkTree(incoming);
}

void MainWindow::rebuildBacklinkTree(const QVector<NoteLink>& incoming)
{
    if (!m_backlinkTree) {
        return;
    }
    m_backlinkTree->clear();

    QHash<QString, QTreeWidgetItem*> groups;
    for (const NoteLink& link : incoming) {
        if (link.sourcePath.isEmpty()) {
            continue;
        }
        QTreeWidgetItem* parent = groups.value(link.sourcePath, nullptr);
        if (parent == nullptr) {
            parent = new QTreeWidgetItem(m_backlinkTree);
            parent->setText(0, noteTitleFromPath(link.sourcePath));
            parent->setData(0, Qt::UserRole, link.sourcePath);
            parent->setData(0, Qt::UserRole + 1, -1);
            parent->setToolTip(0, link.sourcePath);
            parent->setForeground(0, QBrush(m_colors.text));
            groups.insert(link.sourcePath, parent);
        }

        QString context = link.contextSnippet.simplified();
        if (context.isEmpty()) {
            context = link.lineNumber >= 0 ? QStringLiteral("第 %1 行").arg(link.lineNumber + 1)
                                           : QStringLiteral("引用");
        }
        auto* row = new QTreeWidgetItem(parent);
        row->setText(0, context);
        row->setData(0, Qt::UserRole, link.sourcePath);
        row->setData(0, Qt::UserRole + 1, link.lineNumber);
        row->setData(0, Qt::UserRole + 2, QString());
        row->setToolTip(0, link.lineNumber >= 0
                               ? QStringLiteral("%1:%2").arg(link.sourcePath).arg(link.lineNumber + 1)
                               : link.sourcePath);
        row->setForeground(0, QBrush(m_colors.muted));
        if (!link.anchor.isEmpty()) {
            row->setText(1, link.anchor);
            row->setForeground(1, QBrush(m_colors.muted));
        }
    }
    m_backlinkTree->expandAll();
}

void MainWindow::setGraphData(const GraphData& graphData)
{
    m_graphData = graphData;
    if (m_graphView) {
        m_graphView->setGraphData(graphData);
        m_graphView->setActiveNote(m_activeRelPath);
    }
}

void MainWindow::setSearchHits(const QVector<SearchHit>& hits)
{
    m_lastHits = hits;
    m_searchTree->clear();
    for (const SearchHit& hit : hits) {
        addSearchHitItem(hit);
    }
    if (hits.size() <= 3) {
        m_searchTree->expandAll();
    }
}

void MainWindow::addSearchHitItem(const SearchHit& hit)
{
    const QString query = m_searchEdit->text();

    auto* parent = new QTreeWidgetItem(m_searchTree);
    parent->setText(0, hit.title.isEmpty() ? noteTitleFromPath(hit.relPath) : hit.title);
    parent->setData(0, Qt::UserRole, hit.relPath);
    parent->setData(0, Qt::UserRole + 1, -1);
    parent->setToolTip(0, hit.relPath);

    const int total = hit.totalMatches > 0 ? hit.totalMatches : hit.matches.size();
    if (total > 0) {
        parent->setText(1, QString::number(total));
        parent->setForeground(1, QBrush(m_colors.muted));
        parent->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
    }

    if (hit.matches.isEmpty()) {
        // v1 fallback: a single snippet-only row that still jumps to the note.
        auto* child = new QTreeWidgetItem(parent);
        child->setData(0, Qt::UserRole, hit.relPath);
        child->setData(0, Qt::UserRole + 1, -1);
        child->setData(0, Qt::UserRole + 2, hit.snippet.simplified());
        child->setSizeHint(0, QSize(0, 20));
        m_searchTree->setItemWidget(
            child, 0, makeMatchLine(hit.snippet.simplified(), query, m_colors, m_searchTree));
        return;
    }

    for (const SearchMatchLine& match : hit.matches) {
        const QString lineText =
            match.lineText.isEmpty() ? hit.snippet.simplified() : match.lineText;
        auto* child = new QTreeWidgetItem(parent);
        child->setData(0, Qt::UserRole, hit.relPath);
        child->setData(0, Qt::UserRole + 1, match.lineNumber);
        child->setData(0, Qt::UserRole + 2,
                       match.length > 0 ? lineText.mid(match.column, match.length) : QString());
        child->setSizeHint(0, QSize(0, 20));
        m_searchTree->setItemWidget(
            child, 0, makeMatchLine(lineText, query, m_colors, m_searchTree));
    }
}

void MainWindow::refreshSearchTagChip()
{
    if (!m_tagChipRow) {
        return;
    }
    const QString tag = m_tagFilter.trimmed();
    m_tagChipRow->setVisible(!tag.isEmpty());
    if (m_tagChipLabel) {
        m_tagChipLabel->setText(QLatin1Char('#') + tag);
    }
}

void MainWindow::rebuildUnlinkedMentions()
{
    if (!m_unlinkedList) {
        return;
    }
    m_unlinkedList->clear();
    for (const UnlinkedMention& mention : m_unlinkedMentions) {
        auto* item = new QListWidgetItem(m_unlinkedList);
        item->setData(Qt::UserRole, mention.sourcePath);
        item->setData(Qt::UserRole + 1, mention.lineNumber);
        item->setData(Qt::UserRole + 2, mention.matchedTerm);
        item->setSizeHint(QSize(0, 24));

        QToolButton* linkButton = nullptr;
        QWidget* row = makeMentionEntry(mention, m_colors, &linkButton, m_unlinkedList);
        m_unlinkedList->setItemWidget(item, row);
        if (linkButton) {
            connect(linkButton, &QToolButton::clicked, this, [this, mention]() {
                emit linkUnlinkedMentionRequested(mention, noteTitleFromPath(m_activeRelPath));
            });
        }
    }

    if (m_unlinkedToggle) {
        m_unlinkedToggle->setText(m_unlinkedMentions.isEmpty()
                                      ? QStringLiteral("未链接提及")
                                      : QStringLiteral("未链接提及 %1")
                                            .arg(m_unlinkedMentions.size()));
    }
    setUnlinkedExpanded(m_unlinkedExpanded);
}

void MainWindow::setUnlinkedExpanded(bool expanded)
{
    m_unlinkedExpanded = expanded;
    if (m_unlinkedToggle) {
        const QSignalBlocker blocker(m_unlinkedToggle);
        m_unlinkedToggle->setChecked(expanded);
        m_unlinkedToggle->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
    }
    if (m_unlinkedList) {
        m_unlinkedList->setVisible(expanded && !m_unlinkedMentions.isEmpty());
    }
}

void MainWindow::setTagStats(const QVector<TagStat>& tags)
{
    m_lastTags = tags;
    m_tagList->clear();
    QVector<TagStat> sorted = tags;
    std::sort(sorted.begin(), sorted.end(), [](const TagStat& left, const TagStat& right) {
        if (left.noteCount != right.noteCount) {
            return left.noteCount > right.noteCount;
        }
        return QString::localeAwareCompare(left.tagName, right.tagName) < 0;
    });

    for (const TagStat& tag : sorted) {
        auto* item = new QListWidgetItem(m_tagList);
        item->setData(Qt::UserRole, tag.tagName);
        item->setSizeHint(QSize(0, 26));
        m_tagList->setItemWidget(item, makeTagEntry(tag.tagName, tag.noteCount, m_colors, m_tagList));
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

void MainWindow::applyAiConfigToWidgets()
{
    if (m_aiModeCombo) {
        const QSignalBlocker blocker(m_aiModeCombo);
        m_aiModeCombo->setCurrentIndex(
            m_aiConfig.backendType == AiBackendType::LocalCli ? 1 : 0);
    }
    if (m_aiAutoApplyBox) {
        const QSignalBlocker blocker(m_aiAutoApplyBox);
        m_aiAutoApplyBox->setChecked(m_aiConfig.autoApply);
    }
    if (m_aiModelBadge) {
        QString label;
        if (m_aiConfig.backendType == AiBackendType::LocalCli) {
            const QString exe = m_aiConfig.cliExecutable.trimmed();
            label = QStringLiteral("CLI: %1").arg(
                exe.isEmpty() ? QStringLiteral("claude") : QFileInfo(exe).completeBaseName());
        } else {
            QString model = m_aiConfig.apiModel.trimmed();
            if (const int slash = model.lastIndexOf(QLatin1Char('/')); slash >= 0) {
                model = model.mid(slash + 1);
            }
            label = model.isEmpty() ? QStringLiteral("未设模型") : model;
        }
        if (label.size() > 20) {
            label = label.left(20) + QStringLiteral("…");
        }
        m_aiModelBadge->setText(label);
    }
}

void MainWindow::refreshAiIcons()
{
    const QColor iconColor = m_colors.dark ? QColor(0x9a, 0x9a, 0x9f) : QColor(0x5f, 0x5f, 0x66);
    if (m_aiGearButton) {
        m_aiGearButton->setIcon(makeIcon(UiIcon::Settings, iconColor));
    }
    if (m_aiUndoButton) {
        m_aiUndoButton->setIcon(makeIcon(UiIcon::Undo, iconColor));
    }
    if (m_aiSendButton) {
        m_aiSendButton->setToolTip(m_aiBusy ? QStringLiteral("停止生成")
                                            : QStringLiteral("发送（Enter）"));
        m_aiSendButton->setIcon(
            makeIcon(m_aiBusy ? UiIcon::Stop : UiIcon::Send, QColor(0xff, 0xff, 0xff)));
    }
}

void MainWindow::openAiSettings()
{
    if (!m_aiSettingsDialog) {
        auto* dialog = new QDialog(this);
        dialog->setObjectName(QStringLiteral("AiSettingsDialog"));
        dialog->setWindowTitle(QStringLiteral("Claudian 设置"));
        dialog->setMinimumWidth(400);

        auto* layout = new QVBoxLayout(dialog);
        layout->setContentsMargins(14, 12, 14, 12);
        layout->setSpacing(10);

        auto* form = new QFormLayout();
        form->setContentsMargins(0, 0, 0, 0);
        form->setSpacing(8);
        form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);

        auto makeField = [dialog](const QString& placeholder, bool password) {
            auto* edit = new QLineEdit(dialog);
            edit->setPlaceholderText(placeholder);
            if (password) {
                edit->setEchoMode(QLineEdit::Password);
            }
            return edit;
        };
        m_aiSettingsModeCombo = new QComboBox(dialog);
        m_aiSettingsModeCombo->addItem(QStringLiteral("HTTP API（OpenAI 兼容）"),
                                       static_cast<int>(AiBackendType::HttpApi));
        m_aiSettingsModeCombo->addItem(QStringLiteral("本地 CLI（Claude / Codex）"),
                                       static_cast<int>(AiBackendType::LocalCli));
        m_aiBaseUrlEdit = makeField(QStringLiteral("https://api.openai.com/v1"), false);
        m_aiApiKeyEdit = makeField(QStringLiteral("sk-…"), true);
        m_aiModelEdit = makeField(QStringLiteral("gpt-4o-mini"), false);
        m_aiCliPathEdit = makeField(QStringLiteral("claude / codex"), false);
        m_aiArgsEdit = makeField(QStringLiteral("-p {prompt} 或 exec --skip-git-repo-check -"), false);

        auto* keyRow = new QWidget(dialog);
        auto* keyLayout = new QHBoxLayout(keyRow);
        keyLayout->setContentsMargins(0, 0, 0, 0);
        keyLayout->setSpacing(4);
        auto* toggleKeyBtn = new QToolButton(keyRow);
        toggleKeyBtn->setObjectName(QStringLiteral("AiActionDiscard"));
        toggleKeyBtn->setText(QStringLiteral("显示"));
        toggleKeyBtn->setCheckable(true);
        toggleKeyBtn->setFixedHeight(24);
        toggleKeyBtn->setCursor(Qt::PointingHandCursor);
        connect(toggleKeyBtn, &QToolButton::toggled, this, [this, toggleKeyBtn](bool show) {
            m_aiApiKeyEdit->setEchoMode(show ? QLineEdit::Normal : QLineEdit::Password);
            toggleKeyBtn->setText(show ? QStringLiteral("隐藏") : QStringLiteral("显示"));
        });
        keyLayout->addWidget(m_aiApiKeyEdit, 1);
        keyLayout->addWidget(toggleKeyBtn);

        auto* presetRow = new QWidget(dialog);
        auto* presetLayout = new QHBoxLayout(presetRow);
        presetLayout->setContentsMargins(0, 0, 0, 0);
        presetLayout->setSpacing(4);
        auto* claudePreset = new QToolButton(presetRow);
        claudePreset->setObjectName(QStringLiteral("AiChip"));
        claudePreset->setText(QStringLiteral("Claude CLI"));
        claudePreset->setFixedHeight(20);
        claudePreset->setCursor(Qt::PointingHandCursor);
        connect(claudePreset, &QToolButton::clicked, this, [this]() {
            m_aiSettingsModeCombo->setCurrentIndex(1);
            m_aiCliPathEdit->setText(QStringLiteral("claude"));
            m_aiArgsEdit->setText(QStringLiteral("-p {prompt}"));
        });
        auto* codexPreset = new QToolButton(presetRow);
        codexPreset->setObjectName(QStringLiteral("AiChip"));
        codexPreset->setText(QStringLiteral("Codex CLI"));
        codexPreset->setFixedHeight(20);
        codexPreset->setCursor(Qt::PointingHandCursor);
        connect(codexPreset, &QToolButton::clicked, this, [this]() {
            m_aiSettingsModeCombo->setCurrentIndex(1);
            m_aiCliPathEdit->setText(QStringLiteral("codex"));
            m_aiArgsEdit->setText(QStringLiteral("exec --skip-git-repo-check -"));
        });
        presetLayout->addWidget(claudePreset);
        presetLayout->addWidget(codexPreset);
        presetLayout->addStretch();

        form->addRow(QStringLiteral("后端模式"), m_aiSettingsModeCombo);
        form->addRow(QStringLiteral("Base URL"), m_aiBaseUrlEdit);
        form->addRow(QStringLiteral("API Key"), keyRow);
        form->addRow(QStringLiteral("Model"), m_aiModelEdit);
        form->addRow(QStringLiteral("CLI 路径"), m_aiCliPathEdit);
        form->addRow(QStringLiteral("参数模板"), m_aiArgsEdit);
        form->addRow(QString(), presetRow);
        layout->addLayout(form);

        m_aiTestStatusLabel = new QLabel(dialog);
        m_aiTestStatusLabel->setObjectName(QStringLiteral("AiTestStatus"));
        m_aiTestStatusLabel->setWordWrap(true);
        m_aiTestStatusLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
        m_aiTestStatusLabel->hide();
        layout->addWidget(m_aiTestStatusLabel);

        auto* buttonRow = new QHBoxLayout();
        buttonRow->setContentsMargins(0, 0, 0, 0);
        buttonRow->setSpacing(6);
        m_aiTestButton = new QToolButton(dialog);
        m_aiTestButton->setObjectName(QStringLiteral("AiActionDiscard"));
        m_aiTestButton->setText(QStringLiteral("测试连接"));
        m_aiTestButton->setFixedHeight(24);
        m_aiTestButton->setCursor(Qt::PointingHandCursor);
        buttonRow->addWidget(m_aiTestButton);
        buttonRow->addStretch();
        auto* cancelButton = new QToolButton(dialog);
        cancelButton->setObjectName(QStringLiteral("AiActionDiscard"));
        cancelButton->setText(QStringLiteral("取消"));
        cancelButton->setFixedHeight(24);
        cancelButton->setCursor(Qt::PointingHandCursor);
        auto* saveButton = new QToolButton(dialog);
        saveButton->setObjectName(QStringLiteral("AiActionApply"));
        saveButton->setText(QStringLiteral("保存"));
        saveButton->setFixedHeight(24);
        saveButton->setCursor(Qt::PointingHandCursor);
        buttonRow->addWidget(cancelButton);
        buttonRow->addWidget(saveButton);
        layout->addLayout(buttonRow);

        auto collectDraftConfig = [this]() {
            AiConfig draft = m_aiConfig;
            if (m_aiSettingsModeCombo) {
                draft.backendType = static_cast<AiBackendType>(
                    m_aiSettingsModeCombo->currentData().toInt());
            }
            draft.apiBaseUrl = m_aiBaseUrlEdit->text().trimmed();
            draft.apiKey = m_aiApiKeyEdit->text().trimmed();
            draft.apiModel = m_aiModelEdit->text().trimmed();
            draft.cliExecutable = m_aiCliPathEdit->text().trimmed();
            draft.cliArgsTemplate = m_aiArgsEdit->text().trimmed();
            return draft;
        };

        connect(m_aiTestButton, &QToolButton::clicked, this, [this, collectDraftConfig]() {
            m_aiTestButton->setEnabled(false);
            m_aiTestButton->setText(QStringLiteral("测试中…"));
            m_aiTestStatusLabel->setStyleSheet(
                QStringLiteral("color: %1;").arg(m_colors.muted.name()));
            m_aiTestStatusLabel->setText(QStringLiteral("正在测试连接…"));
            m_aiTestStatusLabel->show();
            emit aiTestConnectionRequested(collectDraftConfig());
        });
        connect(cancelButton, &QToolButton::clicked, dialog, &QDialog::reject);
        connect(saveButton, &QToolButton::clicked, this, [this, dialog, collectDraftConfig]() {
            m_aiConfig = collectDraftConfig();
            applyAiConfigToWidgets();
            emit aiConfigChanged(m_aiConfig);
            dialog->accept();
        });
        connect(dialog, &QDialog::finished, this, [this](int) {
            emit aiTestCancelRequested();
            if (m_aiTestButton) {
                m_aiTestButton->setEnabled(true);
                m_aiTestButton->setText(QStringLiteral("测试连接"));
            }
        });
        m_aiSettingsDialog = dialog;
    }

    if (m_aiSettingsModeCombo) {
        m_aiSettingsModeCombo->setCurrentIndex(
            m_aiConfig.backendType == AiBackendType::LocalCli ? 1 : 0);
    }
    m_aiBaseUrlEdit->setText(m_aiConfig.apiBaseUrl);
    m_aiApiKeyEdit->setText(m_aiConfig.apiKey);
    m_aiModelEdit->setText(m_aiConfig.apiModel);
    m_aiCliPathEdit->setText(m_aiConfig.cliExecutable);
    m_aiArgsEdit->setText(m_aiConfig.cliArgsTemplate);
    if (m_aiTestButton) {
        m_aiTestButton->setEnabled(true);
        m_aiTestButton->setText(QStringLiteral("测试连接"));
    }
    if (m_aiTestStatusLabel) {
        m_aiTestStatusLabel->clear();
        m_aiTestStatusLabel->hide();
    }
    m_aiSettingsDialog->exec();
}

void MainWindow::setAiTestResult(bool ok, const QString& message)
{
    if (m_aiTestButton) {
        m_aiTestButton->setEnabled(true);
        m_aiTestButton->setText(QStringLiteral("测试连接"));
    }
    if (!m_aiTestStatusLabel) {
        return;
    }
    const QString colorHex = ok
        ? (m_colors.dark ? QStringLiteral("#66bb6a") : QStringLiteral("#2e7d32"))
        : (m_colors.dark ? QStringLiteral("#ef5350") : QStringLiteral("#c62828"));
    m_aiTestStatusLabel->setStyleSheet(QStringLiteral("color: %1;").arg(colorHex));
    m_aiTestStatusLabel->setText(message);
    m_aiTestStatusLabel->show();
}

void MainWindow::scrollAiToBottom()
{
    if (!m_aiScroll) {
        return;
    }
    QScrollBar* bar = m_aiScroll->verticalScrollBar();
    bar->setValue(bar->maximum());
}

void MainWindow::appendUserBubble(const QString& text)
{
    if (!m_aiChatLayout) {
        return;
    }

    auto* row = new QWidget(m_aiChatBody);
    auto* rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    rowLayout->setSpacing(0);

    auto* bubble = new QFrame(row);
    bubble->setObjectName(QStringLiteral("AiUserBubble"));
    bubble->setMaximumWidth(216);
    auto* bubbleLayout = new QVBoxLayout(bubble);
    bubbleLayout->setContentsMargins(9, 6, 9, 6);
    bubbleLayout->setSpacing(0);

    auto* label = new QLabel(text, bubble);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    bubbleLayout->addWidget(label);

    rowLayout->addStretch();
    rowLayout->addWidget(bubble);
    m_aiChatLayout->insertWidget(m_aiChatLayout->count() - 1, row);
    scrollAiToBottom();
}

QFrame* MainWindow::ensureAiStreamBubbleWidget()
{
    if (m_aiStreamBubble) {
        return m_aiStreamBubble;
    }
    if (!m_aiChatLayout) {
        return nullptr;
    }

    auto* bubble = new QFrame(m_aiChatBody);
    bubble->setObjectName(QStringLiteral("AiAssistantBubble"));
    auto* bubbleLayout = new QVBoxLayout(bubble);
    bubbleLayout->setContentsMargins(9, 7, 9, 6);
    bubbleLayout->setSpacing(4);

    // Collapsible thinking block (hidden until reasoning tokens arrive)
    auto* thinkToggle = new QToolButton(bubble);
    thinkToggle->setObjectName(QStringLiteral("AiThinkToggle"));
    thinkToggle->setText(QStringLiteral("▸ 思考过程"));
    thinkToggle->setCheckable(true);
    thinkToggle->setChecked(false);
    thinkToggle->setCursor(Qt::PointingHandCursor);
    thinkToggle->hide();

    auto* thinkBody = new QLabel(bubble);
    thinkBody->setObjectName(QStringLiteral("AiThinkBody"));
    thinkBody->setWordWrap(true);
    thinkBody->setTextInteractionFlags(Qt::TextSelectableByMouse);
    thinkBody->hide();
    connect(thinkToggle, &QToolButton::toggled, this, [thinkToggle, thinkBody](bool open) {
        thinkToggle->setText(open ? QStringLiteral("▾ 思考过程") : QStringLiteral("▸ 思考过程"));
        thinkBody->setVisible(open);
    });

    auto* browser = new QTextBrowser(bubble);
    browser->setObjectName(QStringLiteral("AiBubbleBrowser"));
    browser->setFrameShape(QFrame::NoFrame);
    browser->setOpenLinks(false);
    browser->setOpenExternalLinks(false);
    browser->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    browser->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    browser->document()->setDocumentMargin(1);
    connect(browser, &QTextBrowser::anchorClicked, this, [this](const QUrl& url) {
        const QString s = url.scheme().toLower();
        if (s == QLatin1String("http") || s == QLatin1String("https")
            || s == QLatin1String("file")) {
            QDesktopServices::openUrl(url);
            return;
        }
        if (s == QLatin1String("wikilink") || s == QLatin1String("wikilink-dangling")) {
            QString target = url.host();
            if (!target.isEmpty()) {
                target = QUrl::fromAce(target.toUtf8(), QUrl::IgnoreIDNWhitelist);
            }
            target += url.path(QUrl::FullyDecoded);
            if (!target.trimmed().isEmpty()) {
                emit wikilinkClicked(target.trimmed());
            }
        }
    });

    auto* actionBar = new QHBoxLayout();
    actionBar->setContentsMargins(0, 2, 0, 0);
    actionBar->setSpacing(4);
    auto* copyBtn = new QToolButton(bubble);
    copyBtn->setObjectName(QStringLiteral("AiTinyAction"));
    copyBtn->setText(QStringLiteral("复制"));
    copyBtn->setCursor(Qt::PointingHandCursor);
    connect(copyBtn, &QToolButton::clicked, this, [bubble, copyBtn]() {
        const QString raw = bubble->property("rawMarkdown").toString();
        if (!raw.isEmpty()) {
            QApplication::clipboard()->setText(raw);
            copyBtn->setText(QStringLiteral("已复制"));
            QTimer::singleShot(1400, copyBtn, [copyBtn]() {
                copyBtn->setText(QStringLiteral("复制"));
            });
        }
    });

    auto* insertBtn = new QToolButton(bubble);
    insertBtn->setObjectName(QStringLiteral("AiTinyAction"));
    insertBtn->setText(QStringLiteral("插入笔记"));
    insertBtn->setCursor(Qt::PointingHandCursor);
    connect(insertBtn, &QToolButton::clicked, this, [this, bubble]() {
        NoteTab* tab = currentNoteTab();
        const QString clean = stripActionBlocksForDisplay(
            bubble->property("rawMarkdown").toString()).trimmed();
        if (tab && !clean.isEmpty()) {
            tab->insertTextAtCursor(clean + QStringLiteral("\n"));
        }
    });

    auto* regenBtn = new QToolButton(bubble);
    regenBtn->setObjectName(QStringLiteral("AiTinyAction"));
    regenBtn->setText(QStringLiteral("重新生成"));
    regenBtn->setCursor(Qt::PointingHandCursor);
    connect(regenBtn, &QToolButton::clicked, this, [this]() {
        if (!m_aiBusy) {
            emit aiRegenerateRequested();
        }
    });

    actionBar->addWidget(copyBtn);
    actionBar->addWidget(insertBtn);
    actionBar->addWidget(regenBtn);
    actionBar->addStretch();

    bubbleLayout->addWidget(thinkToggle);
    bubbleLayout->addWidget(thinkBody);
    bubbleLayout->addWidget(browser);
    bubbleLayout->addLayout(actionBar);

    bubble->setProperty("thinkToggle", QVariant::fromValue(static_cast<QObject*>(thinkToggle)));
    bubble->setProperty("thinkBody", QVariant::fromValue(static_cast<QObject*>(thinkBody)));
    bubble->setProperty("browser", QVariant::fromValue(static_cast<QObject*>(browser)));

    m_aiChatLayout->insertWidget(m_aiChatLayout->count() - 1, bubble);
    m_aiAssistantBubbles.push_back(bubble);
    m_aiStreamBubble = bubble;
    return bubble;
}

void MainWindow::renderAiAssistantBubbleContent(QFrame* bubble)
{
    if (!bubble) {
        return;
    }
    auto* browser = qobject_cast<QTextBrowser*>(
        bubble->property("browser").value<QObject*>());
    if (!browser) {
        return;
    }
    const QString raw = bubble->property("rawMarkdown").toString();
    const QString displayMd = stripActionBlocksForDisplay(raw);
    ThemeColors chatColors = m_colors;
    chatColors.editorBg = chatColors.surface;
    QString html = renderMarkdownToHtml(displayMd, QString(), chatColors);
    html.replace(QStringLiteral("font-size: 15px"), QStringLiteral("font-size: 12.5px"));
    html.replace(QStringLiteral("font-size:13.5px"), QStringLiteral("font-size:11.5px"));
    html.replace(QStringLiteral("font-size:22px"), QStringLiteral("font-size:15px"));
    html.replace(QStringLiteral("font-size:19px"), QStringLiteral("font-size:14px"));
    html.replace(QStringLiteral("line-height: 172%"), QStringLiteral("line-height: 158%"));
    html.replace(QStringLiteral("line-height:172%"), QStringLiteral("line-height:158%"));
    browser->setHtml(html);

    const int availW = m_aiScroll && m_aiScroll->viewport()
        ? qMax(150, m_aiScroll->viewport()->width() - 28)
        : qMax(150, browser->width());
    browser->document()->setTextWidth(availW);
    const int h = qMax(26, qCeil(browser->document()->size().height()) + 6);
    browser->setFixedHeight(h);
}

void MainWindow::resizeAiBubbles()
{
    for (QFrame* bubble : m_aiAssistantBubbles) {
        if (!bubble) {
            continue;
        }
        auto* browser = qobject_cast<QTextBrowser*>(
            bubble->property("browser").value<QObject*>());
        if (!browser || !m_aiScroll || !m_aiScroll->viewport()) {
            continue;
        }
        const int availW = qMax(150, m_aiScroll->viewport()->width() - 28);
        browser->document()->setTextWidth(availW);
        const int h = qMax(26, qCeil(browser->document()->size().height()) + 6);
        if (browser->height() != h) {
            browser->setFixedHeight(h);
        }
    }
}

void MainWindow::setAiBusy(bool busy)
{
    m_aiBusy = busy;
    if (!busy) {
        m_aiStreamBubble = nullptr;
        m_aiStreamText.clear();
        m_aiStreamThinking.clear();
    }
    refreshAiIcons();
}

void MainWindow::sendAiInput()
{
    if (!m_aiInput) {
        return;
    }
    if (m_aiBusy) {
        emit aiCancelRequested();
        m_aiStatusLabel->setText(QStringLiteral("已停止"));
        setAiBusy(false);
        return;
    }

    const QString prompt = m_aiInput->toPlainText().trimmed();
    if (prompt.isEmpty()) {
        return;
    }

    closeAiPopup();
    appendUserBubble(prompt);
    m_aiInput->clear();
    m_aiStreamBubble = nullptr;
    m_aiStreamText.clear();
    m_aiStreamThinking.clear();
    m_aiStatusLabel->setText(QStringLiteral("正在思考…"));
    setAiBusy(true);

    const bool includeLinked = m_aiLinkedBox && m_aiLinkedBox->isChecked();
    if (!m_aiExtraRelPaths.isEmpty()) {
        emit aiSendWithContextRequested(prompt, includeLinked, m_aiExtraRelPaths);
    } else {
        emit aiSendRequested(prompt, includeLinked);
    }
}

void MainWindow::addAiActionCard(const AiFileAction& action)
{
    addAiActionCardWithDiff(action, QString());
}

void MainWindow::addAiActionCardWithDiff(const AiFileAction& action, const QString& existingContent)
{
    if (!m_aiChatLayout) {
        return;
    }

    QString typeText;
    switch (action.type) {
    case AiActionType::ReplaceNote:
        typeText = QStringLiteral("覆写");
        break;
    case AiActionType::AppendNote:
        typeText = QStringLiteral("追加");
        break;
    case AiActionType::InsertLinks:
        typeText = QStringLiteral("双链");
        break;
    case AiActionType::CreateNote:
    default:
        typeText = QStringLiteral("新建");
        break;
    }

    auto* card = new QFrame(m_aiChatBody);
    card->setObjectName(QStringLiteral("AiActionCard"));
    auto* cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(9, 7, 9, 7);
    cardLayout->setSpacing(5);

    auto* headRow = new QHBoxLayout();
    headRow->setContentsMargins(0, 0, 0, 0);
    headRow->setSpacing(6);
    auto* badge = new QLabel(typeText, card);
    badge->setObjectName(QStringLiteral("AiActionBadge"));
    auto* path = new QLabel(action.targetRelPath, card);
    path->setObjectName(QStringLiteral("AiActionPath"));
    path->setWordWrap(true);
    path->setToolTip(action.targetRelPath);
    path->setTextInteractionFlags(Qt::TextSelectableByMouse);
    headRow->addWidget(badge, 0, Qt::AlignTop);
    headRow->addWidget(path, 1);
    cardLayout->addLayout(headRow);

    const QString description = action.description.trimmed();
    if (!description.isEmpty()) {
        auto* desc = new QLabel(description, card);
        desc->setObjectName(QStringLiteral("AiActionDesc"));
        desc->setWordWrap(true);
        cardLayout->addWidget(desc);
    }

    auto* diffView = new QPlainTextEdit(card);
    diffView->setObjectName(QStringLiteral("AiDiffView"));
    diffView->setReadOnly(true);
    diffView->setPlainText(buildUnifiedPreviewDiff(existingContent, action.content, action.type));
    diffView->setFixedHeight(112);
    diffView->hide();
    cardLayout->addWidget(diffView);

    auto* actionRow = new QHBoxLayout();
    actionRow->setContentsMargins(0, 0, 0, 0);
    actionRow->setSpacing(5);
    auto* diffBtn = new QToolButton(card);
    diffBtn->setObjectName(QStringLiteral("AiTinyAction"));
    diffBtn->setText(QStringLiteral("预览改动 ▾"));
    diffBtn->setCheckable(true);
    diffBtn->setCursor(Qt::PointingHandCursor);
    connect(diffBtn, &QToolButton::toggled, this, [diffBtn, diffView](bool open) {
        diffView->setVisible(open);
        diffBtn->setText(open ? QStringLiteral("收起改动 ▴") : QStringLiteral("预览改动 ▾"));
    });

    auto* applyButton = new QToolButton(card);
    applyButton->setObjectName(QStringLiteral("AiActionApply"));
    applyButton->setText(QStringLiteral("应用"));
    applyButton->setFixedHeight(22);
    applyButton->setCursor(Qt::PointingHandCursor);
    auto* discardButton = new QToolButton(card);
    discardButton->setObjectName(QStringLiteral("AiActionDiscard"));
    discardButton->setText(QStringLiteral("放弃"));
    discardButton->setFixedHeight(22);
    discardButton->setCursor(Qt::PointingHandCursor);

    connect(applyButton, &QToolButton::clicked, this,
            [this, action, applyButton, discardButton, badge]() {
                emit aiActionApplyRequested(action);
                applyButton->setText(QStringLiteral("已应用"));
                applyButton->setEnabled(false);
                discardButton->hide();
                badge->setText(QStringLiteral("完成"));
            });
    connect(discardButton, &QToolButton::clicked, this, [card]() {
        card->deleteLater();
    });

    actionRow->addWidget(diffBtn);
    actionRow->addStretch();
    actionRow->addWidget(discardButton);
    actionRow->addWidget(applyButton);
    cardLayout->addLayout(actionRow);

    m_aiChatLayout->insertWidget(m_aiChatLayout->count() - 1, card);
    scrollAiToBottom();
}

void MainWindow::setAiConfig(const AiConfig& config)
{
    m_aiConfig = config;
    applyAiConfigToWidgets();
}

void MainWindow::showAiActions(const QVector<AiFileAction>& actions)
{
    for (const AiFileAction& action : actions) {
        addAiActionCard(action);
    }
    if (!actions.isEmpty() && m_aiStatusLabel) {
        m_aiStatusLabel->setText(QStringLiteral("%1 个动作待确认").arg(actions.size()));
    }
}

void MainWindow::showAiActionDiff(const AiFileAction& action, const QString& existingContent)
{
    addAiActionCardWithDiff(action, existingContent);
    if (m_aiStatusLabel) {
        m_aiStatusLabel->setText(QStringLiteral("待确认"));
    }
}

void MainWindow::appendAiThinkingChunk(const QString& delta)
{
    if (!m_aiChatLayout || delta.isEmpty()) {
        return;
    }
    QFrame* bubble = ensureAiStreamBubbleWidget();
    if (!bubble) {
        return;
    }
    m_aiStreamThinking += delta;
    auto* thinkToggle = qobject_cast<QToolButton*>(
        bubble->property("thinkToggle").value<QObject*>());
    auto* thinkBody = qobject_cast<QLabel*>(
        bubble->property("thinkBody").value<QObject*>());
    if (thinkToggle && thinkBody) {
        thinkToggle->show();
        thinkBody->setText(m_aiStreamThinking);
    }
    scrollAiToBottom();
}

void MainWindow::appendAiChunk(const QString& delta)
{
    if (!m_aiChatLayout || delta.isEmpty()) {
        return;
    }
    QFrame* bubble = ensureAiStreamBubbleWidget();
    if (!bubble) {
        return;
    }
    m_aiStreamText += delta;
    bubble->setProperty("rawMarkdown", m_aiStreamText);
    renderAiAssistantBubbleContent(bubble);
    scrollAiToBottom();
}

void MainWindow::setAiStatus(const QString& status)
{
    if (m_aiStatusLabel) {
        m_aiStatusLabel->setText(status);
    }
    if (!status.startsWith(QStringLiteral("正在"))) {
        setAiBusy(false);
    }
}

void MainWindow::clearAiMessages()
{
    m_aiStreamBubble = nullptr;
    m_aiStreamText.clear();
    m_aiStreamThinking.clear();
    m_aiAssistantBubbles.clear();
    if (!m_aiChatLayout) {
        return;
    }
    while (m_aiChatLayout->count() > 1) {
        QLayoutItem* item = m_aiChatLayout->takeAt(0);
        if (item) {
            if (QWidget* w = item->widget()) {
                w->deleteLater();
            }
            delete item;
        }
    }
}

void MainWindow::setAiConversationList(const QVector<QPair<QString, QString>>& sessions,
                                       const QString& activeSessionId)
{
    m_aiSessions = sessions;
    m_aiActiveSessionId = activeSessionId;
}

void MainWindow::loadAiConversationMessages(const QVector<AiMessage>& messages)
{
    clearAiMessages();
    for (const AiMessage& msg : messages) {
        if (msg.role == QLatin1String("user")) {
            appendUserBubble(msg.content);
        } else if (msg.role == QLatin1String("assistant")) {
            m_aiStreamBubble = nullptr;
            QFrame* bubble = ensureAiStreamBubbleWidget();
            if (bubble) {
                bubble->setProperty("rawMarkdown", msg.content);
                renderAiAssistantBubbleContent(bubble);
            }
            m_aiStreamBubble = nullptr;
        }
    }
    if (m_aiStatusLabel) {
        m_aiStatusLabel->setText(QStringLiteral("就绪"));
    }
    scrollAiToBottom();
}

void MainWindow::setAiUndoDepth(int count)
{
    m_aiUndoDepth = qMax(0, count);
    if (m_aiUndoButton) {
        m_aiUndoButton->setToolTip(
            m_aiUndoDepth > 0
                ? QStringLiteral("撤销上次 AI 修改（可撤销 %1 步）").arg(m_aiUndoDepth)
                : QStringLiteral("撤销上次 AI 修改"));
    }
}

void MainWindow::rebuildAiContextPills()
{
    if (!m_aiContextBar) {
        return;
    }
    QLayout* lay = m_aiContextBar->layout();
    while (QLayoutItem* item = lay->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->deleteLater();
        }
        delete item;
    }

    auto makePill = [this](const QString& text, bool active, const QString& remPath) {
        auto* pill = new QFrame(m_aiContextBar);
        pill->setObjectName(QStringLiteral("AiContextPill"));
        pill->setProperty("active", active);
        auto* pl = new QHBoxLayout(pill);
        pl->setContentsMargins(6, 2, remPath.isEmpty() ? 6 : 3, 2);
        pl->setSpacing(2);
        auto* lbl = new QLabel(text, pill);
        lbl->setObjectName(QStringLiteral("AiContextPillText"));
        pl->addWidget(lbl);
        if (!remPath.isEmpty()) {
            auto* x = new QToolButton(pill);
            x->setObjectName(QStringLiteral("AiContextPillClose"));
            x->setText(QStringLiteral("×"));
            x->setCursor(Qt::PointingHandCursor);
            connect(x, &QToolButton::clicked, this, [this, remPath]() {
                m_aiExtraRelPaths.removeAll(remPath);
                rebuildAiContextPills();
            });
            pl->addWidget(x);
        }
        return pill;
    };

    const QString activeTitle = m_activeRelPath.isEmpty()
        ? QStringLiteral("无打开笔记")
        : noteTitleFromPath(m_activeRelPath);
    lay->addWidget(makePill(
        QStringLiteral("当前: %1").arg(activeTitle.left(10)),
        !m_activeRelPath.isEmpty(),
        QString()));

    for (const QString& extra : m_aiExtraRelPaths) {
        lay->addWidget(makePill(
            noteTitleFromPath(extra).left(10),
            true,
            extra));
    }

    auto* addRefBtn = new QToolButton(m_aiContextBar);
    addRefBtn->setObjectName(QStringLiteral("AiTinyAction"));
    addRefBtn->setText(QStringLiteral("+ @引用"));
    addRefBtn->setCursor(Qt::PointingHandCursor);
    connect(addRefBtn, &QToolButton::clicked, this, [this]() {
        if (!m_aiInput) {
            return;
        }
        m_aiInput->insertPlainText(QStringLiteral("@"));
        m_aiInput->setFocus();
    });
    lay->addWidget(addRefBtn);
    qobject_cast<QHBoxLayout*>(lay)->addStretch();
}

void MainWindow::addAiMentionNote(const QString& relPath)
{
    if (relPath.trimmed().isEmpty() || relPath == m_activeRelPath
        || m_aiExtraRelPaths.contains(relPath)) {
        return;
    }
    m_aiExtraRelPaths.push_back(relPath);
    rebuildAiContextPills();
}

void MainWindow::maybeShowAiInputPopup()
{
    if (!m_aiInput || !m_aiPopupCard || !m_aiPopupList) {
        return;
    }
    const QString plain = m_aiInput->toPlainText();
    const int pos = qMin(m_aiInput->textCursor().position(), plain.size());
    const QString before = plain.left(pos);

    m_aiPopupList->clear();
    m_aiPopupValues.clear();

    // 1. Slash command popup when input begins with '/' on first line
    if (before.startsWith(QLatin1Char('/')) && !before.contains(QLatin1Char('\n'))) {
        m_aiPopupSlashMode = true;
        const QString filter = before.mid(1).trimmed();
        const QVector<QPair<QString, QString>> commands = {
            {QStringLiteral("/总结 — 总结当前笔记要点"),
             QStringLiteral("请用结构化要点总结当前笔记的核心结论与待办。")},
            {QStringLiteral("/润色 — 优化语言与排版"),
             QStringLiteral("请润色当前笔记的逻辑与表达，并直接给出修改后的动作卡片。")},
            {QStringLiteral("/双链 — 推荐关联笔记双链"),
             QStringLiteral("请分析当前笔记并推荐可以插入的 [[双链]]。")},
            {QStringLiteral("/大纲 — 生成结构化大纲"),
             QStringLiteral("请为当前笔记生成一个清晰的三级结构化大纲。")},
            {QStringLiteral("/表格 — 整理为对比表格"),
             QStringLiteral("请把当前笔记中的核心概念整理为 Markdown 对比表格。")},
            {QStringLiteral("/翻译 — 翻译为学术英文"),
             QStringLiteral("请将当前笔记内容准确翻译为地道学术英文。")},
        };
        for (const auto& cmd : commands) {
            if (!filter.isEmpty() && !cmd.first.contains(filter, Qt::CaseInsensitive)) {
                continue;
            }
            m_aiPopupList->addItem(cmd.first);
            m_aiPopupValues.push_back(cmd.second);
        }
    } else {
        // 2. @mention note popup
        m_aiPopupSlashMode = false;
        const int atPos = before.lastIndexOf(QLatin1Char('@'));
        if (atPos < 0 || (atPos > 0 && !before.at(atPos - 1).isSpace())) {
            closeAiPopup();
            return;
        }
        const QString needle = before.mid(atPos + 1);
        if (needle.contains(QLatin1Char('\n')) || needle.contains(QLatin1Char(' '))) {
            closeAiPopup();
            return;
        }
        QVector<QPair<int, NoteMeta>> scored;
        for (const NoteMeta& meta : m_allNotes) {
            const QString title = meta.title.isEmpty() ? noteTitleFromPath(meta.relPath) : meta.title;
            const int sc = needle.isEmpty() ? 100 : fuzzyScore(needle, title + QLatin1Char(' ') + meta.relPath);
            if (sc >= 0) {
                scored.push_back({sc, meta});
            }
        }
        std::sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) {
            return a.first > b.first;
        });
        const int limit = qMin(8, scored.size());
        for (int i = 0; i < limit; ++i) {
            const NoteMeta& m = scored.at(i).second;
            const QString t = m.title.isEmpty() ? noteTitleFromPath(m.relPath) : m.title;
            m_aiPopupList->addItem(QStringLiteral("%1  (%2)").arg(t, m.relPath));
            m_aiPopupValues.push_back(m.relPath);
        }
    }

    if (m_aiPopupList->count() == 0) {
        closeAiPopup();
        return;
    }
    m_aiPopupList->setCurrentRow(0);
    const int rowH = 24;
    const int h = qMin(196, m_aiPopupList->count() * rowH + 10);
    const int w = qMax(230, m_aiComposerFrame ? m_aiComposerFrame->width() : 240);
    m_aiPopupCard->setFixedSize(w, h);
    if (m_aiComposerFrame) {
        const QPoint topLeft = m_aiComposerFrame->mapToGlobal(QPoint(0, -h - 4));
        m_aiPopupCard->move(topLeft);
    }
    m_aiPopupCard->show();
}

void MainWindow::acceptAiPopupItem()
{
    if (!m_aiPopupList || !m_aiInput) {
        return;
    }
    const int row = m_aiPopupList->currentRow();
    if (row < 0 || row >= m_aiPopupValues.size()) {
        closeAiPopup();
        return;
    }
    const QString value = m_aiPopupValues.at(row);
    if (m_aiPopupSlashMode) {
        m_aiInput->setPlainText(value);
        QTextCursor c = m_aiInput->textCursor();
        c.movePosition(QTextCursor::End);
        m_aiInput->setTextCursor(c);
    } else {
        const QString plain = m_aiInput->toPlainText();
        const int pos = qMin(m_aiInput->textCursor().position(), plain.size());
        const int atPos = plain.left(pos).lastIndexOf(QLatin1Char('@'));
        if (atPos >= 0) {
            QTextCursor c = m_aiInput->textCursor();
            c.setPosition(atPos);
            c.setPosition(pos, QTextCursor::KeepAnchor);
            c.insertText(QStringLiteral("[[%1]] ").arg(noteTitleFromPath(value)));
            m_aiInput->setTextCursor(c);
        }
        addAiMentionNote(value);
    }
    closeAiPopup();
}

void MainWindow::closeAiPopup()
{
    if (m_aiPopupCard) {
        m_aiPopupCard->hide();
    }
}

// ---------------------------------------------------------------- v2.0 slots

void MainWindow::openNoteAtLine(const QString& relPath,
                                int lineNumber,
                                const QString& highlightTerm)
{
    if (relPath.isEmpty()) {
        return;
    }
    NoteTab* tab = noteTabAt(relPath);
    if (tab == nullptr) {
        // Ask the controller to open it, then jump inside the fresh tab.
        emit noteSelected(relPath);
        tab = noteTabAt(relPath);
    }
    if (tab == nullptr) {
        return;
    }
    m_centerTabs->setCurrentWidget(tab);
    tab->goToLine(lineNumber, highlightTerm);
}

void MainWindow::jumpToLine(const QString& relPath, int lineNumber, const QString& term)
{
    if (relPath.isEmpty()) {
        return;
    }
    emit noteLineSelected(relPath, lineNumber, term);
    openNoteAtLine(relPath, lineNumber, term);
}

void MainWindow::setLivePreviewMarkdown(const QString& relPath, const QString& previewMarkdown)
{
    if (NoteTab* tab = noteTabAt(relPath)) {
        tab->setLivePreviewMarkdown(previewMarkdown);
    }
}

void MainWindow::setHoverPreviewData(const HoverPreviewData& data)
{
    for (int i = 0; i < m_centerTabs->count(); ++i) {
        if (auto* tab = qobject_cast<NoteTab*>(m_centerTabs->widget(i))) {
            tab->setHoverPreviewData(data);
        }
    }
}

void MainWindow::setUnlinkedMentions(const QString& relPath,
                                     const QVector<UnlinkedMention>& mentions)
{
    if (!relPath.isEmpty() && !m_activeRelPath.isEmpty() && relPath != m_activeRelPath) {
        return;
    }
    m_unlinkedMentions = mentions;
    rebuildUnlinkedMentions();
}

void MainWindow::setNoteHeadings(const QString& targetTitle, const QStringList& headings)
{
    for (int i = 0; i < m_centerTabs->count(); ++i) {
        if (auto* tab = qobject_cast<NoteTab*>(m_centerTabs->widget(i))) {
            tab->setHeadings(targetTitle, headings);
        }
    }
}

void MainWindow::setGraphLoading(bool loading)
{
    m_graphLoading = loading;
    if (m_graphView) {
        m_graphView->setLoading(loading);
    }
}

void MainWindow::refreshCompletionData()
{
    m_knownNoteTitles.clear();
    m_completionItems.clear();

    QSet<QString> seenTitles;
    for (const NoteMeta& note : m_allNotes) {
        const QString title = note.title.isEmpty() ? noteTitleFromPath(note.relPath) : note.title;
        m_knownNoteTitles.insert(title);
        m_knownNoteTitles.insert(note.relPath);
        if (!seenTitles.contains(title)) {
            seenTitles.insert(title);
            m_completionItems.append(CompletionItem{title, title, note.relPath});
        }
        for (const QString& alias : note.aliases) {
            const QString trimmed = alias.trimmed();
            if (trimmed.isEmpty()) {
                continue;
            }
            m_knownNoteTitles.insert(trimmed);
            m_completionItems.append(CompletionItem{
                QStringLiteral("%1  ·  %2").arg(trimmed, title), title, note.relPath});
        }
    }
}

void MainWindow::syncTabCompletion(NoteTab* tab) const
{
    if (tab == nullptr) {
        return;
    }
    tab->setNoteTitles(m_knownNoteTitles);
    tab->setCompletionItems(m_completionItems);
}

} // namespace miniobsidian
