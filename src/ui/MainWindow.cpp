#include "ui/MainWindow.h"

#include "ui/AiSessionsPanel.h"
#include "ui/BaseViewWidget.h"
#include "ui/FuzzyMatch.h"
#include "ui/GraphView.h"
#include "ui/Icons.h"
#include "ui/JournalCalendarWidget.h"
#include "ui/MarkdownRenderer.h"
#include "ui/NoteTab.h"
#include "ui/OutlinePanel.h"
#include "ui/ThemeManager.h"
#include "ui/WorkspaceArea.h"
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
#include "ui/WebNoteEditor.h"
#include <QWebEngineSettings>
#include <QWebEngineView>
#endif

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QBrush>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDate>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QDropEvent>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMenu>
#include <QMessageBox>
#include <QPair>
#include <QPlainTextEdit>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSize>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextBrowser>
#include <QTextDocument>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>
#include <QtMath>
#include <algorithm>
#include <functional>

namespace miniobsidian {

namespace {

class VaultFileTree final : public QTreeWidget {
public:
    using MoveNoteFn = std::function<void(const QString& oldRelPath, const QString& targetFolder)>;
    using MoveFolderFn = std::function<void(const QString& oldFolder, const QString& newFolder)>;

    explicit VaultFileTree(QWidget* parent = nullptr)
        : QTreeWidget(parent)
    {
        setDragEnabled(true);
        setAcceptDrops(true);
        setDropIndicatorShown(true);
        setDragDropMode(QAbstractItemView::InternalMove);
        setDefaultDropAction(Qt::MoveAction);
    }

    void setMoveHandlers(MoveNoteFn onMoveNote, MoveFolderFn onMoveFolder)
    {
        m_onMoveNote = std::move(onMoveNote);
        m_onMoveFolder = std::move(onMoveFolder);
    }

protected:
    void dropEvent(QDropEvent* event) override
    {
        QTreeWidgetItem* dragged = currentItem();
        if (!dragged) {
            event->ignore();
            return;
        }
        QTreeWidgetItem* target = itemAt(event->position().toPoint());
        QString targetFolder;
        if (target != nullptr) {
            const QString tFolder = target->data(0, Qt::UserRole + 1).toString();
            const QString tRel = target->data(0, Qt::UserRole).toString();
            if (tRel.isEmpty() && !tFolder.isEmpty()) {
                targetFolder = tFolder;
            } else if (target->parent() != nullptr) {
                targetFolder = target->parent()->data(0, Qt::UserRole + 1).toString();
            }
        }

        const QString draggedRel = dragged->data(0, Qt::UserRole).toString();
        const bool isAttachment = dragged->data(0, Qt::UserRole + 2).toBool();
        const QString draggedFolder = dragged->data(0, Qt::UserRole + 1).toString();

        if (!draggedRel.isEmpty() && !isAttachment && m_onMoveNote) {
            const QString fileName = QFileInfo(draggedRel).fileName();
            const QString expectedRel = targetFolder.isEmpty()
                ? fileName
                : (targetFolder + QLatin1Char('/') + fileName);
            if (expectedRel != draggedRel) {
                m_onMoveNote(draggedRel, targetFolder);
            }
        } else if (draggedRel.isEmpty() && !draggedFolder.isEmpty() && m_onMoveFolder) {
            const QString base = QFileInfo(draggedFolder).fileName();
            const QString nextFolder = targetFolder.isEmpty()
                ? base
                : (targetFolder + QLatin1Char('/') + base);
            if (nextFolder != draggedFolder
                && !nextFolder.startsWith(draggedFolder + QLatin1Char('/'))) {
                m_onMoveFolder(draggedFolder, nextFolder);
            }
        }
        event->ignore();
    }

private:
    MoveNoteFn m_onMoveNote;
    MoveFolderFn m_onMoveFolder;
};

const char* kStyleTemplatePart1 = R"(
QMainWindow, QWidget {
    background-color: @editor@;
    color: @text@;
    font-family: "iA Writer Quattro S", "HarmonyOS Sans SC", "Noto Sans SC", "Microsoft YaHei UI", "Segoe UI", sans-serif;
    font-size: 13px;
}
QLabel { background: transparent; }
#RibbonBar { background-color: @ribbon@; border-right: 1px solid @border@; }
#RibbonButton, #IconButton, #LeftTabBtn, #RightTabBtn, #TabCornerBtn {
    background: transparent;
    border: none;
    border-radius: 6px;
}
#RibbonButton:hover, #IconButton:hover, #LeftTabBtn:hover, #RightTabBtn:hover, #TabCornerBtn:hover {
    background-color: @hover@;
}
#RibbonButton:checked, #LeftTabBtn:checked, #RightTabBtn:checked {
    background-color: @selected@;
}
#SidePanel { background-color: @panel@; border-right: 1px solid @border@; }
#RightPanel, #RightTopPane, #RightBottomPane { background-color: @panel@; }
#RightPanel { border-left: 1px solid @border@; }
#LeftTabBar, #RightTopBar, #RightBottomBar {
    background-color: @panel@;
    border-bottom: 1px solid @border@;
}
#VaultFooter {
    background-color: @panel@;
    border-top: 1px solid @border@;
}
QToolButton#VaultButton {
    background: transparent;
    border: none;
    border-radius: 5px;
    color: @title@;
    font-size: 12px;
    font-weight: 600;
    padding: 4px 8px;
    text-align: left;
}
QToolButton#VaultButton:hover { background-color: @hover@; }
#VaultTitle { color: @title@; font-size: 12px; font-weight: 600; }
#SectionLabel { color: @muted@; font-size: 11px; letter-spacing: 1px; }
#EmptyHint { color: @muted@; font-size: 13px; }
#CalendarPlaceholder {
    background-color: @surface@;
    border: 1px solid @border@;
    border-radius: 8px;
}
#CalendarPlaceholderTitle { color: @title@; font-size: 14px; font-weight: 600; }
QToolButton#CalPillButton {
    background-color: @surface@;
    border: 1px solid @border@;
    border-radius: 6px;
    color: @text@;
    font-size: 11.5px;
    padding: 3px 10px;
}
QToolButton#CalPillButton:hover { background-color: @hover@; border-color: @link@; }
QToolButton#CalNavButton {
    background: transparent;
    border: none;
    border-radius: 4px;
    color: @muted@;
    font-size: 13px;
}
QToolButton#CalNavButton:hover { background-color: @hover@; color: @text@; }
QLabel#CalMonthLabel { color: @title@; font-size: 13px; font-weight: 600; }
QLabel#CalWeekdayLabel { color: @muted@; font-size: 10.5px; padding: 2px 0; }
QToolButton#CalWeekButton {
    background: transparent;
    border: none;
    border-radius: 4px;
    color: @title@;
    font-size: 11px;
    font-weight: 600;
    padding: 0 4px;
}
QToolButton#CalWeekButton:hover { background-color: @hover@; color: @link@; }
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
QLineEdit#OutlineSearchInput {
    background-color: @editor@;
    border: 1px solid @border@;
    border-radius: 6px;
    padding: 3px 9px;
    color: @text@;
    font-size: 12px;
    selection-background-color: @selection@;
}
QLineEdit#SearchInput:focus, QLineEdit#QuickSwitcherInput:focus, QLineEdit#OutlineSearchInput:focus {
    border-color: @link@;
}
#WorkspaceArea, QTabWidget#CenterTabs, QTabWidget#SecondaryTabs {
    background-color: @panel@;
}
QTabWidget::pane {
    border: none;
    background-color: @editor@;
}
QTabWidget::tab-bar {
    left: 6px;
}
QTabBar::tab {
    background: transparent;
    color: @muted@;
    padding: 5px 10px;
    margin-top: 4px;
    margin-right: 2px;
    border: 1px solid transparent;
    border-bottom: none;
    border-top-left-radius: 6px;
    border-top-right-radius: 6px;
}
QTabBar::tab:hover {
    color: @text@;
    background-color: @hover@;
}
QTabBar::tab:selected {
    background-color: @editor@;
    color: @title@;
    border-color: @border@;
}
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
#AiStatus, #StatusLabel, #StatusPropsLabel, #StatusSyncLabel {
    color: @muted@;
    font-size: 11px;
    padding: 0 4px;
}
QToolButton#StatusBacklinksButton {
    background: transparent;
    border: none;
    border-radius: 4px;
    color: @muted@;
    font-size: 11px;
    padding: 1px 6px;
}
QToolButton#StatusBacklinksButton:hover {
    background-color: @hover@;
    color: @text@;
}
#AiTopBar { background: transparent; }
QComboBox#AiModeCombo, QComboBox#AiApprovalCombo {
    background-color: @surface@;
    border: 1px solid @border@;
    border-radius: 5px;
    padding: 1px 6px;
    color: @text@;
    font-size: 11px;
}
QComboBox#AiModeCombo::drop-down, QComboBox#AiApprovalCombo::drop-down { width: 0px; border: none; }
QComboBox#AiModeCombo QAbstractItemView, QComboBox#AiApprovalCombo QAbstractItemView {
    background-color: @menuBg@;
    border: 1px solid @border@;
    color: @text@;
    selection-background-color: @hover@;
    outline: 0;
}
)";

const char* kStyleTemplatePart2 = R"(
#AiSessionsRail {
    background-color: @panel@;
    border-left: 1px solid @border@;
}
QToolButton#AiRailActionBtn {
    background: transparent;
    border: none;
    border-radius: 5px;
    color: @text@;
    font-size: 11.5px;
    padding: 2px 6px;
    text-align: left;
}
QToolButton#AiRailActionBtn:hover { background-color: @hover@; }
QToolButton#AiRailActionBtn:checked { background-color: @selected@; color: @title@; }
QLineEdit#AiSessionSearchInput {
    background-color: @editor@;
    border: 1px solid @border@;
    border-radius: 5px;
    padding: 2px 6px;
    color: @text@;
    font-size: 11px;
}
QLabel#AiSessionGroupLabel {
    color: @muted@;
    font-size: 10px;
    font-weight: 600;
    letter-spacing: 0.8px;
}
QListWidget#AiSessionList { background: transparent; border: none; outline: 0; font-size: 11.5px; }
QListWidget#AiSessionList::item { padding: 3px 5px; border-radius: 4px; color: @text@; }
QListWidget#AiSessionList::item:hover { background-color: @hover@; }
QListWidget#AiSessionList::item:selected { background-color: @selected@; color: @title@; }
QLabel#AiMetricLabel { color: @muted@; font-size: 10.5px; padding-right: 2px; }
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
QScrollBar:vertical { background: transparent; width: 7px; margin: 0; }
QScrollBar::handle:vertical { background: @scroll@; min-height: 24px; border-radius: 3px; }
QScrollBar::handle:vertical:hover { background: @muted@; }
QScrollBar:horizontal { background: transparent; height: 7px; margin: 0; }
QScrollBar::handle:horizontal { background: @scroll@; min-width: 24px; border-radius: 3px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
)";

QColor blendColor(const QColor& a, const QColor& b, qreal t)
{
    const qreal k = qBound<qreal>(0.0, t, 1.0);
    return QColor::fromRgbF(a.redF() * (1.0 - k) + b.redF() * k,
                            a.greenF() * (1.0 - k) + b.greenF() * k,
                            a.blueF() * (1.0 - k) + b.blueF() * k);
}

QString highlightQuery(const QString& text, const QString& query, const ThemeColors& colors)
{
    const QString trimmed = query.trimmed();
    if (trimmed.isEmpty() || text.isEmpty()) {
        return text.toHtmlEscaped();
    }

    QStringList needles;
    static const QRegularExpression tokenRe(QStringLiteral(R"((?:[^"\s]+|"[^"]*")+)"));
    auto it = tokenRe.globalMatch(trimmed);
    while (it.hasNext()) {
        QString tok = it.next().captured().trimmed();
        if (tok.startsWith(QLatin1Char('-'))
            || tok.startsWith(QStringLiteral("tag:"), Qt::CaseInsensitive)
            || tok.startsWith(QStringLiteral("path:"), Qt::CaseInsensitive)
            || tok.startsWith(QStringLiteral("title:"), Qt::CaseInsensitive)
            || tok.startsWith(QLatin1Char('#'))) {
            continue;
        }
        if (tok.size() >= 2 && tok.front() == QLatin1Char('"') && tok.back() == QLatin1Char('"')) {
            tok = tok.mid(1, tok.size() - 2).trimmed();
        }
        if (!tok.isEmpty() && !needles.contains(tok, Qt::CaseInsensitive)) {
            needles.push_back(tok);
        }
    }
    if (needles.isEmpty()) {
        return text.toHtmlEscaped();
    }

    QVector<QPair<int, int>> spans;
    for (const QString& needle : needles) {
        int pos = 0;
        while ((pos = text.indexOf(needle, pos, Qt::CaseInsensitive)) >= 0) {
            spans.push_back({pos, pos + static_cast<int>(needle.size())});
            pos += static_cast<int>(needle.size());
        }
    }
    if (spans.isEmpty()) {
        return text.toHtmlEscaped();
    }

    std::sort(spans.begin(), spans.end(), [](const QPair<int, int>& a, const QPair<int, int>& b) {
        return a.first != b.first ? (a.first < b.first) : (a.second < b.second);
    });
    QVector<QPair<int, int>> merged;
    for (const auto& s : spans) {
        if (merged.isEmpty() || s.first > merged.last().second) {
            merged.push_back(s);
        } else {
            merged.last().second = qMax(merged.last().second, s.second);
        }
    }

    const QString marker = blendColor(colors.surface, colors.accent, colors.dark ? 0.34 : 0.25).name();
    QString out;
    out.reserve(text.size() * 2);
    int cursor = 0;
    for (const auto& s : merged) {
        if (s.first > cursor) {
            out += text.mid(cursor, s.first - cursor).toHtmlEscaped();
        }
        out += QStringLiteral("<span style=\"background-color:%1;\">%2</span>")
                   .arg(marker, text.mid(s.first, s.second - s.first).toHtmlEscaped());
        cursor = s.second;
    }
    if (cursor < text.size()) {
        out += text.mid(cursor).toHtmlEscaped();
    }
    return out;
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

QDate parseJournalDateFromPath(const QString& relPath)
{
    const QString stem = QFileInfo(relPath).completeBaseName().trimmed();
    static const QRegularExpression re(QStringLiteral("^(\\d{4})[-_](\\d{1,2})[-_](\\d{1,2})$"));
    const QRegularExpressionMatch m = re.match(stem);
    if (!m.hasMatch()) {
        return {};
    }
    return QDate(m.captured(1).toInt(), m.captured(2).toInt(), m.captured(3).toInt());
}

struct DailyNotesSettings {
    QString folder;
    QString format = QStringLiteral("yyyy-MM-dd");
    QString templatePath = QStringLiteral("_templates/日记.md");
};

DailyNotesSettings readDailyNotesSettings(const QString& vaultRoot)
{
    DailyNotesSettings cfg;
    if (vaultRoot.isEmpty()) {
        return cfg;
    }
    QFile f(QDir(vaultRoot).filePath(QStringLiteral(".obsidian/daily-notes.json")));
    if (!f.open(QIODevice::ReadOnly)) {
        return cfg;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) {
        return cfg;
    }
    const QJsonObject obj = doc.object();
    QString cfgFolder = obj.value(QStringLiteral("folder")).toString().trimmed();
    cfgFolder.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (cfgFolder.startsWith(QLatin1Char('/'))) {
        cfgFolder.remove(0, 1);
    }
    while (cfgFolder.endsWith(QLatin1Char('/'))) {
        cfgFolder.chop(1);
    }
    cfg.folder = cfgFolder;

    const QString cfgFmt = obj.value(QStringLiteral("format")).toString().trimmed();
    if (!cfgFmt.isEmpty()) {
        QString qtFmt = cfgFmt;
        qtFmt.replace(QStringLiteral("YYYY"), QStringLiteral("yyyy"));
        qtFmt.replace(QStringLiteral("DD"), QStringLiteral("dd"));
        cfg.format = qtFmt;
    }

    QString cfgTpl = obj.value(QStringLiteral("template")).toString().trimmed();
    cfgTpl.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (cfgTpl.startsWith(QLatin1Char('/'))) {
        cfgTpl.remove(0, 1);
    }
    if (!cfgTpl.isEmpty()) {
        if (!cfgTpl.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive)) {
            cfgTpl += QStringLiteral(".md");
        }
        cfg.templatePath = cfgTpl;
    }
    return cfg;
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

int countWords(const QString& text)
{
    int words = 0;
    bool inAsciiWord = false;
    for (const QChar ch : text) {
        const ushort code = ch.unicode();
        const bool isCjk = (code >= 0x4E00 && code <= 0x9FFF)
            || (code >= 0x3400 && code <= 0x4DBF)
            || (code >= 0x3040 && code <= 0x30FF)
            || (code >= 0xAC00 && code <= 0xD7AF);
        if (isCjk) {
            if (inAsciiWord) {
                ++words;
                inAsciiWord = false;
            }
            ++words;
        } else if (ch.isLetterOrNumber() || ch == QLatin1Char('_')) {
            inAsciiWord = true;
        } else if (inAsciiWord) {
            ++words;
            inAsciiWord = false;
        }
    }
    if (inAsciiWord) {
        ++words;
    }
    return words;
}

} // namespace

QString stripActionBlocksForDisplay(const QString& markdown, bool* hasActionBlock = nullptr)
{
    QString normalized = markdown;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    static const QRegularExpression openRe(
        QStringLiteral("^[ \\t]{0,3}```[ \\t]*(?:vault-action|miniobsidian-action)(?:[ \\t].*)?$"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression fenceRe(QStringLiteral("^[ \\t]*```([ \\t]*[A-Za-z0-9_+-]*)[ \\t]*$"));

    const QStringList lines = normalized.split(QLatin1Char('\n'));
    QStringList outLines;
    outLines.reserve(lines.size());
    bool found = false;
    bool inAction = false;
    bool innerFence = false;

    for (const QString& line : lines) {
        if (!inAction) {
            if (openRe.match(line).hasMatch()) {
                found = true;
                inAction = true;
                innerFence = false;
                continue;
            }
            outLines.push_back(line);
        } else {
            const QRegularExpressionMatch fm = fenceRe.match(line);
            if (fm.hasMatch()) {
                const QString lang = fm.captured(1).trimmed();
                if (!lang.isEmpty() && !innerFence) {
                    innerFence = true;
                } else if (innerFence) {
                    innerFence = false;
                } else {
                    inAction = false;
                    outLines.push_back(QStringLiteral(
                        "> [!note] 已生成笔记修改建议，请查看下方预览卡片确认"));
                }
            }
        }
    }
    if (inAction) {
        outLines.push_back(QStringLiteral("\n*正在生成笔记修改建议…*\n"));
    }
    if (hasActionBlock) {
        *hasActionBlock = found;
    }
    return outLines.join(QLatin1Char('\n'));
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
    QWidget* workspaceWidget = createCenterTabs();
    m_rightPanel = createRightPanel();

    m_mainSplitter = new QSplitter(Qt::Horizontal, root);
    m_mainSplitter->setHandleWidth(1);
    m_mainSplitter->setChildrenCollapsible(false);
    m_mainSplitter->addWidget(m_leftSidebar);
    m_mainSplitter->addWidget(workspaceWidget);
    m_mainSplitter->addWidget(m_rightPanel);
    m_mainSplitter->setStretchFactor(0, 0);
    m_mainSplitter->setStretchFactor(1, 1);
    m_mainSplitter->setStretchFactor(2, 0);
    m_mainSplitter->setSizes({230, 810, 360});

    rootLayout->addWidget(m_mainSplitter, 1);
    setCentralWidget(root);

    auto* barrier = statusBar();
    barrier->setFixedHeight(22);
    barrier->setSizeGripEnabled(false);

    m_statusBacklinksBtn = new QToolButton(barrier);
    m_statusBacklinksBtn->setObjectName(QStringLiteral("StatusBacklinksButton"));
    m_statusBacklinksBtn->setCursor(Qt::PointingHandCursor);
    m_statusBacklinksBtn->setToolTip(QStringLiteral("查看当前笔记的反向链接"));
    connect(m_statusBacklinksBtn, &QToolButton::clicked, this, [this]() {
        if (m_rightPanel && !m_rightPanel->isVisible()) {
            m_rightPanel->setVisible(true);
        }
        showRightPage(0);
    });

    m_statusPropsLabel = new QLabel(barrier);
    m_statusPropsLabel->setObjectName(QStringLiteral("StatusPropsLabel"));

    m_statusLabel = new QLabel(barrier);
    m_statusLabel->setObjectName(QStringLiteral("StatusLabel"));

    m_statusSyncLabel = new QLabel(barrier);
    m_statusSyncLabel->setObjectName(QStringLiteral("StatusSyncLabel"));

    barrier->addPermanentWidget(m_statusBacklinksBtn);
    barrier->addPermanentWidget(m_statusPropsLabel);
    barrier->addPermanentWidget(m_statusLabel);
    barrier->addPermanentWidget(m_statusSyncLabel);
    updateStatusBar();

    showLeftPanel(0);
}

QWidget* MainWindow::createRibbon()
{
    auto* ribbon = new QWidget(this);
    ribbon->setObjectName(QStringLiteral("RibbonBar"));
    ribbon->setFixedWidth(38);

    auto* layout = new QVBoxLayout(ribbon);
    layout->setContentsMargins(4, 8, 4, 10);
    layout->setSpacing(4);

    auto addButton = [&](UiIcon icon, const QString& tooltip, bool checkable) {
        auto* button = new QToolButton(ribbon);
        button->setObjectName(QStringLiteral("RibbonButton"));
        button->setIconSize(QSize(18, 18));
        button->setToolTip(tooltip);
        button->setFixedSize(30, 30);
        button->setCheckable(checkable);
        m_iconButtons.append({button, static_cast<int>(icon)});
        return button;
    };

    m_ribbonLeftBtn = addButton(UiIcon::SidebarLeft, QStringLiteral("折叠/展开左侧边栏"), true);
    m_ribbonLeftBtn->setChecked(true);
    connect(m_ribbonLeftBtn, &QToolButton::clicked, this, [this](bool) {
        toggleLeftSidebar();
    });
    layout->addWidget(m_ribbonLeftBtn);

    auto* switcherBtn = addButton(UiIcon::Search, QStringLiteral("快速切换笔记 (Ctrl+O)"), false);
    connect(switcherBtn, &QToolButton::clicked, this, &MainWindow::openQuickSwitcher);
    layout->addWidget(switcherBtn);

    auto* graphButton = addButton(UiIcon::Graph, QStringLiteral("知识图谱"), false);
    connect(graphButton, &QToolButton::clicked, this, &MainWindow::showGraphTab);
    layout->addWidget(graphButton);

    auto* dailyButton = addButton(UiIcon::Daily, QStringLiteral("今日日记与周期笔记"), false);
    dailyButton->setPopupMode(QToolButton::MenuButtonPopup);
    auto* periodicMenu = new QMenu(dailyButton);
    periodicMenu->addAction(QStringLiteral("今日日记"), this, &MainWindow::openDailyNote);
    periodicMenu->addAction(QStringLiteral("本周周记"), this,
                            [this]() { openPeriodicNote(QStringLiteral("weekly")); });
    periodicMenu->addAction(QStringLiteral("本月月记"), this,
                            [this]() { openPeriodicNote(QStringLiteral("monthly")); });
    periodicMenu->addAction(QStringLiteral("本年年记"), this,
                            [this]() { openPeriodicNote(QStringLiteral("yearly")); });
    periodicMenu->addSeparator();
    periodicMenu->addAction(QStringLiteral("打开随机笔记"), this, &MainWindow::openRandomNote);
    dailyButton->setMenu(periodicMenu);
    connect(dailyButton, &QToolButton::clicked, this, &MainWindow::openDailyNote);
    layout->addWidget(dailyButton);

    auto* cmdBtn = addButton(UiIcon::Command, QStringLiteral("命令面板 (Ctrl+P)"), false);
    connect(cmdBtn, &QToolButton::clicked, this, &MainWindow::openCommandPalette);
    layout->addWidget(cmdBtn);

    layout->addStretch();

    m_ribbonRightBtn = addButton(UiIcon::SidebarRight, QStringLiteral("折叠/展开右侧边栏"), true);
    m_ribbonRightBtn->setChecked(true);
    connect(m_ribbonRightBtn, &QToolButton::clicked, this, [this](bool) {
        toggleRightPanel();
    });
    layout->addWidget(m_ribbonRightBtn);

    m_themeButton = new QToolButton(ribbon);
    m_themeButton->setObjectName(QStringLiteral("RibbonButton"));
    m_themeButton->setIconSize(QSize(18, 18));
    m_themeButton->setToolTip(QStringLiteral("主题与外观（点击选主题，Ctrl+Shift+B 切换明暗）"));
    m_themeButton->setFixedSize(30, 30);
    connect(m_themeButton, &QToolButton::clicked, this, &MainWindow::openThemeMenu);
    layout->addWidget(m_themeButton);

    auto* settingsBtn = addButton(UiIcon::Settings, QStringLiteral("设置"), false);
    connect(settingsBtn, &QToolButton::clicked, this, &MainWindow::openSettingsMenu);
    layout->addWidget(settingsBtn);

    return ribbon;
}

QWidget* MainWindow::createLeftSidebar()
{
    auto* panel = new QWidget(this);
    panel->setObjectName(QStringLiteral("SidePanel"));
    panel->setMinimumWidth(190);

    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // Top icon tab bar matching Obsidian: Files / Search / Bookmarks / Tags
    auto* topTabBar = new QWidget(panel);
    topTabBar->setObjectName(QStringLiteral("LeftTabBar"));
    topTabBar->setFixedHeight(34);
    auto* tabLayout = new QHBoxLayout(topTabBar);
    tabLayout->setContentsMargins(8, 2, 8, 2);
    tabLayout->setSpacing(4);

    m_panelButtons.resize(4);
    auto makeLeftTab = [&](int stackIdx, UiIcon icon, const QString& tooltip) {
        auto* btn = new QToolButton(topTabBar);
        btn->setObjectName(QStringLiteral("LeftTabBtn"));
        btn->setIconSize(QSize(16, 16));
        btn->setFixedSize(28, 26);
        btn->setCheckable(true);
        btn->setToolTip(tooltip);
        btn->setCursor(Qt::PointingHandCursor);
        m_iconButtons.append({btn, static_cast<int>(icon)});
        m_panelButtons[stackIdx] = btn;
        connect(btn, &QToolButton::clicked, this, [this, stackIdx]() {
            showLeftPanel(stackIdx);
            if (stackIdx == 1 && m_searchEdit) {
                m_searchEdit->setFocus();
            }
        });
        return btn;
    };

    auto* filesBtn = makeLeftTab(0, UiIcon::Files, QStringLiteral("文件列表"));
    auto* searchBtn = makeLeftTab(1, UiIcon::Search, QStringLiteral("全局搜索 (Ctrl+Shift+F)"));
    auto* bookmarkBtn = makeLeftTab(3, UiIcon::Bookmark, QStringLiteral("书签"));
    auto* tagBtn = makeLeftTab(2, UiIcon::Tag, QStringLiteral("标签"));
    tabLayout->addWidget(filesBtn);
    tabLayout->addWidget(searchBtn);
    tabLayout->addWidget(bookmarkBtn);
    tabLayout->addWidget(tagBtn);
    tabLayout->addStretch(1);
    layout->addWidget(topTabBar);

    auto* stackWrap = new QWidget(panel);
    auto* stackLayout = new QVBoxLayout(stackWrap);
    stackLayout->setContentsMargins(8, 6, 8, 6);
    stackLayout->setSpacing(6);

    m_leftSidebarStack = new QStackedWidget(stackWrap);
    m_leftSidebarStack->addWidget(createFileTreePage());
    m_leftSidebarStack->addWidget(createSearchPage());
    m_leftSidebarStack->addWidget(createTagsPage());
    m_leftSidebarStack->addWidget(createBookmarksPage());
    stackLayout->addWidget(m_leftSidebarStack, 1);
    layout->addWidget(stackWrap, 1);

    // Bottom vault footer matching Obsidian: [Vault ↕] ... [?] [⚙]
    auto* footer = new QWidget(panel);
    footer->setObjectName(QStringLiteral("VaultFooter"));
    footer->setFixedHeight(36);
    auto* footerLayout = new QHBoxLayout(footer);
    footerLayout->setContentsMargins(6, 2, 6, 2);
    footerLayout->setSpacing(2);

    m_vaultButton = new QToolButton(footer);
    m_vaultButton->setObjectName(QStringLiteral("VaultButton"));
    m_vaultButton->setText(QStringLiteral("未打开知识库"));
    m_vaultButton->setIcon(makeIcon(UiIcon::VaultSwitch));
    m_vaultButton->setIconSize(QSize(13, 13));
    m_vaultButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_vaultButton->setLayoutDirection(Qt::RightToLeft);
    m_vaultButton->setToolTip(QStringLiteral("切换或打开知识库目录"));
    m_vaultButton->setCursor(Qt::PointingHandCursor);
    m_iconButtons.append({m_vaultButton, static_cast<int>(UiIcon::VaultSwitch)});
    connect(m_vaultButton, &QToolButton::clicked, this, &MainWindow::chooseVaultDirectory);

    auto* helpBtn = new QToolButton(footer);
    helpBtn->setObjectName(QStringLiteral("IconButton"));
    helpBtn->setIcon(makeIcon(UiIcon::Help));
    helpBtn->setIconSize(QSize(15, 15));
    helpBtn->setFixedSize(26, 26);
    helpBtn->setToolTip(QStringLiteral("快捷键与使用帮助"));
    helpBtn->setCursor(Qt::PointingHandCursor);
    m_iconButtons.append({helpBtn, static_cast<int>(UiIcon::Help)});
    connect(helpBtn, &QToolButton::clicked, this, &MainWindow::showHelpDialog);

    auto* footerSettingsBtn = new QToolButton(footer);
    footerSettingsBtn->setObjectName(QStringLiteral("IconButton"));
    footerSettingsBtn->setIcon(makeIcon(UiIcon::Settings));
    footerSettingsBtn->setIconSize(QSize(15, 15));
    footerSettingsBtn->setFixedSize(26, 26);
    footerSettingsBtn->setToolTip(QStringLiteral("主题与 AI 设置"));
    footerSettingsBtn->setCursor(Qt::PointingHandCursor);
    m_iconButtons.append({footerSettingsBtn, static_cast<int>(UiIcon::Settings)});
    connect(footerSettingsBtn, &QToolButton::clicked, this, &MainWindow::openSettingsMenu);

    footerLayout->addWidget(m_vaultButton, 1);
    footerLayout->addWidget(helpBtn);
    footerLayout->addWidget(footerSettingsBtn);
    layout->addWidget(footer);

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
    m_iconButtons.append({newNoteButton, static_cast<int>(UiIcon::Plus)});
    connect(newNoteButton, &QToolButton::clicked, this, [this]() {
        createNoteInFolder(defaultNewNoteFolder());
    });

    auto* newFolderButton = new QToolButton(page);
    newFolderButton->setObjectName(QStringLiteral("IconButton"));
    newFolderButton->setIcon(makeIcon(UiIcon::Folder));
    newFolderButton->setIconSize(QSize(15, 15));
    newFolderButton->setToolTip(QStringLiteral("新建文件夹"));
    newFolderButton->setFixedSize(22, 22);
    m_iconButtons.append({newFolderButton, static_cast<int>(UiIcon::Folder)});
    connect(newFolderButton, &QToolButton::clicked, this, [this]() {
        createFolderIn(QString());
    });

    auto* templateButton = new QToolButton(page);
    templateButton->setObjectName(QStringLiteral("IconButton"));
    templateButton->setIcon(makeIcon(UiIcon::Book));
    templateButton->setIconSize(QSize(15, 15));
    templateButton->setToolTip(QStringLiteral("模板新建"));
    templateButton->setFixedSize(22, 22);
    templateButton->setPopupMode(QToolButton::InstantPopup);
    m_iconButtons.append({templateButton, static_cast<int>(UiIcon::Book)});
    m_templateMenu = new QMenu(templateButton);
    templateButton->setMenu(m_templateMenu);
    rebuildTemplateMenu();

    auto* sortButton = new QToolButton(page);
    sortButton->setObjectName(QStringLiteral("IconButton"));
    sortButton->setIcon(makeIcon(UiIcon::Sort));
    sortButton->setIconSize(QSize(15, 15));
    sortButton->setToolTip(QStringLiteral("文件排序方式"));
    sortButton->setFixedSize(22, 22);
    m_iconButtons.append({sortButton, static_cast<int>(UiIcon::Sort)});
    connect(sortButton, &QToolButton::clicked, this, [this]() {
        QMenu menu(this);
        auto* grp = new QActionGroup(&menu);
        grp->setExclusive(true);
        const QStringList labels = {
            QStringLiteral("名称 (A → Z)"),
            QStringLiteral("名称 (Z → A)"),
            QStringLiteral("修改时间 (新 → 旧)"),
            QStringLiteral("修改时间 (旧 → 新)")
        };
        for (int m = 0; m < labels.size(); ++m) {
            QAction* act = menu.addAction(labels.at(m));
            act->setCheckable(true);
            act->setChecked(m_fileSortMode == m);
            grp->addAction(act);
            connect(act, &QAction::triggered, this, [this, m]() {
                if (m_fileSortMode != m) {
                    m_fileSortMode = m;
                    setNoteTree(m_allNotes, m_folderCounts);
                }
            });
        }
        menu.exec(QCursor::pos());
    });

    auto* revealButton = new QToolButton(page);
    revealButton->setObjectName(QStringLiteral("IconButton"));
    revealButton->setIcon(makeIcon(UiIcon::Locate));
    revealButton->setIconSize(QSize(15, 15));
    revealButton->setToolTip(QStringLiteral("在文件树中定位当前笔记"));
    revealButton->setFixedSize(22, 22);
    m_iconButtons.append({revealButton, static_cast<int>(UiIcon::Locate)});
    connect(revealButton, &QToolButton::clicked, this, &MainWindow::revealActiveNoteInTree);

    auto* collapseButton = new QToolButton(page);
    collapseButton->setObjectName(QStringLiteral("IconButton"));
    collapseButton->setIcon(makeIcon(UiIcon::Collapse));
    collapseButton->setIconSize(QSize(15, 15));
    collapseButton->setToolTip(QStringLiteral("全部折叠"));
    collapseButton->setFixedSize(22, 22);
    m_iconButtons.append({collapseButton, static_cast<int>(UiIcon::Collapse)});
    connect(collapseButton, &QToolButton::clicked, this, [this]() {
        m_fileTree->collapseAll();
    });

    actions->addWidget(newNoteButton);
    actions->addWidget(newFolderButton);
    actions->addWidget(templateButton);
    actions->addWidget(sortButton);
    actions->addWidget(revealButton);
    actions->addWidget(collapseButton);
    layout->addLayout(actions);

    m_fileFilterEdit = new QLineEdit(page);
    m_fileFilterEdit->setObjectName(QStringLiteral("SearchInput"));
    m_fileFilterEdit->setPlaceholderText(QStringLiteral("筛选文件…"));
    m_fileFilterEdit->setClearButtonEnabled(true);
    m_fileFilterEdit->setFixedHeight(24);
    connect(m_fileFilterEdit, &QLineEdit::textChanged,
            this, [this](const QString&) { applyFileTreeFilter(); });
    layout->addWidget(m_fileFilterEdit);

    auto* tree = new VaultFileTree(page);
    tree->setMoveHandlers(
        [this](const QString& oldRel, const QString& targetFolder) {
            const QString fileName = QFileInfo(oldRel).fileName();
            const QString targetSpec = targetFolder.isEmpty()
                ? (QStringLiteral("./") + fileName)
                : (targetFolder + QLatin1Char('/') + fileName);
            emit renameNoteRequested(oldRel, targetSpec);
        },
        [this](const QString& oldFolder, const QString& newFolder) {
            emit renameFolderRequested(oldFolder, newFolder);
        });
    m_fileTree = tree;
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
        if (relPath.isEmpty()) {
            return;
        }
        if (item->data(0, Qt::UserRole + 2).toBool()) {
            openAttachmentTab(relPath);
        } else {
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
    m_searchEdit->setPlaceholderText(QStringLiteral("搜索 (支持 [属性:值] /正则/)"));
    m_searchEdit->setClearButtonEnabled(true);

    auto* searchBarRow = new QHBoxLayout();
    searchBarRow->setContentsMargins(0, 0, 0, 0);
    searchBarRow->setSpacing(3);
    searchBarRow->addWidget(m_searchEdit, 1);

    m_searchCaseBtn = new QToolButton(page);
    m_searchCaseBtn->setObjectName(QStringLiteral("IconButton"));
    m_searchCaseBtn->setText(QStringLiteral("Aa"));
    m_searchCaseBtn->setCheckable(true);
    m_searchCaseBtn->setFixedSize(24, 24);
    m_searchCaseBtn->setToolTip(QStringLiteral("区分大小写"));

    m_searchRegexBtn = new QToolButton(page);
    m_searchRegexBtn->setObjectName(QStringLiteral("IconButton"));
    m_searchRegexBtn->setText(QStringLiteral(".*"));
    m_searchRegexBtn->setCheckable(true);
    m_searchRegexBtn->setFixedSize(24, 24);
    m_searchRegexBtn->setToolTip(QStringLiteral("正则表达式"));

    auto* replaceToggle = new QToolButton(page);
    replaceToggle->setObjectName(QStringLiteral("IconButton"));
    replaceToggle->setText(QStringLiteral("⇄"));
    replaceToggle->setCheckable(true);
    replaceToggle->setFixedSize(24, 24);
    replaceToggle->setToolTip(QStringLiteral("展开全库查找与替换"));

    searchBarRow->addWidget(m_searchCaseBtn);
    searchBarRow->addWidget(m_searchRegexBtn);
    searchBarRow->addWidget(replaceToggle);

    m_searchReplaceRow = new QWidget(page);
    auto* replaceRowLayout = new QHBoxLayout(m_searchReplaceRow);
    replaceRowLayout->setContentsMargins(0, 0, 0, 0);
    replaceRowLayout->setSpacing(4);
    m_searchReplaceEdit = new QLineEdit(m_searchReplaceRow);
    m_searchReplaceEdit->setPlaceholderText(QStringLiteral("替换为…"));
    auto* replaceAllBtn = new QToolButton(m_searchReplaceRow);
    replaceAllBtn->setObjectName(QStringLiteral("SmallPillButton"));
    replaceAllBtn->setText(QStringLiteral("替换"));
    replaceAllBtn->setToolTip(QStringLiteral("选择命中笔记并执行全库替换"));
    replaceRowLayout->addWidget(m_searchReplaceEdit, 1);
    replaceRowLayout->addWidget(replaceAllBtn);
    m_searchReplaceRow->hide();
    connect(replaceToggle, &QToolButton::toggled, m_searchReplaceRow, &QWidget::setVisible);
    connect(replaceAllBtn, &QToolButton::clicked, this, &MainWindow::openVaultReplaceDialog);

    auto* controlsRow = new QHBoxLayout();
    controlsRow->setContentsMargins(0, 0, 0, 0);
    controlsRow->setSpacing(4);
    m_searchSortCombo = new QComboBox(page);
    m_searchSortCombo->addItem(QStringLiteral("按相关性"));
    m_searchSortCombo->addItem(QStringLiteral("文件名 A–Z"));
    m_searchSortCombo->addItem(QStringLiteral("修改时间新→旧"));
    auto* expandAllBtn = new QToolButton(page);
    expandAllBtn->setObjectName(QStringLiteral("IconButton"));
    expandAllBtn->setIcon(makeIcon(UiIcon::ExpandAll));
    expandAllBtn->setIconSize(QSize(14, 14));
    expandAllBtn->setFixedSize(22, 22);
    expandAllBtn->setToolTip(QStringLiteral("全部展开"));
    m_iconButtons.append({expandAllBtn, static_cast<int>(UiIcon::ExpandAll)});
    auto* collapseAllBtn = new QToolButton(page);
    collapseAllBtn->setObjectName(QStringLiteral("IconButton"));
    collapseAllBtn->setIcon(makeIcon(UiIcon::CollapseAll));
    collapseAllBtn->setIconSize(QSize(14, 14));
    collapseAllBtn->setFixedSize(22, 22);
    collapseAllBtn->setToolTip(QStringLiteral("全部折叠"));
    m_iconButtons.append({collapseAllBtn, static_cast<int>(UiIcon::CollapseAll)});
    controlsRow->addWidget(m_searchSortCombo, 1);

    m_searchPropBtn = new QToolButton(page);
    m_searchPropBtn->setObjectName(QStringLiteral("SearchPropButton"));
    m_searchPropBtn->setText(QStringLiteral("[属性]"));
    m_searchPropBtn->setToolTip(QStringLiteral("插入已索引属性或比较过滤语法"));
    m_searchPropBtn->setFixedHeight(22);
    m_searchPropBtn->setCursor(Qt::PointingHandCursor);
    m_searchPropBtn->setPopupMode(QToolButton::InstantPopup);
    m_searchPropBtn->setStyleSheet(QStringLiteral(
        "QToolButton#SearchPropButton { border: 1px solid rgba(128,128,128,0.35); "
        "border-radius: 4px; padding: 1px 6px; font-size: 11px; }"
        "QToolButton#SearchPropButton::menu-indicator { image: none; width: 0px; }"));
    m_searchPropMenu = new QMenu(m_searchPropBtn);
    m_searchPropMenu->setObjectName(QStringLiteral("SearchPropMenu"));
    m_searchPropBtn->setMenu(m_searchPropMenu);
    auto populateSearchPropMenu = [this]() {
        if (!m_searchPropMenu) {
            return;
        }
        m_searchPropMenu->clear();
        auto insertSnippet = [this](const QString& snippet, int selectOffset, int selectLen) {
            if (!m_searchEdit) {
                return;
            }
            QString cur = m_searchEdit->text();
            if (!cur.isEmpty() && !cur.endsWith(u' ')) {
                cur.append(u' ');
            }
            const int basePos = cur.size();
            cur.append(snippet);
            m_searchEdit->setText(cur);
            m_searchEdit->setFocus();
            if (selectLen > 0) {
                m_searchEdit->setSelection(basePos + selectOffset, selectLen);
            } else if (selectOffset >= 0) {
                m_searchEdit->setCursorPosition(basePos + selectOffset);
            }
        };

        const int maxKeys = qMin<int>(12, m_propertyKeyStats.size());
        if (maxKeys > 0) {
            for (int i = 0; i < maxKeys; ++i) {
                const auto& entry = m_propertyKeyStats.at(i);
                QAction* act = m_searchPropMenu->addAction(
                    QStringLiteral("[%1:] (%2)").arg(entry.first).arg(entry.second));
                const QString key = entry.first;
                connect(act, &QAction::triggered, this, [insertSnippet, key]() {
                    const QString snip = QStringLiteral("[%1:]").arg(key);
                    insertSnippet(snip, snip.size() - 1, 0);
                });
            }
            m_searchPropMenu->addSeparator();
        }
        QAction* exactAct = m_searchPropMenu->addAction(QStringLiteral("精确匹配 [属性:=精确值]"));
        connect(exactAct, &QAction::triggered, this, [insertSnippet]() {
            insertSnippet(QStringLiteral("[属性:=精确值]"), 1, 2);
        });
        QAction* cmpAct = m_searchPropMenu->addAction(QStringLiteral("范围比较 [属性:>=数值或日期]"));
        connect(cmpAct, &QAction::triggered, this, [insertSnippet]() {
            insertSnippet(QStringLiteral("[属性:>=数值或日期]"), 1, 2);
        });
        QAction* emptyAct = m_searchPropMenu->addAction(QStringLiteral("空值筛选 [属性:empty]"));
        connect(emptyAct, &QAction::triggered, this, [insertSnippet]() {
            insertSnippet(QStringLiteral("[属性:empty]"), 1, 2);
        });
        QAction* negAct = m_searchPropMenu->addAction(QStringLiteral("排除条件 -[属性:排除值]"));
        connect(negAct, &QAction::triggered, this, [insertSnippet]() {
            insertSnippet(QStringLiteral("-[属性:排除值]"), 2, 2);
        });
    };
    connect(m_searchPropMenu, &QMenu::aboutToShow, this, populateSearchPropMenu);
    populateSearchPropMenu();

    controlsRow->addWidget(m_searchPropBtn);
    controlsRow->addWidget(expandAllBtn);
    controlsRow->addWidget(collapseAllBtn);

    m_searchDebounce = new QTimer(this);
    m_searchDebounce->setSingleShot(true);
    m_searchDebounce->setInterval(150);
    connect(m_searchDebounce, &QTimer::timeout, this, &MainWindow::emitCurrentSearch);
    connect(m_searchEdit, &QLineEdit::textChanged, this, [this](const QString&) {
        m_searchDebounce->start();
    });
    connect(m_searchEdit, &QLineEdit::returnPressed, this, [this]() {
        m_searchDebounce->stop();
        emitCurrentSearch();
    });
    connect(m_searchCaseBtn, &QToolButton::toggled, this, [this](bool) { emitCurrentSearch(); });
    connect(m_searchRegexBtn, &QToolButton::toggled, this, [this](bool) { emitCurrentSearch(); });
    connect(m_searchSortCombo, &QComboBox::currentIndexChanged, this, [this](int) {
        setSearchHits(m_lastHits);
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

    connect(expandAllBtn, &QToolButton::clicked, m_searchTree, &QTreeWidget::expandAll);
    connect(collapseAllBtn, &QToolButton::clicked, m_searchTree, &QTreeWidget::collapseAll);

    layout->addLayout(searchBarRow);
    layout->addWidget(m_searchReplaceRow);
    layout->addLayout(controlsRow);
    layout->addWidget(m_tagChipRow);
    layout->addWidget(m_searchTree, 1);
    return page;
}

QWidget* MainWindow::createBookmarksPage()
{
    auto* page = new QWidget(m_leftSidebarStack);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);

    auto* toolbar = new QHBoxLayout();
    toolbar->setContentsMargins(0, 0, 0, 0);
    toolbar->setSpacing(4);
    auto* addCurrentBtn = new QToolButton(page);
    addCurrentBtn->setObjectName(QStringLiteral("SmallPillButton"));
    addCurrentBtn->setText(QStringLiteral("+ 收藏当前笔记"));
    connect(addCurrentBtn, &QToolButton::clicked, this, [this]() {
        if (QTabWidget* tabs = activeTabs()) {
            if (auto* bv = qobject_cast<BaseViewWidget*>(tabs->currentWidget())) {
                if (!bv->basePath().isEmpty()) {
                    toggleBookmarkForNote(bv->basePath());
                    return;
                }
            }
        }
        if (!m_activeRelPath.isEmpty()) {
            toggleBookmarkForNote(m_activeRelPath);
        }
    });
    auto* reloadBtn = new QToolButton(page);
    reloadBtn->setObjectName(QStringLiteral("IconButton"));
    reloadBtn->setIcon(makeIcon(UiIcon::Reload));
    reloadBtn->setIconSize(QSize(14, 14));
    reloadBtn->setFixedSize(22, 22);
    reloadBtn->setToolTip(QStringLiteral("刷新书签"));
    connect(reloadBtn, &QToolButton::clicked, this, &MainWindow::loadBookmarksFromVault);
    toolbar->addWidget(addCurrentBtn);
    toolbar->addStretch(1);
    toolbar->addWidget(reloadBtn);

    m_bookmarkTree = new QTreeWidget(page);
    m_bookmarkTree->setObjectName(QStringLiteral("FileTree"));
    m_bookmarkTree->setHeaderHidden(true);
    m_bookmarkTree->setFrameShape(QFrame::NoFrame);
    m_bookmarkTree->setIndentation(14);
    m_bookmarkTree->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_bookmarkTree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int) {
        if (!item) {
            return;
        }
        const QString filePath = item->data(0, Qt::UserRole).toString();
        const QString searchQuery = item->data(0, Qt::UserRole + 1).toString();
        if (!filePath.isEmpty()) {
            if (filePath.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive)) {
                emit noteSelected(filePath);
            } else if (filePath.endsWith(QStringLiteral(".base"), Qt::CaseInsensitive)) {
                emit baseTableRequested(filePath, QString());
            } else {
                openAttachmentTab(filePath);
            }
        } else if (!searchQuery.isEmpty()) {
            showLeftPanel(1);
            if (m_searchEdit) {
                m_searchEdit->setText(searchQuery);
                emitCurrentSearch();
            }
        }
    });
    connect(m_bookmarkTree, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QTreeWidgetItem* item = m_bookmarkTree ? m_bookmarkTree->itemAt(pos) : nullptr;
        if (!item) {
            return;
        }
        const QString filePath = item->data(0, Qt::UserRole).toString();
        if (filePath.isEmpty()) {
            return;
        }
        QMenu menu(this);
        QAction* removeAct = menu.addAction(QStringLiteral("移除书签"));
        if (menu.exec(m_bookmarkTree->viewport()->mapToGlobal(pos)) == removeAct) {
            toggleBookmarkForNote(filePath);
        }
    });

    layout->addLayout(toolbar);
    layout->addWidget(m_bookmarkTree, 1);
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
    m_workspace = new WorkspaceArea(this);
    connect(m_workspace, &WorkspaceArea::paneCreated, this, &MainWindow::configureTabWidget);
    connect(m_workspace, &WorkspaceArea::activePaneChanged, this, [this](QTabWidget*) {
        refreshActiveNote();
        refreshOutline();
        updateStatusBar();
    });

    configureTabWidget(m_workspace->primaryPane());
    createWelcomeTab();
    return m_workspace;
}

void MainWindow::configureTabWidget(QTabWidget* tabs)
{
    if (!tabs) {
        return;
    }
    if (tabs->property("mwConfigured").toBool()) {
        return;
    }
    tabs->setProperty("mwConfigured", true);
    tabs->setDocumentMode(true);
    tabs->setTabsClosable(true);
    tabs->setMovable(true);
    tabs->tabBar()->setExpanding(false);
    tabs->tabBar()->setDrawBase(false);
    tabs->tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);

    auto* cornerWidget = new QWidget(tabs);
    auto* cornerLayout = new QHBoxLayout(cornerWidget);
    cornerLayout->setContentsMargins(2, 2, 6, 0);
    cornerLayout->setSpacing(2);

    auto* plusBtn = new QToolButton(cornerWidget);
    plusBtn->setObjectName(QStringLiteral("TabCornerBtn"));
    plusBtn->setIcon(makeIcon(UiIcon::Plus));
    plusBtn->setIconSize(QSize(14, 14));
    plusBtn->setFixedSize(24, 24);
    plusBtn->setToolTip(QStringLiteral("新建笔记 (Ctrl+N)"));
    plusBtn->setCursor(Qt::PointingHandCursor);
    m_iconButtons.append({plusBtn, static_cast<int>(UiIcon::Plus)});
    connect(plusBtn, &QToolButton::clicked, this, [this, tabs]() {
        if (m_workspace) {
            m_workspace->setActivePane(tabs);
        }
        createNoteInFolder(defaultNewNoteFolder());
    });
    cornerLayout->addWidget(plusBtn);

    if (tabs == primaryTabs()) {
        auto* rightBtn = new QToolButton(cornerWidget);
        rightBtn->setObjectName(QStringLiteral("TabCornerBtn"));
        rightBtn->setIcon(makeIcon(UiIcon::SidebarRight));
        rightBtn->setIconSize(QSize(14, 14));
        rightBtn->setFixedSize(24, 24);
        rightBtn->setCheckable(true);
        rightBtn->setChecked(!m_rightPanel || !m_rightPanel->isHidden());
        rightBtn->setToolTip(QStringLiteral("折叠/展开右侧边栏"));
        rightBtn->setCursor(Qt::PointingHandCursor);
        m_tabRightToggleBtn = rightBtn;
        m_iconButtons.append({rightBtn, static_cast<int>(UiIcon::SidebarRight)});
        connect(rightBtn, &QToolButton::clicked, this, [this](bool) {
            toggleRightPanel();
        });
        cornerLayout->addWidget(rightBtn);
    }
    tabs->setCornerWidget(cornerWidget, Qt::TopRightCorner);

    connect(tabs->tabBar(), &QWidget::customContextMenuRequested, this,
            [this, tabs](const QPoint& pos) {
                showTabContextMenu(tabs, pos);
            });
    connect(tabs, &QTabWidget::tabCloseRequested, this, [this, tabs](int index) {
        closeTabInPane(tabs, index);
    });
    connect(tabs, &QTabWidget::currentChanged, this, [this, tabs](int index) {
        if (m_tabSwitchGuard == 0 && m_workspace) {
            m_workspace->setActivePane(tabs);
        }
        refreshActiveNote();
        refreshOutline();
        updateStatusBar();
        if (m_tabSwitchGuard > 0) {
            // Programmatic switches inside openNoteTab / closeTab must not loop
            // back into the controller.
            return;
        }
        auto* tab = qobject_cast<NoteTab*>(tabs->widget(index));
        if (tab && !tab->relPath().isEmpty()) {
            // Re-announce the active note so the controller refreshes its
            // content, backlink counts and the relations rail.
            emit noteSelected(tab->relPath());
        }
    });
}

QTabWidget* MainWindow::primaryTabs() const
{
    return m_workspace ? m_workspace->primaryPane() : nullptr;
}

QTabWidget* MainWindow::activeTabs() const
{
    return m_workspace ? m_workspace->activePane() : nullptr;
}

QVector<QTabWidget*> MainWindow::allPanes() const
{
    return m_workspace ? m_workspace->panes() : QVector<QTabWidget*>{};
}

QTabWidget* MainWindow::paneForWidget(QWidget* page) const
{
    return m_workspace ? m_workspace->paneForWidget(page) : nullptr;
}

void MainWindow::consumeWelcomePageInPane(QTabWidget* pane)
{
    if (!m_welcomePage || !pane || pane->count() != 1) {
        return;
    }
    const int wi = pane->indexOf(m_welcomePage);
    if (wi >= 0) {
        ++m_tabSwitchGuard;
        pane->removeTab(wi);
        --m_tabSwitchGuard;
        m_welcomePage->deleteLater();
        m_welcomePage = nullptr;
    }
}

QWidget* MainWindow::createWelcomeTab()
{
    QTabWidget* primary = primaryTabs();
    if (!primary) {
        return nullptr;
    }
    auto* page = new QWidget(primary);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);

    auto* hint = new QLabel(QStringLiteral("无打开的笔记"), page);
    hint->setObjectName(QStringLiteral("EmptyHint"));
    hint->setAlignment(Qt::AlignCenter);
    layout->addWidget(hint, 1, Qt::AlignCenter);

    m_welcomePage = page;
    const int index = primary->addTab(page, QStringLiteral("新标签页"));
    attachTabCloseButton(primary, index);
    primary->setCurrentIndex(index);
    return page;
}

QWidget* MainWindow::createRightPanel()
{
    auto* panel = new QWidget(this);
    panel->setObjectName(QStringLiteral("RightPanel"));
    panel->setMinimumWidth(230);

    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_rightSplitter = new QSplitter(Qt::Vertical, panel);
    m_rightSplitter->setObjectName(QStringLiteral("RightSplitter"));
    m_rightSplitter->setHandleWidth(1);
    m_rightSplitter->setChildrenCollapsible(false);

    // Top half: Backlinks / Outgoing / Tags / Outline
    auto* topPane = new QWidget(m_rightSplitter);
    topPane->setObjectName(QStringLiteral("RightTopPane"));
    auto* topLayout = new QVBoxLayout(topPane);
    topLayout->setContentsMargins(0, 0, 0, 0);
    topLayout->setSpacing(0);

    auto* topBar = new QWidget(topPane);
    topBar->setObjectName(QStringLiteral("RightTopBar"));
    topBar->setFixedHeight(32);
    auto* topBarLayout = new QHBoxLayout(topBar);
    topBarLayout->setContentsMargins(8, 2, 8, 2);
    topBarLayout->setSpacing(4);

    const QVector<QPair<UiIcon, QString>> topTabs = {
        {UiIcon::Backlink, QStringLiteral("反向链接与未链接提及")},
        {UiIcon::OutgoingLink, QStringLiteral("出链")},
        {UiIcon::Tag, QStringLiteral("标签")},
        {UiIcon::Outline, QStringLiteral("大纲")},
    };
    m_rightTopButtons.clear();
    for (int i = 0; i < topTabs.size(); ++i) {
        auto* btn = new QToolButton(topBar);
        btn->setObjectName(QStringLiteral("RightTabBtn"));
        btn->setIcon(makeIcon(topTabs[i].first));
        btn->setIconSize(QSize(15, 15));
        btn->setFixedSize(28, 25);
        btn->setCheckable(true);
        btn->setToolTip(topTabs[i].second);
        btn->setCursor(Qt::PointingHandCursor);
        m_iconButtons.append({btn, static_cast<int>(topTabs[i].first)});
        m_rightTopButtons.append(btn);
        connect(btn, &QToolButton::clicked, this, [this, i]() {
            selectRightTopPage(i);
        });
        topBarLayout->addWidget(btn);
    }
    topBarLayout->addStretch(1);
    topLayout->addWidget(topBar);

    auto* topBody = new QWidget(topPane);
    auto* topBodyLayout = new QVBoxLayout(topBody);
    topBodyLayout->setContentsMargins(8, 6, 8, 6);
    topBodyLayout->setSpacing(4);
    m_rightTopStack = new QStackedWidget(topBody);
    topBodyLayout->addWidget(m_rightTopStack, 1);
    topLayout->addWidget(topBody, 1);

    // Top Page 0: Backlinks + Unlinked mentions
    auto* backlinkPage = new QWidget(m_rightTopStack);
    auto* backlinkLayout = new QVBoxLayout(backlinkPage);
    backlinkLayout->setContentsMargins(0, 0, 0, 0);
    backlinkLayout->setSpacing(4);

    m_backlinkTree = new QTreeWidget(backlinkPage);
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

    m_unlinkedToggle = new QToolButton(backlinkPage);
    m_unlinkedToggle->setObjectName(QStringLiteral("SectionToggle"));
    m_unlinkedToggle->setText(QStringLiteral("未链接提及"));
    m_unlinkedToggle->setCheckable(true);
    m_unlinkedToggle->setChecked(true);
    m_unlinkedToggle->setArrowType(Qt::DownArrow);
    m_unlinkedToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_unlinkedToggle->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_unlinkedToggle->setCursor(Qt::PointingHandCursor);
    connect(m_unlinkedToggle, &QToolButton::toggled, this, &MainWindow::setUnlinkedExpanded);

    m_unlinkedList = new QListWidget(backlinkPage);
    m_unlinkedList->setFrameShape(QFrame::NoFrame);
    connect(m_unlinkedList, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        const QString relPath = item->data(Qt::UserRole).toString();
        if (!relPath.isEmpty()) {
            jumpToLine(relPath, item->data(Qt::UserRole + 1).toInt(),
                       item->data(Qt::UserRole + 2).toString());
        }
    });

    backlinkLayout->addWidget(m_backlinkTree, 3);
    backlinkLayout->addWidget(m_unlinkedToggle);
    backlinkLayout->addWidget(m_unlinkedList, 2);

    // Top Page 1: Outgoing links
    auto* outgoingPage = new QWidget(m_rightTopStack);
    auto* outgoingLayout = new QVBoxLayout(outgoingPage);
    outgoingLayout->setContentsMargins(0, 0, 0, 0);
    outgoingLayout->setSpacing(4);
    m_outgoingList = new QListWidget(outgoingPage);
    m_outgoingList->setFrameShape(QFrame::NoFrame);
    connect(m_outgoingList, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        const QString targetPath = item->data(Qt::UserRole).toString();
        if (targetPath.isEmpty()) {
            emit wikilinkClicked(item->data(Qt::UserRole + 1).toString());
        } else {
            emit noteSelected(targetPath);
        }
    });
    outgoingLayout->addWidget(m_outgoingList, 1);

    // Top Page 2: Tags quick overview
    auto* rightTagPage = new QWidget(m_rightTopStack);
    auto* rightTagLayout = new QVBoxLayout(rightTagPage);
    rightTagLayout->setContentsMargins(0, 0, 0, 0);
    m_rightTagList = new QListWidget(rightTagPage);
    m_rightTagList->setObjectName(QStringLiteral("TagList"));
    m_rightTagList->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_rightTagList, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        m_tagFilter = item->data(Qt::UserRole).toString();
        refreshSearchTagChip();
        emit searchRequested(QString(), m_tagFilter);
        showLeftPanel(1);
    });
    rightTagLayout->addWidget(m_rightTagList, 1);

    // Top Page 3: Hierarchical Searchable OutlinePanel
    m_outlinePanel = new OutlinePanel(m_rightTopStack);
    connect(m_outlinePanel, &OutlinePanel::headingClicked, this, [this](int lineNumber) {
        if (NoteTab* tab = currentNoteTab()) {
            tab->goToLine(lineNumber);
        }
    });

    m_rightTopStack->addWidget(backlinkPage);
    m_rightTopStack->addWidget(outgoingPage);
    m_rightTopStack->addWidget(rightTagPage);
    m_rightTopStack->addWidget(m_outlinePanel);

    // Bottom half: Calendar / Claudian AI
    auto* bottomPane = new QWidget(m_rightSplitter);
    bottomPane->setObjectName(QStringLiteral("RightBottomPane"));
    auto* bottomLayout = new QVBoxLayout(bottomPane);
    bottomLayout->setContentsMargins(0, 0, 0, 0);
    bottomLayout->setSpacing(0);

    auto* bottomBar = new QWidget(bottomPane);
    bottomBar->setObjectName(QStringLiteral("RightBottomBar"));
    bottomBar->setFixedHeight(32);
    auto* bottomBarLayout = new QHBoxLayout(bottomBar);
    bottomBarLayout->setContentsMargins(8, 2, 8, 2);
    bottomBarLayout->setSpacing(4);

    const QVector<QPair<UiIcon, QString>> bottomTabs = {
        {UiIcon::Calendar, QStringLiteral("日历与日记")},
        {UiIcon::Sparkle, QStringLiteral("Claudian AI 助手")},
    };
    m_rightBottomButtons.clear();
    for (int i = 0; i < bottomTabs.size(); ++i) {
        auto* btn = new QToolButton(bottomBar);
        btn->setObjectName(QStringLiteral("RightTabBtn"));
        btn->setIcon(makeIcon(bottomTabs[i].first));
        btn->setIconSize(QSize(15, 15));
        btn->setFixedSize(28, 25);
        btn->setCheckable(true);
        btn->setToolTip(bottomTabs[i].second);
        btn->setCursor(Qt::PointingHandCursor);
        m_iconButtons.append({btn, static_cast<int>(bottomTabs[i].first)});
        m_rightBottomButtons.append(btn);
        connect(btn, &QToolButton::clicked, this, [this, i]() {
            selectRightBottomPage(i);
        });
        bottomBarLayout->addWidget(btn);
    }
    bottomBarLayout->addStretch(1);
    bottomLayout->addWidget(bottomBar);

    auto* bottomBody = new QWidget(bottomPane);
    auto* bottomBodyLayout = new QVBoxLayout(bottomBody);
    bottomBodyLayout->setContentsMargins(8, 6, 8, 8);
    bottomBodyLayout->setSpacing(0);
    m_rightBottomStack = new QStackedWidget(bottomBody);

    // Bottom Page 0: Interactive Journal Calendar
    m_journalCalendar = new JournalCalendarWidget(m_rightBottomStack);
    connect(m_journalCalendar, &JournalCalendarWidget::dateActivated,
            this, &MainWindow::openJournalForDate);
    connect(m_journalCalendar, &JournalCalendarWidget::weekActivated,
            this, &MainWindow::openWeeklyNoteFor);
    connect(m_journalCalendar, &JournalCalendarWidget::allJournalsRequested, this, [this]() {
        showLeftPanel(0);
        const DailyNotesSettings cfg = readDailyNotesSettings(m_vaultRoot);
        if (!cfg.folder.isEmpty() && m_fileTree) {
            std::function<QTreeWidgetItem*(QTreeWidgetItem*)> findFolder =
                [&](QTreeWidgetItem* node) -> QTreeWidgetItem* {
                if (!node) {
                    return nullptr;
                }
                if (node->data(0, Qt::UserRole + 1).toString() == cfg.folder) {
                    return node;
                }
                for (int c = 0; c < node->childCount(); ++c) {
                    if (QTreeWidgetItem* hit = findFolder(node->child(c))) {
                        return hit;
                    }
                }
                return nullptr;
            };
            for (int i = 0; i < m_fileTree->topLevelItemCount(); ++i) {
                if (QTreeWidgetItem* hit = findFolder(m_fileTree->topLevelItem(i))) {
                    m_fileTree->setCurrentItem(hit);
                    m_fileTree->expandItem(hit);
                    m_fileTree->scrollToItem(hit);
                    break;
                }
            }
        }
    });

    m_rightBottomStack->addWidget(m_journalCalendar);
    m_rightBottomStack->addWidget(createAiPage());
    bottomBodyLayout->addWidget(m_rightBottomStack, 1);
    bottomLayout->addWidget(bottomBody, 1);

    m_rightSplitter->addWidget(topPane);
    m_rightSplitter->addWidget(bottomPane);
    m_rightSplitter->setStretchFactor(0, 2);
    m_rightSplitter->setStretchFactor(1, 3);
    m_rightSplitter->setSizes({260, 440});
    layout->addWidget(m_rightSplitter, 1);

    selectRightTopPage(3);
    selectRightBottomPage(1);
    return panel;
}

QWidget* MainWindow::createAiPage()
{
    auto* page = new QWidget(m_rightBottomStack);
    auto* outerLayout = new QVBoxLayout(page);
    outerLayout->setContentsMargins(0, 0, 0, 0);
    outerLayout->setSpacing(0);

    m_aiBodySplitter = new QSplitter(Qt::Horizontal, page);
    m_aiBodySplitter->setObjectName(QStringLiteral("AiBodySplitter"));
    m_aiBodySplitter->setHandleWidth(1);
    m_aiBodySplitter->setChildrenCollapsible(false);

    auto* chatPane = new QWidget(m_aiBodySplitter);
    auto* layout = new QVBoxLayout(chatPane);
    layout->setContentsMargins(0, 0, 4, 0);
    layout->setSpacing(5);

    // Top bar: New Chat, History picker, Mode (API/CLI), Undo, Settings, Sessions rail toggle.
    auto* topBar = new QWidget(chatPane);
    topBar->setObjectName(QStringLiteral("AiTopBar"));
    topBar->setFixedHeight(28);
    auto* topLayout = new QHBoxLayout(topBar);
    topLayout->setContentsMargins(0, 0, 0, 0);
    topLayout->setSpacing(3);

    m_aiNewChatButton = new QToolButton(topBar);
    m_aiNewChatButton->setObjectName(QStringLiteral("AiTinyAction"));
    m_aiNewChatButton->setText(QStringLiteral("+ 新对话"));
    m_aiNewChatButton->setToolTip(QStringLiteral("开启新的多轮对话"));
    m_aiNewChatButton->setFixedHeight(22);
    m_aiNewChatButton->setCursor(Qt::PointingHandCursor);
    connect(m_aiNewChatButton, &QToolButton::clicked, this, [this]() {
        m_aiExtraRelPaths.clear();
        rebuildAiContextPills();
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
                    m_aiExtraRelPaths.clear();
                    rebuildAiContextPills();
                    emit aiSelectConversationRequested(id);
                });
            }
        }
        if (!m_aiActiveSessionId.isEmpty()) {
            menu.addSeparator();
            QAction* renameAct = menu.addAction(QStringLiteral("重命名当前对话…"));
            QAction* deleteAct = menu.addAction(QStringLiteral("删除当前对话"));
            QAction* exportAct = menu.addAction(QStringLiteral("将当前对话导出为笔记"));
            connect(renameAct, &QAction::triggered, this, [this]() {
                bool ok = false;
                QString currentTitle;
                for (const auto& s : m_aiSessions) {
                    if (s.first == m_aiActiveSessionId) {
                        currentTitle = s.second;
                        break;
                    }
                }
                const QString next = QInputDialog::getText(
                    this, QStringLiteral("重命名对话"), QStringLiteral("新标题:"),
                    QLineEdit::Normal, currentTitle, &ok).trimmed();
                if (ok && !next.isEmpty()) {
                    emit aiRenameConversationRequested(m_aiActiveSessionId, next);
                }
            });
            connect(deleteAct, &QAction::triggered, this, [this]() {
                emit aiDeleteConversationRequested(m_aiActiveSessionId);
            });
            connect(exportAct, &QAction::triggered, this, &MainWindow::aiExportConversationRequested);
        }
        menu.exec(QCursor::pos());
    });

    m_aiModeCombo = new QComboBox(topBar);
    m_aiModeCombo->setObjectName(QStringLiteral("AiModeCombo"));
    m_aiModeCombo->addItem(QStringLiteral("API"));
    m_aiModeCombo->addItem(QStringLiteral("CLI"));
    m_aiModeCombo->setFixedHeight(21);
    m_aiModeCombo->setMinimumWidth(48);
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
    m_aiUndoButton->setIconSize(QSize(14, 14));
    m_aiUndoButton->setFixedSize(22, 22);
    m_aiUndoButton->setToolTip(QStringLiteral("撤销上次 AI 修改"));
    connect(m_aiUndoButton, &QToolButton::clicked, this, [this]() {
        emit aiUndoRequested();
    });

    m_aiGearButton = new QToolButton(topBar);
    m_aiGearButton->setObjectName(QStringLiteral("IconButton"));
    m_aiGearButton->setIconSize(QSize(14, 14));
    m_aiGearButton->setFixedSize(22, 22);
    m_aiGearButton->setToolTip(QStringLiteral("Claudian 设置与连接测试"));
    connect(m_aiGearButton, &QToolButton::clicked, this, &MainWindow::openAiSettings);

    m_aiSessionsToggleBtn = new QToolButton(topBar);
    m_aiSessionsToggleBtn->setObjectName(QStringLiteral("IconButton"));
    m_aiSessionsToggleBtn->setIconSize(QSize(14, 14));
    m_aiSessionsToggleBtn->setFixedSize(22, 22);
    m_aiSessionsToggleBtn->setCheckable(true);
    m_aiSessionsToggleBtn->setChecked(true);
    m_aiSessionsToggleBtn->setToolTip(QStringLiteral("显示/隐藏 SESSIONS 会话侧栏"));
    connect(m_aiSessionsToggleBtn, &QToolButton::toggled, this, [this](bool visible) {
        if (m_aiSessionsPanel) {
            m_aiSessionsPanel->setVisible(visible);
        }
    });

    topLayout->addWidget(m_aiNewChatButton);
    topLayout->addWidget(m_aiHistoryButton);
    topLayout->addStretch();
    topLayout->addWidget(m_aiModeCombo);
    topLayout->addWidget(m_aiUndoButton);
    topLayout->addWidget(m_aiGearButton);
    topLayout->addWidget(m_aiSessionsToggleBtn);
    layout->addWidget(topBar);

    // Chat stream
    m_aiScroll = new QScrollArea(chatPane);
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
    m_aiStatusLabel = new QLabel(QStringLiteral("就绪"), chatPane);
    m_aiStatusLabel->setObjectName(QStringLiteral("AiStatus"));
    m_aiStatusLabel->setMinimumWidth(0);
    statusAndChips->addWidget(m_aiStatusLabel, 1);

    const QVector<QPair<QString, QString>> chipDefs = {
        {QStringLiteral("总结"), QStringLiteral("总结当前笔记的核心要点")},
        {QStringLiteral("双链"), QStringLiteral("分析并推荐与当前笔记相关的 [[双链]]")},
        {QStringLiteral("润色"), QStringLiteral("润色优化当前笔记的表达与结构")},
    };
    for (const auto& chip : chipDefs) {
        auto* button = new QToolButton(chatPane);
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

    // Unified Codex/Obsidian-style composer frame (input + model/context-ring/approval/send)
    m_aiComposerFrame = new QFrame(chatPane);
    m_aiComposerFrame->setObjectName(QStringLiteral("AiComposerFrame"));
    auto* compLayout = new QVBoxLayout(m_aiComposerFrame);
    compLayout->setContentsMargins(8, 6, 8, 6);
    compLayout->setSpacing(5);

    m_aiInput = new QTextEdit(m_aiComposerFrame);
    m_aiInput->setObjectName(QStringLiteral("AiInput"));
    m_aiInput->setPlaceholderText(QStringLiteral("请求修改、@提及文件、运行 /命令"));
    m_aiInput->setFrameShape(QFrame::NoFrame);
    m_aiInput->setFixedHeight(56);
    m_aiInput->installEventFilter(this);
    connect(m_aiInput, &QTextEdit::textChanged, this, &MainWindow::maybeShowAiInputPopup);
    compLayout->addWidget(m_aiInput);

    auto* sendRow = new QHBoxLayout();
    sendRow->setContentsMargins(0, 0, 0, 0);
    sendRow->setSpacing(5);

    m_aiModelBadge = new QToolButton(m_aiComposerFrame);
    m_aiModelBadge->setObjectName(QStringLiteral("AiModelBadge"));
    m_aiModelBadge->setFixedHeight(21);
    m_aiModelBadge->setCursor(Qt::PointingHandCursor);
    m_aiModelBadge->setToolTip(QStringLiteral("点击配置模型或切换预设"));
    connect(m_aiModelBadge, &QToolButton::clicked, this, &MainWindow::openAiSettings);

    m_aiContextRing = new AiContextRing(m_aiComposerFrame);

    m_aiApprovalCombo = new QComboBox(m_aiComposerFrame);
    m_aiApprovalCombo->setObjectName(QStringLiteral("AiApprovalCombo"));
    m_aiApprovalCombo->addItem(QStringLiteral("审阅卡片"));
    m_aiApprovalCombo->addItem(QStringLiteral("代我审批"));
    m_aiApprovalCombo->setFixedHeight(21);
    m_aiApprovalCombo->setToolTip(QStringLiteral("审阅卡片需确认后写盘；代我审批直接写入磁盘"));
    connect(m_aiApprovalCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int index) {
                const bool autoApply = (index == 1);
                if (m_aiConfig.autoApply == autoApply) {
                    return;
                }
                m_aiConfig.autoApply = autoApply;
                emit aiConfigChanged(m_aiConfig);
            });

    m_aiSendButton = new QToolButton(m_aiComposerFrame);
    m_aiSendButton->setObjectName(QStringLiteral("AiSendButton"));
    m_aiSendButton->setIconSize(QSize(15, 15));
    m_aiSendButton->setFixedSize(26, 22);
    m_aiSendButton->setCursor(Qt::PointingHandCursor);
    connect(m_aiSendButton, &QToolButton::clicked, this, &MainWindow::sendAiInput);

    sendRow->addWidget(m_aiModelBadge);
    sendRow->addWidget(m_aiContextRing);
    sendRow->addStretch();
    sendRow->addWidget(m_aiApprovalCombo);
    sendRow->addWidget(m_aiSendButton);
    compLayout->addLayout(sendRow);
    layout->addWidget(m_aiComposerFrame);

    // Bottom document context bar (active note pill + @mentions + linked toggle)
    auto* docBar = new QHBoxLayout();
    docBar->setContentsMargins(2, 0, 2, 0);
    docBar->setSpacing(4);
    m_aiContextBar = new QWidget(chatPane);
    auto* ctxLayout = new QHBoxLayout(m_aiContextBar);
    ctxLayout->setContentsMargins(0, 0, 0, 0);
    ctxLayout->setSpacing(4);

    m_aiLinkedBox = new QCheckBox(QStringLiteral("含关联"), chatPane);
    m_aiLinkedBox->setObjectName(QStringLiteral("AiToggle"));
    m_aiLinkedBox->setChecked(true);
    m_aiLinkedBox->setToolTip(QStringLiteral("附带当前笔记的出链与反链上下文"));
    connect(m_aiLinkedBox, &QCheckBox::toggled, this, [this](bool) {
        rebuildAiContextPills();
    });

    docBar->addWidget(m_aiContextBar, 1);
    docBar->addWidget(m_aiLinkedBox);
    layout->addLayout(docBar);

    // Right SESSIONS sidebar
    m_aiSessionsPanel = new AiSessionsPanel(m_aiBodySplitter);
    connect(m_aiSessionsPanel, &AiSessionsPanel::newSessionRequested, this, [this]() {
        m_aiExtraRelPaths.clear();
        rebuildAiContextPills();
        emit aiNewConversationRequested();
    });
    connect(m_aiSessionsPanel, &AiSessionsPanel::sessionSelected, this, [this](const QString& id) {
        m_aiExtraRelPaths.clear();
        rebuildAiContextPills();
        emit aiSelectConversationRequested(id);
    });
    connect(m_aiSessionsPanel, &AiSessionsPanel::renameSessionRequested,
            this, &MainWindow::aiRenameConversationRequested);
    connect(m_aiSessionsPanel, &AiSessionsPanel::toggleArchiveSessionRequested,
            this, &MainWindow::aiToggleArchiveConversationRequested);
    connect(m_aiSessionsPanel, &AiSessionsPanel::deleteSessionRequested,
            this, &MainWindow::aiDeleteConversationRequested);
    connect(m_aiSessionsPanel, &AiSessionsPanel::exportSessionRequested,
            this, &MainWindow::aiExportConversationRequested);

    m_aiBodySplitter->addWidget(chatPane);
    m_aiBodySplitter->addWidget(m_aiSessionsPanel);
    m_aiBodySplitter->setStretchFactor(0, 3);
    m_aiBodySplitter->setStretchFactor(1, 2);
    m_aiBodySplitter->setSizes({215, 145});
    outerLayout->addWidget(m_aiBodySplitter, 1);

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

    m_aiRenderTimer = new QTimer(this);
    m_aiRenderTimer->setSingleShot(true);
    m_aiRenderTimer->setInterval(60);
    connect(m_aiRenderTimer, &QTimer::timeout, this, &MainWindow::flushAiStreamRender);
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
    rebuildGlobalShortcuts();
}

void MainWindow::rebuildGlobalShortcuts()
{
    for (QShortcut* sc : m_dynamicShortcuts) {
        if (sc) {
            sc->setParent(nullptr);
            delete sc;
        }
    }
    m_dynamicShortcuts.clear();

    QSet<QString> boundKeys;
    auto bindCommand = [this, &boundKeys](const QString& cmdId, auto&& actionFn) {
        const QVector<QKeySequence> seqs = m_hotkeys.sequencesFor(cmdId);
        for (const QKeySequence& seq : seqs) {
            const QString portable = seq.toString(QKeySequence::PortableText);
            if (portable.isEmpty() || boundKeys.contains(portable)) {
                continue;
            }
            boundKeys.insert(portable);
            auto* shortcut = new QShortcut(seq, this);
            connect(shortcut, &QShortcut::activated, this, actionFn);
            m_dynamicShortcuts.push_back(shortcut);
        }
    };

    bindCommand(QStringLiteral("file-explorer:new-file"), [this]() { createNoteInFolderShortcut(); });
    bindCommand(QStringLiteral("file-explorer:move-file"), [this]() { moveCurrentNote(); });
    bindCommand(QStringLiteral("app:delete-file"), [this]() { deleteCurrentNote(); });
    bindCommand(QStringLiteral("switcher:open"), [this]() { openQuickSwitcher(); });
    bindCommand(QStringLiteral("command-palette:open"), [this]() { openCommandPalette(); });
    bindCommand(QStringLiteral("global-search:open"), [this]() { focusGlobalSearch(); });
    bindCommand(QStringLiteral("workspace:close"), [this]() { closeCurrentTab(); });
    bindCommand(QStringLiteral("workspace:undo-close-pane"), [this]() { reopenClosedTab(); });
    bindCommand(QStringLiteral("workspace:next-tab"), [this]() { nextTab(); });
    bindCommand(QStringLiteral("workspace:previous-tab"), [this]() { prevTab(); });
    for (int i = 1; i <= 8; ++i) {
        bindCommand(QStringLiteral("workspace:goto-tab-%1").arg(i), [this, i]() { gotoTabIndex(i - 1); });
    }
    bindCommand(QStringLiteral("workspace:goto-last-tab"), [this]() { gotoTabIndex(-1); });
    bindCommand(QStringLiteral("workspace:split-vertical"), [this]() { splitCurrentTabRight(); });
    bindCommand(QStringLiteral("workspace:split-horizontal"), [this]() { splitCurrentTabDown(); });
    bindCommand(QStringLiteral("workspace:toggle-pin"), [this]() { togglePinCurrentTab(); });
    bindCommand(QStringLiteral("app:go-back"), [this]() { goBack(); });
    bindCommand(QStringLiteral("app:go-forward"), [this]() { goForward(); });
    bindCommand(QStringLiteral("theme:toggle-light-dark"), [this]() { toggleTheme(); });
    bindCommand(QStringLiteral("editor:save-file"), [this]() { saveCurrentNote(); });
    bindCommand(QStringLiteral("markdown:toggle-preview"), [this]() {
        if (NoteTab* tab = currentNoteTab()) {
            tab->togglePreviewEditMode();
        }
    });
    bindCommand(QStringLiteral("graph:open"), [this]() { showGraphTab(); });
    bindCommand(QStringLiteral("daily-notes"), [this]() { openDailyNote(); });
    bindCommand(QStringLiteral("periodic-notes:open-daily-note"), [this]() { openDailyNote(); });
    bindCommand(QStringLiteral("periodic-notes:open-weekly-note"),
                [this]() { openPeriodicNote(QStringLiteral("weekly")); });
    bindCommand(QStringLiteral("periodic-notes:open-monthly-note"),
                [this]() { openPeriodicNote(QStringLiteral("monthly")); });
    bindCommand(QStringLiteral("periodic-notes:open-yearly-note"),
                [this]() { openPeriodicNote(QStringLiteral("yearly")); });
    bindCommand(QStringLiteral("random-note"), [this]() { openRandomNote(); });
    bindCommand(QStringLiteral("bookmarks:toggle-bookmark"), [this]() {
        if (!m_activeRelPath.isEmpty()) {
            toggleBookmarkForNote(m_activeRelPath);
        }
    });

    auto bindZoom = [this, &boundKeys](const QKeySequence& seq, auto&& fn) {
        const QString portable = seq.toString(QKeySequence::PortableText);
        if (portable.isEmpty() || boundKeys.contains(portable)) {
            return;
        }
        boundKeys.insert(portable);
        auto* shortcut = new QShortcut(seq, this);
        connect(shortcut, &QShortcut::activated, this, fn);
        m_dynamicShortcuts.push_back(shortcut);
    };
    bindZoom(QKeySequence(Qt::CTRL | Qt::Key_Equal), [this]() { setEditorZoom(m_editorZoom + 0.1); });
    bindZoom(QKeySequence(Qt::CTRL | Qt::Key_Plus), [this]() { setEditorZoom(m_editorZoom + 0.1); });
    bindZoom(QKeySequence(Qt::CTRL | Qt::Key_Minus), [this]() { setEditorZoom(m_editorZoom - 0.1); });
    bindZoom(QKeySequence(Qt::CTRL | Qt::Key_0), [this]() { setEditorZoom(1.0); });
}

void MainWindow::reloadHotkeysFromVault()
{
    m_hotkeys.loadFromVault(m_vaultRoot);
    rebuildGlobalShortcuts();
    for (QTabWidget* tabs : allPanes()) {
        if (!tabs) {
            continue;
        }
        for (int i = 0; i < tabs->count(); ++i) {
            if (auto* tab = qobject_cast<NoteTab*>(tabs->widget(i))) {
                tab->setHotkeys(m_hotkeys);
            }
        }
    }
}

void MainWindow::deleteCurrentNote()
{
    if (!m_activeRelPath.isEmpty()) {
        deleteNoteAt(m_activeRelPath);
    }
}

void MainWindow::gotoTabIndex(int index)
{
    QTabWidget* tabs = activeTabs();
    if (!tabs || tabs->count() == 0) {
        return;
    }
    const int target = (index < 0) ? (tabs->count() - 1) : index;
    if (target >= 0 && target < tabs->count()) {
        tabs->setCurrentIndex(target);
    }
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    emit aboutToClose();
    saveWindowLayout();
    QMainWindow::closeEvent(event);
}

QStringList MainWindow::openNoteRelPaths() const
{
    QStringList paths;
    for (QTabWidget* tabs : allPanes()) {
        if (!tabs) {
            continue;
        }
        for (int i = 0; i < tabs->count(); ++i) {
            if (auto* tab = qobject_cast<NoteTab*>(tabs->widget(i))) {
                if (!tab->relPath().isEmpty()) {
                    paths.push_back(tab->relPath());
                }
            }
        }
    }
    return paths;
}

void MainWindow::toggleSplitModeForCurrentNote()
{
    if (NoteTab* tab = currentNoteTab()) {
        tab->toggleSplitMode();
    }
}

void MainWindow::restoreWindowLayout()
{
    if (!qEnvironmentVariableIsSet("MINIOBSIDIAN_FORCE_SESSION_STORE")
        && (QStandardPaths::isTestModeEnabled()
            || qEnvironmentVariableIsSet("MINIOBSIDIAN_DISABLE_SESSION_STORE")
            || QCoreApplication::applicationName().startsWith(QLatin1String("test_")))) {
        return;
    }
    QSettings settings(QStringLiteral("MiniObsidianTeam"), QStringLiteral("MiniObsidian"));
    settings.beginGroup(QStringLiteral("Workspace"));
    const QByteArray geom = settings.value(QStringLiteral("windowGeometry")).toByteArray();
    if (!geom.isEmpty()) {
        restoreGeometry(geom);
    }
    const QByteArray split = settings.value(QStringLiteral("splitterState")).toByteArray();
    if (!split.isEmpty() && m_mainSplitter) {
        m_mainSplitter->restoreState(split);
    }
    const QByteArray rightSplit = settings.value(QStringLiteral("rightSplitterState")).toByteArray();
    if (!rightSplit.isEmpty() && m_rightSplitter) {
        m_rightSplitter->restoreState(rightSplit);
    }
    const int rTop = settings.value(QStringLiteral("rightTopPage"), 3).toInt();
    const int rBot = settings.value(QStringLiteral("rightBottomPage"), 1).toInt();
    selectRightTopPage(rTop);
    selectRightBottomPage(rBot);
    const bool railOpen = settings.value(QStringLiteral("aiSessionsRailVisible"), true).toBool();
    if (m_aiSessionsPanel) {
        m_aiSessionsPanel->setVisible(railOpen);
    }
    if (m_aiSessionsToggleBtn) {
        const QSignalBlocker blocker(m_aiSessionsToggleBtn);
        m_aiSessionsToggleBtn->setChecked(railOpen);
    }
    const QStringList pinned = settings.value(QStringLiteral("pinnedTabs")).toStringList();
    m_pinnedTabs = QSet<QString>(pinned.cbegin(), pinned.cend());
    const double savedZoom = settings.value(QStringLiteral("editorZoom"), 1.0).toDouble();
    m_editorZoom = qBound(0.6, savedZoom, 2.2);
    settings.endGroup();
    setEditorZoom(m_editorZoom);
}

void MainWindow::saveWindowLayout() const
{
    if (!qEnvironmentVariableIsSet("MINIOBSIDIAN_FORCE_SESSION_STORE")
        && (QStandardPaths::isTestModeEnabled()
            || qEnvironmentVariableIsSet("MINIOBSIDIAN_DISABLE_SESSION_STORE")
            || QCoreApplication::applicationName().startsWith(QLatin1String("test_")))) {
        return;
    }
    QSettings settings(QStringLiteral("MiniObsidianTeam"), QStringLiteral("MiniObsidian"));
    settings.beginGroup(QStringLiteral("Workspace"));
    settings.setValue(QStringLiteral("windowGeometry"), saveGeometry());
    if (m_mainSplitter) {
        settings.setValue(QStringLiteral("splitterState"), m_mainSplitter->saveState());
    }
    if (m_rightSplitter) {
        settings.setValue(QStringLiteral("rightSplitterState"), m_rightSplitter->saveState());
    }
    if (m_rightTopStack) {
        settings.setValue(QStringLiteral("rightTopPage"), m_rightTopStack->currentIndex());
    }
    if (m_rightBottomStack) {
        settings.setValue(QStringLiteral("rightBottomPage"), m_rightBottomStack->currentIndex());
    }
    if (m_aiSessionsPanel) {
        settings.setValue(QStringLiteral("aiSessionsRailVisible"), !m_aiSessionsPanel->isHidden());
    }
    settings.setValue(QStringLiteral("pinnedTabs"), QStringList(m_pinnedTabs.cbegin(), m_pinnedTabs.cend()));
    settings.setValue(QStringLiteral("editorZoom"), m_editorZoom);
    settings.endGroup();
    settings.sync();
}

void MainWindow::setEditorZoom(double scale)
{
    const double clamped = qBound(0.6, scale, 2.2);
    m_editorZoom = clamped;
    for (QTabWidget* tabs : allPanes()) {
        if (!tabs) {
            continue;
        }
        for (int i = 0; i < tabs->count(); ++i) {
            if (auto* tab = qobject_cast<NoteTab*>(tabs->widget(i))) {
                tab->setZoomScale(clamped);
            }
        }
    }
    if (qEnvironmentVariableIsSet("MINIOBSIDIAN_FORCE_SESSION_STORE")
        || (!QStandardPaths::isTestModeEnabled()
            && !qEnvironmentVariableIsSet("MINIOBSIDIAN_DISABLE_SESSION_STORE")
            && !QCoreApplication::applicationName().startsWith(QLatin1String("test_")))) {
        QSettings settings(QStringLiteral("MiniObsidianTeam"), QStringLiteral("MiniObsidian"));
        settings.beginGroup(QStringLiteral("Workspace"));
        settings.setValue(QStringLiteral("editorZoom"), m_editorZoom);
        settings.endGroup();
        settings.sync();
    }
}

void MainWindow::applyTheme()
{
    const ThemeColors& colors = m_colors;
    const QColor hover = blendColor(colors.panelBg, colors.text, colors.dark ? 0.08 : 0.07);
    const QColor selected = blendColor(colors.panelBg, colors.text, colors.dark ? 0.14 : 0.13);
    const QColor badgeBg = blendColor(colors.surface, colors.accent, colors.dark ? 0.22 : 0.14);
    const QColor badgeText = colors.dark ? colors.accentSoft : colors.accent.darker(115);
    const QColor bannerBg = blendColor(colors.surface, QColor(0xd9, 0x9b, 0x3c), colors.dark ? 0.16 : 0.14);
    const QColor bannerBorder = blendColor(colors.border, QColor(0xd9, 0x9b, 0x3c), colors.dark ? 0.26 : 0.24);
    const QColor bannerText = blendColor(colors.text, QColor(0xc8, 0x8a, 0x2b), 0.35);
    const QColor bannerAction = blendColor(colors.text, QColor(0xd9, 0x9b, 0x3c), 0.55);
    const QColor menuBg = blendColor(colors.panelBg, colors.editorBg, 0.55);
    const QColor aiUserBg = blendColor(colors.surface, colors.accent, colors.dark ? 0.26 : 0.18);
    const QColor aiUserText = colors.titleColor();
    const QColor aiAssistantBg = colors.surface;
    const QColor aiAssistantBorder = colors.border;
    const QColor aiCardBg = blendColor(colors.surface, colors.panelBg, 0.35);
    const QColor aiChipBg = blendColor(colors.surface, colors.panelBg, 0.25);
    const QColor aiChipBorder = colors.border;
    const QColor aiChipHover = hover;
    const QColor aiBadgeBg = badgeBg;
    const QColor aiBadgeText = badgeText;

    QString style = QString::fromUtf8(kStyleTemplatePart1)
        + QString::fromUtf8(kStyleTemplatePart2);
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

    if (m_workspace) {
        m_workspace->setTheme(m_colors);
    }
    for (QTabWidget* tabs : allPanes()) {
        if (!tabs) {
            continue;
        }
        for (int i = 0; i < tabs->count(); ++i) {
            if (auto* tab = qobject_cast<NoteTab*>(tabs->widget(i))) {
                tab->setTheme(m_colors);
            } else if (auto* baseView = qobject_cast<BaseViewWidget*>(tabs->widget(i))) {
                baseView->setTheme(m_colors);
            }
        }
    }
    if (m_graphView) {
        m_graphView->setTheme(m_colors);
    }
    if (m_outlinePanel) {
        m_outlinePanel->setTheme(m_colors);
    }
    if (m_journalCalendar) {
        m_journalCalendar->setTheme(m_colors);
    }
    if (m_aiSessionsPanel) {
        m_aiSessionsPanel->setTheme(m_colors);
    }
    if (m_aiContextRing) {
        m_aiContextRing->setTheme(m_colors);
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
        if (t.sourceTag != QStringLiteral("内置")) {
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
            if (t.sourceTag == QStringLiteral("内置")) {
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
        if (entry.first) {
            entry.first->setIcon(makeIcon(static_cast<UiIcon>(entry.second), iconColor));
        }
    }
    if (m_themeButton) {
        m_themeButton->setIcon(
            makeIcon(m_colors.dark ? UiIcon::Sun : UiIcon::Moon, iconColor));
    }
}

void MainWindow::showLeftPanel(int page)
{
    if (m_leftSidebar) {
        m_leftSidebar->show();
    }
    if (m_ribbonLeftBtn) {
        const QSignalBlocker blocker(m_ribbonLeftBtn);
        m_ribbonLeftBtn->setChecked(true);
    }
    if (m_leftSidebarStack && page >= 0 && page < m_leftSidebarStack->count()) {
        m_leftSidebarStack->setCurrentIndex(page);
    }
    for (int i = 0; i < m_panelButtons.size(); ++i) {
        if (m_panelButtons[i]) {
            m_panelButtons[i]->setChecked(i == page);
        }
    }
}

void MainWindow::toggleLeftSidebar()
{
    if (!m_leftSidebar) {
        return;
    }
    const bool nextVisible = m_leftSidebar->isHidden();
    m_leftSidebar->setVisible(nextVisible);
    if (m_ribbonLeftBtn) {
        const QSignalBlocker blocker(m_ribbonLeftBtn);
        m_ribbonLeftBtn->setChecked(nextVisible);
    }
}

void MainWindow::toggleRightPanel()
{
    if (!m_rightPanel) {
        return;
    }
    const bool nextVisible = m_rightPanel->isHidden();
    m_rightPanel->setVisible(nextVisible);
    if (m_ribbonRightBtn) {
        const QSignalBlocker blocker(m_ribbonRightBtn);
        m_ribbonRightBtn->setChecked(nextVisible);
    }
    if (m_tabRightToggleBtn) {
        const QSignalBlocker blocker(m_tabRightToggleBtn);
        m_tabRightToggleBtn->setChecked(nextVisible);
    }
}

void MainWindow::selectRightTopPage(int index)
{
    if (!m_rightTopStack || index < 0 || index >= m_rightTopStack->count()) {
        return;
    }
    m_rightTopStack->setCurrentIndex(index);
    for (int i = 0; i < m_rightTopButtons.size(); ++i) {
        if (m_rightTopButtons[i]) {
            const QSignalBlocker blocker(m_rightTopButtons[i]);
            m_rightTopButtons[i]->setChecked(i == index);
        }
    }
}

void MainWindow::selectRightBottomPage(int index)
{
    if (!m_rightBottomStack || index < 0 || index >= m_rightBottomStack->count()) {
        return;
    }
    m_rightBottomStack->setCurrentIndex(index);
    for (int i = 0; i < m_rightBottomButtons.size(); ++i) {
        if (m_rightBottomButtons[i]) {
            const QSignalBlocker blocker(m_rightBottomButtons[i]);
            m_rightBottomButtons[i]->setChecked(i == index);
        }
    }
}

void MainWindow::showRightPage(int page)
{
    if (m_rightPanel) {
        m_rightPanel->setVisible(true);
    }
    if (m_ribbonRightBtn) {
        const QSignalBlocker blocker(m_ribbonRightBtn);
        m_ribbonRightBtn->setChecked(true);
    }
    if (m_tabRightToggleBtn) {
        const QSignalBlocker blocker(m_tabRightToggleBtn);
        m_tabRightToggleBtn->setChecked(true);
    }
    switch (page) {
    case 0:
        selectRightTopPage(0);
        break;
    case 1:
        selectRightTopPage(3);
        break;
    case 2:
        selectRightBottomPage(1);
        break;
    case 3:
        selectRightBottomPage(0);
        break;
    default:
        selectRightTopPage(3);
        break;
    }
}

void MainWindow::showHelpDialog()
{
    QMessageBox::information(
        this,
        QStringLiteral("MiniObsidian 快捷键"),
        QStringLiteral(
            "• Ctrl+O：快速切换笔记\n"
            "• Ctrl+P：命令面板\n"
            "• Ctrl+N：新建笔记\n"
            "• Ctrl+E：切换阅读 / 实时预览\n"
            "• Ctrl+Shift+F：全局搜索\n"
            "• Ctrl+Shift+B：快速切换明暗主题\n"
            "• Alt+← / Alt+→：后退 / 前进\n"
            "• Ctrl++ / Ctrl+- / Ctrl+0：正文缩放"));
}

void MainWindow::openSettingsMenu()
{
    QMenu menu(this);
    menu.addAction(QStringLiteral("Claudian AI 设置与连接测试…"), this, &MainWindow::openAiSettings);
    menu.addAction(QStringLiteral("选择或导入主题…"), this, &MainWindow::openThemeMenu);
    menu.addAction(QStringLiteral("切换明 / 暗色主题\tCtrl+Shift+B"), this, &MainWindow::toggleTheme);
    menu.addSeparator();
    menu.addAction(QStringLiteral("切换或打开知识库目录…"), this, &MainWindow::chooseVaultDirectory);
    menu.exec(QCursor::pos());
}

void MainWindow::showGraphTab()
{
    createGraphTab();
    if (QTabWidget* pane = paneForWidget(m_graphPage)) {
        if (m_workspace) {
            m_workspace->setActivePane(pane);
        }
        pane->setCurrentWidget(m_graphPage);
    }
}

QWidget* MainWindow::createGraphPageWidget(QWidget* parent)
{
    auto* page = new QWidget(parent);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_graphView = new GraphView(page);
    m_graphView->setTheme(m_colors);
    m_graphView->setActiveNote(m_activeRelPath);
    if (!m_vaultRoot.isEmpty()) {
        m_graphView->setVaultRoot(m_vaultRoot);
        m_graphOptions = m_graphView->options();
    } else {
        m_graphView->setOptions(m_graphOptions);
    }
    m_graphView->setLoading(m_graphLoading);
    layout->addWidget(m_graphView);

    connect(m_graphView, &GraphView::noteSelected, this, &MainWindow::noteSelected);
    connect(m_graphView, &GraphView::wikilinkClicked, this, &MainWindow::wikilinkClicked);
    connect(m_graphView, &GraphView::tagNodeClicked, this, [this](const QString& tagName) {
        m_tagFilter = tagName;
        refreshSearchTagChip();
        showLeftPanel(1);
        emitCurrentSearch();
    });
    connect(m_graphView, &GraphView::graphOptionsChanged, this,
            [this](const GraphFilterOptions& options) {
                m_graphOptions = options;
                emit graphOptionsChanged(options);
            });

    m_graphPage = page;
    if (!m_graphData.nodes.isEmpty()) {
        m_graphView->setGraphData(m_graphData);
    }
    if (m_graphOptions.showTags || !qFuzzyCompare(m_graphOptions.centerStrength, 1.0)
        || !qFuzzyCompare(m_graphOptions.repelStrength, 1.0)
        || !qFuzzyCompare(m_graphOptions.linkDistance, 1.0)) {
        emit graphOptionsChanged(m_graphOptions);
    }
    return page;
}

void MainWindow::createGraphTab()
{
    if (m_graphPage) {
        return;
    }
    QTabWidget* targetPane = activeTabs() ? activeTabs() : primaryTabs();
    if (!targetPane) {
        return;
    }
    QWidget* page = createGraphPageWidget(targetPane);
    consumeWelcomePageInPane(targetPane);
    ++m_tabSwitchGuard;
    const int index = targetPane->addTab(page, QStringLiteral("图谱"));
    targetPane->setTabToolTip(index, QStringLiteral("全局图谱"));
    attachTabCloseButton(targetPane, index);
    --m_tabSwitchGuard;
}

void MainWindow::attachTabCloseButton(int index)
{
    attachTabCloseButton(primaryTabs(), index);
}

void MainWindow::attachTabCloseButton(QTabWidget* tabs, int index)
{
    if (!tabs) {
        return;
    }
    QWidget* page = tabs->widget(index);
    if (!page) {
        return;
    }

    auto* button = new QToolButton(tabs->tabBar());
    button->setObjectName(QStringLiteral("TabClose"));
    button->setIcon(makeIcon(UiIcon::Close));
    button->setIconSize(QSize(11, 11));
    button->setFixedSize(16, 16);
    connect(button, &QToolButton::clicked, this, [this, tabs, page]() {
        const int current = tabs->indexOf(page);
        if (current >= 0) {
            closeTabInPane(tabs, current);
        }
    });
    tabs->tabBar()->setTabButton(index, QTabBar::RightSide, button);
}

void MainWindow::refreshPinBadge(QTabWidget* tabs, int index)
{
    if (!tabs || index < 0 || index >= tabs->count()) {
        return;
    }
    auto* tab = qobject_cast<NoteTab*>(tabs->widget(index));
    if (!tab) {
        return;
    }
    const bool pinned = m_pinnedTabs.contains(tab->relPath());
    tabs->setTabText(index, pinned ? (QStringLiteral("📌 ") + tab->title()) : tab->title());
    if (pinned) {
        tabs->tabBar()->setTabButton(index, QTabBar::RightSide, nullptr);
    } else if (tabs->tabBar()->tabButton(index, QTabBar::RightSide) == nullptr) {
        attachTabCloseButton(tabs, index);
    }
}

void MainWindow::togglePinTab(QTabWidget* tabs, int index)
{
    if (!tabs || index < 0 || index >= tabs->count()) {
        return;
    }
    auto* tab = qobject_cast<NoteTab*>(tabs->widget(index));
    if (!tab || tab->relPath().isEmpty()) {
        return;
    }
    if (m_pinnedTabs.contains(tab->relPath())) {
        m_pinnedTabs.remove(tab->relPath());
    } else {
        m_pinnedTabs.insert(tab->relPath());
    }
    refreshPinBadge(tabs, index);
}

void MainWindow::togglePinCurrentTab()
{
    if (QTabWidget* tabs = activeTabs()) {
        togglePinTab(tabs, tabs->currentIndex());
    }
}

void MainWindow::splitCurrentTabRight()
{
    if (QTabWidget* tabs = activeTabs()) {
        moveTabToPane(tabs, tabs->currentIndex(), Qt::Horizontal);
    }
}

void MainWindow::splitCurrentTabDown()
{
    if (QTabWidget* tabs = activeTabs()) {
        moveTabToPane(tabs, tabs->currentIndex(), Qt::Vertical);
    }
}

int MainWindow::splitPaneCount() const
{
    return m_workspace ? m_workspace->paneCount() : 0;
}

void MainWindow::moveTabToPane(QTabWidget* source, int index, Qt::Orientation orientation)
{
    if (!m_workspace || !source || index < 0 || index >= source->count()) {
        return;
    }
    QWidget* page = source->widget(index);
    if (!page || page == m_welcomePage) {
        return;
    }
    QTabWidget* primary = primaryTabs();
    const bool allowEmptyPrimaryWelcome = (source == primary && source->count() == 1);
    if (source->count() <= 1 && !allowEmptyPrimaryWelcome) {
        return;
    }

    QTabWidget* dest = m_workspace->createSplitPaneFor(source, orientation);
    if (!dest) {
        return;
    }

    const QString text = source->tabText(index);
    const QString tip = source->tabToolTip(index);

    ++m_tabSwitchGuard;
    source->removeTab(index);
    const int destIdx = dest->addTab(page, text);
    dest->setTabToolTip(destIdx, tip);
    if (qobject_cast<NoteTab*>(page)) {
        refreshPinBadge(dest, destIdx);
    } else {
        attachTabCloseButton(dest, destIdx);
    }
    dest->setCurrentIndex(destIdx);
    m_workspace->setActivePane(dest);
    --m_tabSwitchGuard;

    if (source->count() == 0) {
        if (allowEmptyPrimaryWelcome) {
            createWelcomeTab();
        } else {
            m_workspace->pruneEmptyPane(source);
        }
    }
    refreshActiveNote();
    refreshOutline();
    updateStatusBar();
}

void MainWindow::moveTabToPrimaryPane(QTabWidget* source, int index)
{
    QTabWidget* dest = primaryTabs();
    if (!m_workspace || !source || !dest || source == dest
        || index < 0 || index >= source->count()) {
        return;
    }
    QWidget* page = source->widget(index);
    if (!page) {
        return;
    }

    const QString text = source->tabText(index);
    const QString tip = source->tabToolTip(index);

    ++m_tabSwitchGuard;
    source->removeTab(index);
    consumeWelcomePageInPane(dest);
    const int destIdx = dest->addTab(page, text);
    dest->setTabToolTip(destIdx, tip);
    if (qobject_cast<NoteTab*>(page)) {
        refreshPinBadge(dest, destIdx);
    } else {
        attachTabCloseButton(dest, destIdx);
    }
    dest->setCurrentIndex(destIdx);
    m_workspace->setActivePane(dest);
    --m_tabSwitchGuard;

    if (source->count() == 0) {
        m_workspace->pruneEmptyPane(source);
    }
    refreshActiveNote();
    refreshOutline();
    updateStatusBar();
}

void MainWindow::clearWorkspaceTabs(bool addWelcome)
{
    ++m_tabSwitchGuard;
    m_welcomePage = nullptr;
    m_graphPage = nullptr;
    m_graphView = nullptr;
    m_activeRelPath.clear();
    m_history.clear();
    m_historyIndex = -1;
    m_closedTabs.clear();
    m_charCount = 0;
    m_wordCount = 0;
    m_propCount = 0;
    m_outgoingCount = 0;
    m_incomingCount = 0;
    if (m_workspace) {
        m_workspace->resetToSinglePane();
    }
    --m_tabSwitchGuard;
    if (addWelcome) {
        createWelcomeTab();
    }
    refreshActiveNote();
    refreshOutline();
    updateStatusBar();
}

QJsonObject MainWindow::exportWorkspaceJson() const
{
    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("leftSidebarOpen"), m_leftSidebar && m_leftSidebar->isVisible());
    root.insert(QStringLiteral("leftSidebarPage"),
                m_leftSidebarStack ? m_leftSidebarStack->currentIndex() : 0);
    root.insert(QStringLiteral("rightPanelOpen"), m_rightPanel && m_rightPanel->isVisible());
    root.insert(QStringLiteral("rightTopPage"), m_rightTopStack ? m_rightTopStack->currentIndex() : 3);
    root.insert(QStringLiteral("rightBottomPage"), m_rightBottomStack ? m_rightBottomStack->currentIndex() : 1);
    root.insert(QStringLiteral("rightPanelPage"), m_rightBottomStack && m_rightBottomStack->currentIndex() == 1 ? 2 : 0);
    if (m_mainSplitter) {
        QJsonArray sizesArr;
        for (int sz : m_mainSplitter->sizes()) {
            sizesArr.append(sz);
        }
        root.insert(QStringLiteral("mainSplitterSizes"), sizesArr);
    }

    QStringList pinned(m_pinnedTabs.cbegin(), m_pinnedTabs.cend());
    pinned.sort();
    QJsonArray pinnedArr;
    for (const QString& p : pinned) {
        pinnedArr.append(p);
    }
    root.insert(QStringLiteral("pinnedTabs"), pinnedArr);
    root.insert(QStringLiteral("activeNote"), m_activeRelPath);

    if (m_workspace) {
        const QJsonObject layoutObj = m_workspace->saveLayoutTree([this](QWidget* page) -> QJsonObject {
            if (!page || page == m_welcomePage) {
                return {};
            }
            if (auto* noteTab = qobject_cast<NoteTab*>(page)) {
                if (noteTab->relPath().isEmpty()) {
                    return {};
                }
                QJsonObject o;
                o.insert(QStringLiteral("type"), QStringLiteral("note"));
                o.insert(QStringLiteral("file"), noteTab->relPath());
                return o;
            }
            if (auto* baseView = qobject_cast<BaseViewWidget*>(page)) {
                if (baseView->basePath().isEmpty()) {
                    return {};
                }
                QJsonObject o;
                o.insert(QStringLiteral("type"), QStringLiteral("base"));
                o.insert(QStringLiteral("file"), baseView->basePath());
                if (!baseView->viewName().isEmpty()) {
                    o.insert(QStringLiteral("view"), baseView->viewName());
                }
                return o;
            }
            if (page == m_graphPage) {
                QJsonObject o;
                o.insert(QStringLiteral("type"), QStringLiteral("graph"));
                return o;
            }
            const QString attRelPath = page->property("attachmentRelPath").toString();
            if (!attRelPath.isEmpty()) {
                QJsonObject o;
                o.insert(QStringLiteral("type"), QStringLiteral("attachment"));
                o.insert(QStringLiteral("file"), attRelPath);
                return o;
            }
            return {};
        });
        root.insert(QStringLiteral("layout"), layoutObj);
    }
    return root;
}

bool MainWindow::restoreWorkspaceJson(
    const QJsonObject& json,
    const std::function<bool(const QString&, NoteDocument*, QString*)>& loadNoteFn,
    const std::function<bool(const QString&, const QString&, BaseTableResult*)>& loadBaseFn)
{
    if (!m_workspace || json.isEmpty()) {
        return false;
    }

    QSet<QString> restoredPins;
    for (const QJsonValue& val : json.value(QStringLiteral("pinnedTabs")).toArray()) {
        const QString rel = val.toString().trimmed();
        if (!rel.isEmpty()) {
            restoredPins.insert(rel);
        }
    }
    m_pinnedTabs = restoredPins;

    if (m_leftSidebar && json.contains(QStringLiteral("leftSidebarOpen"))) {
        const bool leftOpen = json.value(QStringLiteral("leftSidebarOpen")).toBool(true);
        const int leftPage = json.value(QStringLiteral("leftSidebarPage")).toInt(0);
        if (m_leftSidebarStack && leftPage >= 0 && leftPage < m_leftSidebarStack->count()) {
            if (leftOpen) {
                showLeftPanel(leftPage);
            } else {
                m_leftSidebarStack->setCurrentIndex(leftPage);
            }
        }
        m_leftSidebar->setVisible(leftOpen);
        if (m_ribbonLeftBtn) {
            const QSignalBlocker blocker(m_ribbonLeftBtn);
            m_ribbonLeftBtn->setChecked(leftOpen);
        }
    }
    if (m_rightPanel && json.contains(QStringLiteral("rightPanelOpen"))) {
        const bool rightOpen = json.value(QStringLiteral("rightPanelOpen")).toBool(true);
        if (json.contains(QStringLiteral("rightTopPage"))) {
            selectRightTopPage(json.value(QStringLiteral("rightTopPage")).toInt(3));
        } else if (json.contains(QStringLiteral("rightPanelPage"))) {
            showRightPage(json.value(QStringLiteral("rightPanelPage")).toInt(0));
        }
        if (json.contains(QStringLiteral("rightBottomPage"))) {
            selectRightBottomPage(json.value(QStringLiteral("rightBottomPage")).toInt(1));
        }
        m_rightPanel->setVisible(rightOpen);
        if (m_ribbonRightBtn) {
            const QSignalBlocker blocker(m_ribbonRightBtn);
            m_ribbonRightBtn->setChecked(rightOpen);
        }
        if (m_tabRightToggleBtn) {
            const QSignalBlocker blocker(m_tabRightToggleBtn);
            m_tabRightToggleBtn->setChecked(rightOpen);
        }
    }
    if (m_mainSplitter && json.contains(QStringLiteral("mainSplitterSizes"))) {
        const QJsonArray arr = json.value(QStringLiteral("mainSplitterSizes")).toArray();
        if (arr.size() == m_mainSplitter->count()) {
            QList<int> sizes;
            int sum = 0;
            for (const QJsonValue& v : arr) {
                const int s = v.toInt(0);
                sizes.push_back(s);
                sum += s;
            }
            if (sum > 0) {
                m_mainSplitter->setSizes(sizes);
            }
        }
    }

    const QJsonObject layoutObj = json.value(QStringLiteral("layout")).toObject();
    if (layoutObj.isEmpty()) {
        return false;
    }

    ++m_tabSwitchGuard;
    clearWorkspaceTabs(false);

    QSet<QString> restoredNotes;
    QSet<QString> restoredBases;
    bool graphCreated = false;

    const bool ok = m_workspace->restoreLayoutTree(
        layoutObj,
        [&](QTabWidget* pane, const QJsonObject& spec, QString* outTitle, QString* outTooltip)
            -> QWidget* {
            const QString type = spec.value(QStringLiteral("type")).toString();
            if (type == QLatin1String("note") && loadNoteFn) {
                const QString relPath = spec.value(QStringLiteral("file")).toString().trimmed();
                if (relPath.isEmpty() || restoredNotes.contains(relPath)) {
                    return nullptr;
                }
                NoteDocument doc;
                QString previewMd;
                if (!loadNoteFn(relPath, &doc, &previewMd) || doc.meta.relPath.isEmpty()) {
                    return nullptr;
                }
                restoredNotes.insert(doc.meta.relPath);
                NoteTab* tab = createNoteTabWidget(doc, previewMd, pane);
                if (outTitle) {
                    *outTitle = tab->title();
                }
                if (outTooltip) {
                    *outTooltip = doc.meta.relPath;
                }
                return tab;
            }
            if (type == QLatin1String("base") && loadBaseFn) {
                const QString relPath = spec.value(QStringLiteral("file")).toString().trimmed();
                const QString viewName = spec.value(QStringLiteral("view")).toString();
                if (relPath.isEmpty() || restoredBases.contains(relPath)) {
                    return nullptr;
                }
                BaseTableResult baseRes;
                if (!loadBaseFn(relPath, viewName, &baseRes) || baseRes.basePath.isEmpty()) {
                    return nullptr;
                }
                restoredBases.insert(baseRes.basePath);
                BaseViewWidget* bv = createBaseViewWidget(baseRes, pane);
                if (outTitle) {
                    *outTitle = QFileInfo(baseRes.basePath).fileName();
                }
                if (outTooltip) {
                    *outTooltip = baseRes.basePath;
                }
                return bv;
            }
            if (type == QLatin1String("graph") && !graphCreated) {
                graphCreated = true;
                QWidget* page = createGraphPageWidget(pane);
                if (outTitle) {
                    *outTitle = QStringLiteral("图谱");
                }
                if (outTooltip) {
                    *outTooltip = QStringLiteral("全局图谱");
                }
                return page;
            }
            if (type == QLatin1String("attachment")) {
                const QString relPath = spec.value(QStringLiteral("file")).toString().trimmed();
                if (relPath.isEmpty()) {
                    return nullptr;
                }
                QWidget* viewer = createAttachmentWidget(relPath, pane);
                if (!viewer) {
                    return nullptr;
                }
                if (outTitle) {
                    *outTitle = QFileInfo(relPath).fileName();
                }
                if (outTooltip) {
                    *outTooltip = relPath;
                }
                return viewer;
            }
            return nullptr;
        },
        [this](QTabWidget* pane, int index) {
            if (qobject_cast<NoteTab*>(pane->widget(index))) {
                attachTabCloseButton(pane, index);
                refreshPinBadge(pane, index);
            } else {
                attachTabCloseButton(pane, index);
            }
        });

    if (!ok) {
        --m_tabSwitchGuard;
        createWelcomeTab();
        refreshActiveNote();
        refreshOutline();
        updateStatusBar();
        return false;
    }

    --m_tabSwitchGuard;
    refreshActiveNote();
    if (!m_activeRelPath.isEmpty()) {
        recordHistory(m_activeRelPath);
    }
    refreshOutline();
    updateStatusBar();
    return true;
}

void MainWindow::showTabContextMenu(QTabWidget* tabs, const QPoint& pos)
{
    if (!tabs) {
        return;
    }
    const int index = tabs->tabBar()->tabAt(pos);
    if (index < 0) {
        return;
    }
    QWidget* page = tabs->widget(index);
    auto* noteTab = qobject_cast<NoteTab*>(page);
    const QString relPath = noteTab ? noteTab->relPath()
                                    : page->property("attachmentRelPath").toString();

    QMenu menu(this);
    QAction* pinAct = nullptr;
    if (noteTab) {
        pinAct = menu.addAction(m_pinnedTabs.contains(relPath) ? QStringLiteral("取消固定标签")
                                                               : QStringLiteral("固定标签"));
        menu.addSeparator();
    }

    const bool canSplit = (page != m_welcomePage)
        && (tabs->count() > 1 || tabs == primaryTabs());
    QAction* splitRightAct = canSplit ? menu.addAction(QStringLiteral("向右分屏")) : nullptr;
    QAction* splitDownAct = canSplit ? menu.addAction(QStringLiteral("向下分屏")) : nullptr;
    QAction* movePrimaryAct = (tabs != primaryTabs() && page != m_welcomePage)
        ? menu.addAction(QStringLiteral("移回主标签栏"))
        : nullptr;

    menu.addSeparator();
    QAction* bookmarkAct = !relPath.isEmpty()
        ? menu.addAction(isNoteBookmarked(relPath) ? QStringLiteral("取消书签")
                                                   : QStringLiteral("加入书签"))
        : nullptr;
    QAction* closeOtherAct = menu.addAction(QStringLiteral("关闭其他标签"));
    QAction* closeRightAct = menu.addAction(QStringLiteral("关闭右侧标签"));

    QAction* copyWikiAct = nullptr;
    QAction* copyPathAct = nullptr;
    QAction* revealExplorerAct = nullptr;
    if (!relPath.isEmpty()) {
        menu.addSeparator();
        if (noteTab) {
            copyWikiAct = menu.addAction(QStringLiteral("复制 [[双链]]"));
        }
        copyPathAct = menu.addAction(QStringLiteral("复制相对路径"));
        revealExplorerAct = menu.addAction(QStringLiteral("在资源管理器中显示"));
    }

    QAction* chosen = menu.exec(tabs->tabBar()->mapToGlobal(pos));
    if (!chosen) {
        return;
    }
    if (pinAct && chosen == pinAct) {
        togglePinTab(tabs, index);
    } else if (bookmarkAct && chosen == bookmarkAct) {
        toggleBookmarkForNote(relPath);
    } else if (splitRightAct && chosen == splitRightAct) {
        moveTabToPane(tabs, index, Qt::Horizontal);
    } else if (splitDownAct && chosen == splitDownAct) {
        moveTabToPane(tabs, index, Qt::Vertical);
    } else if (movePrimaryAct && chosen == movePrimaryAct) {
        moveTabToPrimaryPane(tabs, index);
    } else if (chosen == closeOtherAct) {
        for (int i = tabs->count() - 1; i >= 0; --i) {
            if (i == index) {
                continue;
            }
            if (auto* nt = qobject_cast<NoteTab*>(tabs->widget(i))) {
                if (m_pinnedTabs.contains(nt->relPath())) {
                    continue;
                }
            }
            closeTabInPane(tabs, i);
        }
    } else if (chosen == closeRightAct) {
        for (int i = tabs->count() - 1; i > index; --i) {
            if (auto* nt = qobject_cast<NoteTab*>(tabs->widget(i))) {
                if (m_pinnedTabs.contains(nt->relPath())) {
                    continue;
                }
            }
            closeTabInPane(tabs, i);
        }
    } else if (copyWikiAct && chosen == copyWikiAct) {
        if (QClipboard* cb = QApplication::clipboard()) {
            cb->setText(QStringLiteral("[[%1]]").arg(noteTitleFromPath(relPath)));
        }
    } else if (copyPathAct && chosen == copyPathAct) {
        if (QClipboard* cb = QApplication::clipboard()) {
            cb->setText(relPath);
        }
    } else if (revealExplorerAct && chosen == revealExplorerAct && !m_vaultRoot.isEmpty()) {
        const QString absPath = QDir(m_vaultRoot).filePath(relPath);
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(absPath).absolutePath()));
    }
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
    bool isAttachment = false;
    bool isFolder = false;
    if (item) {
        relPath = item->data(0, Qt::UserRole).toString();
        isAttachment = item->data(0, Qt::UserRole + 2).toBool();
        if (relPath.isEmpty()) {
            isFolder = true;
            folder = item->data(0, Qt::UserRole + 1).toString();
        } else {
            folder = item->parent() ? item->parent()->data(0, Qt::UserRole + 1).toString() : QString();
        }
    }

    QMenu menu(this);
    QAction* newNoteAction = menu.addAction(QStringLiteral("新建笔记"));
    QAction* newFolderAction = menu.addAction(QStringLiteral("新建文件夹…"));
    QAction* renameAction = (!relPath.isEmpty() && !isAttachment)
        ? menu.addAction(QStringLiteral("重命名"))
        : nullptr;
    QAction* renameFolderAction = (isFolder && !folder.isEmpty())
        ? menu.addAction(QStringLiteral("重命名文件夹…"))
        : nullptr;
    QAction* bookmarkAction = (!relPath.isEmpty() && !isFolder)
        ? menu.addAction(isNoteBookmarked(relPath) ? QStringLiteral("取消书签")
                                                   : QStringLiteral("加入书签"))
        : nullptr;
    QAction* revealAction = (!relPath.isEmpty() || !folder.isEmpty())
        ? menu.addAction(QStringLiteral("在资源管理器中显示"))
        : nullptr;
    QAction* deleteAction = (!relPath.isEmpty() && !isAttachment)
        ? menu.addAction(QStringLiteral("删除（移入回收站）"))
        : nullptr;
    QAction* deleteFolderAction = (isFolder && !folder.isEmpty())
        ? menu.addAction(QStringLiteral("删除文件夹（移入回收站）"))
        : nullptr;
    menu.addSeparator();
    QAction* openDirAction = menu.addAction(QStringLiteral("打开知识库目录…"));

    QAction* chosen = menu.exec(m_fileTree->viewport()->mapToGlobal(pos));
    if (!chosen) {
        return;
    }

    if (chosen == newNoteAction) {
        createNoteInFolder(folder);
    } else if (chosen == newFolderAction) {
        createFolderIn(folder);
    } else if (renameAction && chosen == renameAction) {
        renameNoteAt(relPath);
    } else if (renameFolderAction && chosen == renameFolderAction) {
        renameFolderAt(folder);
    } else if (bookmarkAction && chosen == bookmarkAction) {
        toggleBookmarkForNote(relPath);
    } else if (revealAction && chosen == revealAction && !m_vaultRoot.isEmpty()) {
        const QString abs = QDir(m_vaultRoot).filePath(!relPath.isEmpty() ? relPath : folder);
        const QFileInfo fi(abs);
        QDesktopServices::openUrl(
            QUrl::fromLocalFile(fi.isDir() ? fi.absoluteFilePath() : fi.absolutePath()));
    } else if (deleteAction && chosen == deleteAction) {
        deleteNoteAt(relPath);
    } else if (deleteFolderAction && chosen == deleteFolderAction) {
        deleteFolderAt(folder);
    } else if (chosen == openDirAction) {
        chooseVaultDirectory();
    }
}

void MainWindow::createFolderIn(const QString& parentFolder)
{
    bool confirmed = false;
    const QString name = QInputDialog::getText(
        this, QStringLiteral("新建文件夹"), QStringLiteral("文件夹名称"),
        QLineEdit::Normal, QString(), &confirmed);
    QString clean = name.trimmed();
    clean.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (clean.startsWith(QLatin1Char('/'))) clean.remove(0, 1);
    while (clean.endsWith(QLatin1Char('/'))) clean.chop(1);
    if (!confirmed || clean.isEmpty()) {
        return;
    }
    const QString fullFolder = parentFolder.isEmpty() ? clean : (parentFolder + QLatin1Char('/') + clean);
    m_createdFolders.insert(fullFolder);
    emit createFolderRequested(fullFolder);
}

void MainWindow::renameFolderAt(const QString& oldFolder)
{
    if (oldFolder.isEmpty()) {
        return;
    }
    const QString curName = QFileInfo(oldFolder).fileName();
    bool confirmed = false;
    const QString nextName = QInputDialog::getText(
        this, QStringLiteral("重命名文件夹"), QStringLiteral("新名称"),
        QLineEdit::Normal, curName, &confirmed);
    QString clean = nextName.trimmed();
    clean.replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (!confirmed || clean.isEmpty() || clean == curName) {
        return;
    }
    const QString parent = QFileInfo(oldFolder).path();
    const QString newFolder = (parent == QLatin1String(".") || parent.isEmpty())
        ? clean
        : (parent + QLatin1Char('/') + clean);
    m_createdFolders.remove(oldFolder);
    m_createdFolders.insert(newFolder);
    emit renameFolderRequested(oldFolder, newFolder);
}

void MainWindow::deleteFolderAt(const QString& relFolder)
{
    if (relFolder.isEmpty()) {
        return;
    }
    if (shouldPromptBeforeDelete()) {
        const auto answer = QMessageBox::question(
            this, QStringLiteral("删除文件夹"),
            QStringLiteral("确定将文件夹「%1」移入回收站？").arg(relFolder));
        if (answer != QMessageBox::Yes) {
            return;
        }
    }
    m_createdFolders.remove(relFolder);
    emit deleteFolderRequested(relFolder);
}

void MainWindow::revealActiveNoteInTree()
{
    if (!m_fileTree || m_activeRelPath.isEmpty()) {
        return;
    }
    showLeftPanel(0);
    std::function<QTreeWidgetItem*(QTreeWidgetItem*)> findItem =
        [&](QTreeWidgetItem* node) -> QTreeWidgetItem* {
            if (!node) {
                return nullptr;
            }
            if (node->data(0, Qt::UserRole).toString() == m_activeRelPath) {
                return node;
            }
            for (int i = 0; i < node->childCount(); ++i) {
                if (QTreeWidgetItem* hit = findItem(node->child(i))) {
                    return hit;
                }
            }
            return nullptr;
        };
    for (int i = 0; i < m_fileTree->topLevelItemCount(); ++i) {
        if (QTreeWidgetItem* hit = findItem(m_fileTree->topLevelItem(i))) {
            for (QTreeWidgetItem* p = hit->parent(); p; p = p->parent()) {
                p->setExpanded(true);
            }
            m_fileTree->setCurrentItem(hit);
            m_fileTree->scrollToItem(hit);
            return;
        }
    }
}

void MainWindow::applyFileTreeFilter()
{
    if (!m_fileTree) {
        return;
    }
    const QString needle = m_fileFilterEdit ? m_fileFilterEdit->text().trimmed() : QString();
    std::function<bool(QTreeWidgetItem*)> applyNode = [&](QTreeWidgetItem* node) -> bool {
        if (!node) {
            return false;
        }
        const bool isFolder = node->data(0, Qt::UserRole).toString().isEmpty();
        if (!isFolder) {
            const QString rel = node->data(0, Qt::UserRole).toString();
            const bool match = needle.isEmpty()
                || node->text(0).contains(needle, Qt::CaseInsensitive)
                || rel.contains(needle, Qt::CaseInsensitive);
            node->setHidden(!match);
            return match;
        }
        bool anyChildVisible = false;
        for (int i = 0; i < node->childCount(); ++i) {
            if (applyNode(node->child(i))) {
                anyChildVisible = true;
            }
        }
        const bool folderSelfMatch = needle.isEmpty()
            || node->text(0).contains(needle, Qt::CaseInsensitive);
        const bool visible = folderSelfMatch || anyChildVisible;
        node->setHidden(!visible);
        if (!needle.isEmpty() && anyChildVisible) {
            node->setExpanded(true);
        }
        return visible;
    };
    for (int i = 0; i < m_fileTree->topLevelItemCount(); ++i) {
        applyNode(m_fileTree->topLevelItem(i));
    }
}

QWidget* MainWindow::createAttachmentWidget(const QString& relPath, QWidget* parent) const
{
    if (m_vaultRoot.isEmpty() || relPath.isEmpty()) {
        return nullptr;
    }
    const QString absPath = QDir(m_vaultRoot).filePath(relPath);
    if (!QFileInfo::exists(absPath)) {
        return nullptr;
    }
    const QString ext = QFileInfo(absPath).suffix().toLower();
    const bool isPdf = (ext == QLatin1String("pdf"));
    const bool isSvg = (ext == QLatin1String("svg"));
    const bool isImg = (ext == QLatin1String("png") || ext == QLatin1String("jpg")
                        || ext == QLatin1String("jpeg") || ext == QLatin1String("gif")
                        || ext == QLatin1String("webp") || ext == QLatin1String("bmp")
                        || isSvg);

    QWidget* viewer = nullptr;
    if (isPdf) {
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
        if (WebNoteEditor::isRuntimeEnabled()) {
            auto* web = new QWebEngineView(parent);
            if (QWebEngineSettings* st = web->settings()) {
                st->setAttribute(QWebEngineSettings::PdfViewerEnabled, true);
                st->setAttribute(QWebEngineSettings::PluginsEnabled, true);
            }
            web->load(QUrl::fromLocalFile(absPath));
            viewer = web;
        }
#else
        Q_UNUSED(parent);
#endif
    } else if (isSvg) {
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
        if (WebNoteEditor::isRuntimeEnabled()) {
            auto* web = new QWebEngineView(parent);
            if (QWebEngineSettings* st = web->settings()) {
                st->setAttribute(QWebEngineSettings::JavascriptEnabled, false);
                st->setAttribute(QWebEngineSettings::LocalContentCanAccessRemoteUrls, false);
                st->setAttribute(QWebEngineSettings::LocalContentCanAccessFileUrls, true);
            }
            web->load(QUrl::fromLocalFile(absPath));
            viewer = web;
        }
#endif
    }

    if (!viewer && isImg) {
        auto* scroll = new QScrollArea(parent);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        auto* lbl = new QLabel(scroll);
        lbl->setAlignment(Qt::AlignCenter);
        const QPixmap pm(absPath);
        if (!pm.isNull()) {
            lbl->setPixmap(pm);
        } else {
            lbl->setText(QStringLiteral("无法加载图片: ") + relPath);
        }
        scroll->setWidget(lbl);
        viewer = scroll;
    }

    if (viewer) {
        viewer->setProperty("attachmentRelPath", relPath);
    }
    return viewer;
}

void MainWindow::openAttachmentTab(const QString& relPath)
{
    if (m_vaultRoot.isEmpty() || relPath.isEmpty()) {
        return;
    }
    const QString absPath = QDir(m_vaultRoot).filePath(relPath);
    if (!QFileInfo::exists(absPath)) {
        return;
    }

    for (QTabWidget* pane : allPanes()) {
        if (!pane) {
            continue;
        }
        for (int i = 0; i < pane->count(); ++i) {
            if (pane->widget(i)->property("attachmentRelPath").toString() == relPath) {
                if (m_workspace) {
                    m_workspace->setActivePane(pane);
                }
                pane->setCurrentIndex(i);
                return;
            }
        }
    }

    if (QFileInfo(absPath).suffix().toLower() == QLatin1String("base")) {
        emit baseTableRequested(relPath, {});
        return;
    }

    QTabWidget* tabs = activeTabs();
    QWidget* viewer = createAttachmentWidget(relPath, tabs);
    if (!viewer) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(absPath));
        return;
    }

    consumeWelcomePageInPane(tabs);
    ++m_tabSwitchGuard;
    const int idx = tabs->addTab(viewer, QFileInfo(relPath).fileName());
    tabs->setTabToolTip(idx, relPath);
    attachTabCloseButton(tabs, idx);
    tabs->setCurrentIndex(idx);
    --m_tabSwitchGuard;
}

BaseViewWidget* MainWindow::createBaseViewWidget(const BaseTableResult& result, QWidget* parent)
{
    auto* baseView = new BaseViewWidget(parent);
    baseView->setVaultRoot(m_vaultRoot);
    baseView->setTheme(m_colors);
    connect(baseView, &BaseViewWidget::noteSelected, this, &MainWindow::noteSelected);
    connect(baseView, &BaseViewWidget::viewRequested, this, &MainWindow::baseTableRequested);
    baseView->setBaseResult(result);
    return baseView;
}

void MainWindow::openBaseTableTab(const BaseTableResult& result)
{
    if (result.basePath.isEmpty()) {
        return;
    }

    QTabWidget* targetPane = activeTabs();
    BaseViewWidget* baseView = nullptr;
    int existingIndex = -1;
    for (QTabWidget* pane : allPanes()) {
        if (!pane) {
            continue;
        }
        for (int i = 0; i < pane->count(); ++i) {
            auto* existing = qobject_cast<BaseViewWidget*>(pane->widget(i));
            if (existing && existing->basePath() == result.basePath) {
                targetPane = pane;
                baseView = existing;
                existingIndex = i;
                break;
            }
        }
        if (baseView) {
            break;
        }
    }

    if (!baseView) {
        baseView = createBaseViewWidget(result, targetPane);
        consumeWelcomePageInPane(targetPane);
        ++m_tabSwitchGuard;
        existingIndex = targetPane->addTab(baseView, QFileInfo(result.basePath).fileName());
        targetPane->setTabToolTip(existingIndex, result.basePath);
        attachTabCloseButton(targetPane, existingIndex);
        --m_tabSwitchGuard;
    } else {
        baseView->setBaseResult(result);
    }

    if (m_workspace) {
        m_workspace->setActivePane(targetPane);
    }
    ++m_tabSwitchGuard;
    targetPane->setCurrentIndex(existingIndex);
    --m_tabSwitchGuard;
}

QVector<QPair<QString, QString>> MainWindow::openBaseViews() const
{
    QVector<QPair<QString, QString>> views;
    for (QTabWidget* pane : allPanes()) {
        if (!pane) {
            continue;
        }
        for (int i = 0; i < pane->count(); ++i) {
            if (auto* bv = qobject_cast<BaseViewWidget*>(pane->widget(i))) {
                const QString bp = bv->basePath();
                if (!bp.isEmpty()) {
                    views.append({bp, bv->viewName()});
                }
            }
        }
    }
    return views;
}

void MainWindow::updateOpenBaseTableTab(const miniobsidian::BaseTableResult& result)
{
    if (result.basePath.isEmpty()) {
        return;
    }
    for (QTabWidget* pane : allPanes()) {
        if (!pane) {
            continue;
        }
        for (int i = 0; i < pane->count(); ++i) {
            if (auto* bv = qobject_cast<BaseViewWidget*>(pane->widget(i))) {
                if (bv->basePath() == result.basePath) {
                    bv->setBaseResult(result);
                }
            }
        }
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

    if (!shouldPromptBeforeDelete()) {
        emit deleteNoteRequested(relPath);
        return;
    }

    const auto answer = QMessageBox::question(
        this, QStringLiteral("删除"),
        QStringLiteral("确定删除「%1」？").arg(noteTitleFromPath(relPath)));
    if (answer == QMessageBox::Yes) {
        emit deleteNoteRequested(relPath);
    }
}

QJsonObject MainWindow::readObsidianAppConfig() const
{
    if (m_vaultRoot.trimmed().isEmpty()) {
        return {};
    }
    QFile f(QDir(m_vaultRoot).filePath(QStringLiteral(".obsidian/app.json")));
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    return doc.isObject() ? doc.object() : QJsonObject{};
}

QString MainWindow::defaultNewNoteFolder() const
{
    const QJsonObject cfg = readObsidianAppConfig();
    if (cfg.isEmpty()) {
        return {};
    }
    const QString loc = cfg.value(QStringLiteral("newFileLocation")).toString().trimmed().toLower();
    if (loc == QLatin1String("folder")) {
        QString folder = cfg.value(QStringLiteral("newFileFolderPath")).toString().trimmed();
        folder.replace(QLatin1Char('\\'), QLatin1Char('/'));
        while (folder.startsWith(QLatin1Char('/'))) {
            folder.remove(0, 1);
        }
        while (folder.endsWith(QLatin1Char('/'))) {
            folder.chop(1);
        }
        return folder;
    }
    if (loc == QLatin1String("current") && !m_activeRelPath.isEmpty()) {
        const QString dir = QFileInfo(m_activeRelPath).path();
        return (dir == QLatin1String(".")) ? QString() : dir;
    }
    return {};
}

bool MainWindow::shouldPromptBeforeDelete() const
{
    const QJsonObject cfg = readObsidianAppConfig();
    return cfg.value(QStringLiteral("promptDelete")).toBool(true);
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
    openJournalForDate(QDate::currentDate());
}

void MainWindow::openJournalForDate(const QDate& date)
{
    if (!date.isValid()) {
        return;
    }
    const QString existing = m_journalPathByDate.value(date);
    if (!existing.isEmpty() && m_knownNotes.contains(existing)) {
        emit noteSelected(existing);
        return;
    }

    const DailyNotesSettings cfg = readDailyNotesSettings(m_vaultRoot);
    const QString dateStr = date.toString(cfg.format);
    const QString fileName = (dateStr.isEmpty()
                                  ? date.toString(QStringLiteral("yyyy-MM-dd"))
                                  : dateStr)
        + QStringLiteral(".md");
    const QString path = cfg.folder.isEmpty() ? fileName : (cfg.folder + QLatin1Char('/') + fileName);
    if (m_knownNotes.contains(path)) {
        emit noteSelected(path);
        return;
    }

    QString tpl = cfg.templatePath;
    if (!m_vaultRoot.isEmpty() && !QFileInfo::exists(QDir(m_vaultRoot).filePath(tpl))) {
        for (const QString& candidate : m_templateRelPaths) {
            if (candidate.contains(QStringLiteral("日记"), Qt::CaseInsensitive)
                || candidate.contains(QStringLiteral("daily"), Qt::CaseInsensitive)) {
                tpl = candidate;
                break;
            }
        }
    }
    emit createNoteRequested(path, tpl);
}

void MainWindow::openWeeklyNoteFor(int isoYear, int isoWeek)
{
    const DailyNotesSettings cfg = readDailyNotesSettings(m_vaultRoot);
    QString parentRoot;
    const int slash = cfg.folder.lastIndexOf(QLatin1Char('/'));
    if (slash > 0) {
        parentRoot = cfg.folder.left(slash);
    }
    auto resolvePeriodFolder = [&](const QStringList& candidates, const QString& fallback) {
        for (const QString& sub : candidates) {
            const QString candidate = parentRoot.isEmpty() ? sub : (parentRoot + QLatin1Char('/') + sub);
            if (!m_vaultRoot.isEmpty()
                && QFileInfo(QDir(m_vaultRoot).filePath(candidate)).isDir()) {
                return candidate;
            }
            if (m_folderCounts.contains(candidate)) {
                return candidate;
            }
        }
        return fallback;
    };

    const QString folder = resolvePeriodFolder({QStringLiteral("02. 周记"), QStringLiteral("周记")},
                                               QStringLiteral("周记"));
    const QString fileName = QStringLiteral("%1-W%2.md").arg(isoYear).arg(isoWeek, 2, 10, QLatin1Char('0'));
    const QString path = folder.isEmpty() ? fileName : (folder + QLatin1Char('/') + fileName);
    if (m_knownNotes.contains(path)) {
        emit noteSelected(path);
        return;
    }
    emit createNoteRequested(path, QString());
}

void MainWindow::openPeriodicNote(const QString& period)
{
    if (period == QLatin1String("weekly")) {
        const QDate today = QDate::currentDate();
        int weekYear = today.year();
        const int weekNum = today.weekNumber(&weekYear);
        openWeeklyNoteFor(weekYear, weekNum);
        return;
    }

    const DailyNotesSettings cfg = readDailyNotesSettings(m_vaultRoot);
    QString parentRoot;
    const int slash = cfg.folder.lastIndexOf(QLatin1Char('/'));
    if (slash > 0) {
        parentRoot = cfg.folder.left(slash);
    }

    auto resolvePeriodFolder = [&](const QStringList& candidates, const QString& fallback) {
        for (const QString& sub : candidates) {
            const QString candidate = parentRoot.isEmpty() ? sub : (parentRoot + QLatin1Char('/') + sub);
            if (!m_vaultRoot.isEmpty()
                && QFileInfo(QDir(m_vaultRoot).filePath(candidate)).isDir()) {
                return candidate;
            }
            if (m_folderCounts.contains(candidate)) {
                return candidate;
            }
        }
        return fallback;
    };

    const QDate today = QDate::currentDate();
    QString folder;
    QString fileName;
    if (period == QLatin1String("monthly")) {
        folder = resolvePeriodFolder({QStringLiteral("03. 月记"), QStringLiteral("月记")},
                                     QStringLiteral("月记"));
        fileName = today.toString(QStringLiteral("yyyy-MM")) + QStringLiteral(".md");
    } else {
        folder = resolvePeriodFolder({QStringLiteral("04. 年记"), QStringLiteral("年记")},
                                     QStringLiteral("年记"));
        fileName = today.toString(QStringLiteral("yyyy")) + QStringLiteral(".md");
    }

    const QString path = folder.isEmpty() ? fileName : (folder + QLatin1Char('/') + fileName);
    if (m_knownNotes.contains(path)) {
        emit noteSelected(path);
        return;
    }
    emit createNoteRequested(path, QString());
}

void MainWindow::openRandomNote()
{
    if (m_allNotes.isEmpty()) {
        return;
    }
    if (m_allNotes.size() == 1) {
        emit noteSelected(m_allNotes.first().relPath);
        return;
    }
    int idx = QRandomGenerator::global()->bounded(m_allNotes.size());
    if (m_allNotes.at(idx).relPath == m_activeRelPath) {
        idx = (idx + 1) % m_allNotes.size();
    }
    emit noteSelected(m_allNotes.at(idx).relPath);
}

void MainWindow::loadBookmarksFromVault()
{
    m_bookmarkItems = QJsonArray();
    if (!m_vaultRoot.isEmpty()) {
        QFile f(QDir(m_vaultRoot).filePath(QStringLiteral(".obsidian/bookmarks.json")));
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
            if (doc.isObject()) {
                m_bookmarkItems = doc.object().value(QStringLiteral("items")).toArray();
            }
        }
    }
    rebuildBookmarkTree();
}

void MainWindow::saveBookmarksToVault() const
{
    if (m_vaultRoot.isEmpty()) {
        return;
    }
    QDir(m_vaultRoot).mkpath(QStringLiteral(".obsidian"));
    QFile f(QDir(m_vaultRoot).filePath(QStringLiteral(".obsidian/bookmarks.json")));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return;
    }
    QJsonObject root;
    root.insert(QStringLiteral("items"), m_bookmarkItems);
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
}

bool MainWindow::isNoteBookmarked(const QString& relPath) const
{
    for (const QJsonValue& val : m_bookmarkItems) {
        const QJsonObject obj = val.toObject();
        if (obj.value(QStringLiteral("type")).toString() == QLatin1String("file")
            && obj.value(QStringLiteral("path")).toString() == relPath) {
            return true;
        }
    }
    return false;
}

void MainWindow::toggleBookmarkForNote(const QString& relPath)
{
    if (relPath.trimmed().isEmpty()) {
        return;
    }
    bool removed = false;
    for (int i = m_bookmarkItems.size() - 1; i >= 0; --i) {
        const QJsonObject obj = m_bookmarkItems.at(i).toObject();
        if (obj.value(QStringLiteral("type")).toString() == QLatin1String("file")
            && obj.value(QStringLiteral("path")).toString() == relPath) {
            m_bookmarkItems.removeAt(i);
            removed = true;
        }
    }
    if (!removed) {
        QJsonObject entry;
        entry.insert(QStringLiteral("type"), QStringLiteral("file"));
        entry.insert(QStringLiteral("path"), relPath);
        entry.insert(QStringLiteral("title"), QFileInfo(relPath).completeBaseName());
        entry.insert(QStringLiteral("ctime"), QDateTime::currentMSecsSinceEpoch());
        m_bookmarkItems.append(entry);
    }
    saveBookmarksToVault();
    rebuildBookmarkTree();
}

void MainWindow::rebuildBookmarkTree()
{
    if (!m_bookmarkTree) {
        return;
    }
    m_bookmarkTree->clear();

    std::function<void(const QJsonArray&, QTreeWidgetItem*)> populate =
        [&](const QJsonArray& arr, QTreeWidgetItem* parent) {
            for (const QJsonValue& val : arr) {
                const QJsonObject obj = val.toObject();
                const QString type = obj.value(QStringLiteral("type")).toString();
                const QString title = obj.value(QStringLiteral("title")).toString();
                auto* item = parent ? new QTreeWidgetItem(parent)
                                    : new QTreeWidgetItem(m_bookmarkTree);
                if (type == QLatin1String("group")) {
                    item->setText(0, QStringLiteral("📁 ") + (title.isEmpty() ? QStringLiteral("分组") : title));
                    populate(obj.value(QStringLiteral("items")).toArray(), item);
                    item->setExpanded(true);
                } else if (type == QLatin1String("search")) {
                    const QString q = obj.value(QStringLiteral("query")).toString();
                    item->setText(0, QStringLiteral("🔎 ") + (title.isEmpty() ? q : title));
                    item->setData(0, Qt::UserRole + 1, q);
                } else {
                    const QString path = obj.value(QStringLiteral("path")).toString();
                    const QString label = title.isEmpty() ? QFileInfo(path).fileName() : title;
                    item->setText(0, QStringLiteral("🔖 ") + label);
                    item->setData(0, Qt::UserRole, path);
                    item->setToolTip(0, path);
                }
            }
        };
    populate(m_bookmarkItems, nullptr);
}

void MainWindow::emitCurrentSearch()
{
    if (!m_searchEdit) {
        return;
    }
    const bool cs = m_searchCaseBtn && m_searchCaseBtn->isChecked();
    const bool rx = m_searchRegexBtn && m_searchRegexBtn->isChecked();
    emit searchAdvancedRequested(m_searchEdit->text(), m_tagFilter, cs, rx);
}

void MainWindow::openVaultReplaceDialog()
{
    if (!m_searchEdit || !m_searchReplaceEdit) {
        return;
    }
    const QString query = m_searchEdit->text();
    if (query.trimmed().isEmpty() || m_lastHits.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("全库查找与替换"),
                                 QStringLiteral("请先输入搜索词并确认存在命中笔记。"));
        return;
    }
    const QString replacement = m_searchReplaceEdit->text();
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("全库批量替换预览"));
    dlg.resize(440, 340);
    auto* vbox = new QVBoxLayout(&dlg);
    vbox->addWidget(new QLabel(
        QStringLiteral("将把 \"%1\" 替换为 \"%2\"，勾选需要写入的笔记：").arg(query, replacement),
        &dlg));

    auto* list = new QListWidget(&dlg);
    for (const SearchHit& hit : m_lastHits) {
        auto* item = new QListWidgetItem(
            QStringLiteral("%1 (%2 处)").arg(hit.relPath).arg(qMax(1, hit.totalMatches)),
            list);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Checked);
        item->setData(Qt::UserRole, hit.relPath);
    }
    vbox->addWidget(list, 1);

    auto* btns = new QHBoxLayout();
    btns->addStretch(1);
    auto* cancelBtn = new QToolButton(&dlg);
    cancelBtn->setText(QStringLiteral("取消"));
    auto* okBtn = new QToolButton(&dlg);
    okBtn->setText(QStringLiteral("确认替换"));
    connect(cancelBtn, &QToolButton::clicked, &dlg, &QDialog::reject);
    connect(okBtn, &QToolButton::clicked, &dlg, &QDialog::accept);
    btns->addWidget(cancelBtn);
    btns->addWidget(okBtn);
    vbox->addLayout(btns);

    if (dlg.exec() != QDialog::Accepted) {
        return;
    }
    QStringList selected;
    for (int i = 0; i < list->count(); ++i) {
        if (list->item(i)->checkState() == Qt::Checked) {
            selected << list->item(i)->data(Qt::UserRole).toString();
        }
    }
    if (!selected.isEmpty()) {
        const bool cs = m_searchCaseBtn && m_searchCaseBtn->isChecked();
        const bool rx = m_searchRegexBtn && m_searchRegexBtn->isChecked();
        emit vaultReplaceRequested(query, replacement, selected, cs, rx);
    }
}

void MainWindow::closeTab(int index)
{
    closeTabInPane(primaryTabs(), index);
}

void MainWindow::closeTabInPane(QTabWidget* tabs, int index)
{
    if (!tabs || index < 0 || index >= tabs->count()) {
        return;
    }
    QWidget* page = tabs->widget(index);
    auto* closedNoteTab = qobject_cast<NoteTab*>(page);
    const bool wasNote = (closedNoteTab != nullptr);
    if (closedNoteTab && !closedNoteTab->relPath().isEmpty()
        && m_knownNotes.contains(closedNoteTab->relPath())) {
        m_pinnedTabs.remove(closedNoteTab->relPath());
        m_closedTabs.removeAll(closedNoteTab->relPath());
        m_closedTabs.push_back(closedNoteTab->relPath());
        if (m_closedTabs.size() > 20) {
            m_closedTabs.removeFirst();
        }
    }
    if (page == m_graphPage) {
        m_graphPage = nullptr;
        m_graphView = nullptr;
    } else if (page == m_welcomePage) {
        m_welcomePage = nullptr;
    }
    ++m_tabSwitchGuard;
    tabs->removeTab(index);
    --m_tabSwitchGuard;
    if (page) {
        page->deleteLater();
    }

    if (m_workspace && tabs->count() == 0) {
        if (m_workspace->paneCount() > 1) {
            m_workspace->pruneEmptyPane(tabs);
        }
    }
    if (wasNote && !hasNoteTabs()) {
        // Tell the controller that no note is active any more.
        m_activeRelPath.clear();
        m_charCount = 0;
        m_wordCount = 0;
        m_propCount = 0;
        m_outgoingCount = 0;
        m_incomingCount = 0;
        if (m_graphView) {
            m_graphView->setActiveNote(QString());
        }
        emit noteSelected(QString());
    }
    if (QTabWidget* primary = primaryTabs(); primary && primary->count() == 0) {
        createWelcomeTab();
    }
    refreshActiveNote();
    refreshOutline();
    updateStatusBar();
}

bool MainWindow::hasNoteTabs() const
{
    for (QTabWidget* tabs : allPanes()) {
        if (!tabs) {
            continue;
        }
        for (int i = 0; i < tabs->count(); ++i) {
            if (qobject_cast<NoteTab*>(tabs->widget(i))) {
                return true;
            }
        }
    }
    return false;
}

NoteTab* MainWindow::noteTabAt(const QString& relPath) const
{
    for (QTabWidget* tabs : allPanes()) {
        if (!tabs) {
            continue;
        }
        for (int i = 0; i < tabs->count(); ++i) {
            auto* tab = qobject_cast<NoteTab*>(tabs->widget(i));
            if (tab && tab->relPath() == relPath) {
                return tab;
            }
        }
    }
    return nullptr;
}

NoteTab* MainWindow::currentNoteTab() const
{
    QTabWidget* tabs = activeTabs();
    return tabs ? qobject_cast<NoteTab*>(tabs->currentWidget()) : nullptr;
}

void MainWindow::refreshActiveNote()
{
    // Keep the last opened note sticky so the graph can ring / focus it even
    // while the graph or welcome tab is in front.
    if (NoteTab* tab = currentNoteTab()) {
        m_activeRelPath = tab->relPath();
        const QString text = tab->content();
        m_charCount = countCharacters(text);
        m_wordCount = countWords(text);
        m_propCount = tab->propertyCount();
    }
    if (m_journalCalendar) {
        const QDate activeDate = parseJournalDateFromPath(m_activeRelPath);
        if (activeDate.isValid()) {
            m_journalCalendar->setSelectedDate(activeDate);
        }
    }
    if (m_graphView) {
        m_graphView->setActiveNote(m_activeRelPath);
    }
    rebuildAiContextPills();
}

void MainWindow::refreshOutline()
{
    if (!m_outlinePanel) {
        return;
    }
    NoteTab* tab = currentNoteTab();
    if (!tab) {
        m_outlinePanel->clear();
        return;
    }
    m_outlinePanel->setEntries(tab->outline());
}

void MainWindow::setVaultSyncStatus(const QString& statusText)
{
    m_vaultSyncStatus = statusText.trimmed();
    updateStatusBar();
}

void MainWindow::updateStatusBar()
{
    if (m_statusBacklinksBtn) {
        m_statusBacklinksBtn->setText(QStringLiteral("%1 条反向链接").arg(m_incomingCount));
    }
    if (m_statusPropsLabel) {
        m_statusPropsLabel->setText(QStringLiteral("%1 个笔记属性").arg(m_propCount));
    }
    if (m_statusLabel) {
        m_statusLabel->setText(QStringLiteral("%1 个词  %2 个字符").arg(m_wordCount).arg(m_charCount));
        const int mins = m_wordCount > 0 ? qMax(1, (m_wordCount + 299) / 300) : 0;
        m_statusLabel->setToolTip(
            mins > 0
                ? QStringLiteral("预计 %1 分钟阅读 · 出链 %2 · 反链 %3")
                      .arg(mins)
                      .arg(m_outgoingCount)
                      .arg(m_incomingCount)
                : QStringLiteral("字数与链接统计"));
    }
    if (m_statusSyncLabel) {
        m_statusSyncLabel->setText(m_vaultRoot.isEmpty()
                                       ? QStringLiteral("未打开库")
                                       : (m_vaultSyncStatus.isEmpty() ? QStringLiteral("已同步")
                                                                      : m_vaultSyncStatus));
    }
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
        if (!fileName.contains(QLatin1Char('/')) && !fileName.contains(QLatin1Char('\\'))) {
            const QString folder = defaultNewNoteFolder();
            if (!folder.isEmpty()) {
                fileName = folder + QLatin1Char('/') + fileName;
            }
        }
        emit createNoteRequested(fileName, QString());
        return;
    }
    if (!chosen.isEmpty() && chosen != m_activeRelPath) {
        emit noteSelected(chosen);
    }
}

void MainWindow::openCommandPalette()
{
    struct CmdEntry {
        QString label;
        QString shortcut;
        std::function<void()> action;
    };

    const QVector<CmdEntry> commands = {
        {QStringLiteral("新建笔记"), m_hotkeys.displayShortcut(QStringLiteral("file-explorer:new-file")),
         [this]() { createNoteInFolderShortcut(); }},
        {QStringLiteral("打开 / 创建今日日记"), m_hotkeys.displayShortcut(QStringLiteral("periodic-notes:open-daily-note")),
         [this]() { openDailyNote(); }},
        {QStringLiteral("打开 / 创建本周周记"), m_hotkeys.displayShortcut(QStringLiteral("periodic-notes:open-weekly-note")),
         [this]() { openPeriodicNote(QStringLiteral("weekly")); }},
        {QStringLiteral("打开 / 创建本月月记"), m_hotkeys.displayShortcut(QStringLiteral("periodic-notes:open-monthly-note")),
         [this]() { openPeriodicNote(QStringLiteral("monthly")); }},
        {QStringLiteral("打开 / 创建本年年记"), m_hotkeys.displayShortcut(QStringLiteral("periodic-notes:open-yearly-note")),
         [this]() { openPeriodicNote(QStringLiteral("yearly")); }},
        {QStringLiteral("打开随机笔记"), m_hotkeys.displayShortcut(QStringLiteral("random-note")),
         [this]() { openRandomNote(); }},
        {QStringLiteral("加入 / 取消当前笔记书签"), m_hotkeys.displayShortcut(QStringLiteral("bookmarks:toggle-bookmark")),
         [this]() {
             if (!m_activeRelPath.isEmpty()) {
                 toggleBookmarkForNote(m_activeRelPath);
             }
         }},
        {QStringLiteral("快速切换笔记"), m_hotkeys.displayShortcut(QStringLiteral("switcher:open")),
         [this]() { openQuickSwitcher(); }},
        {QStringLiteral("全局搜索"), m_hotkeys.displayShortcut(QStringLiteral("global-search:open")),
         [this]() { focusGlobalSearch(); }},
        {QStringLiteral("切换阅读 / 实时编辑模式"), m_hotkeys.displayShortcut(QStringLiteral("markdown:toggle-preview")),
         [this]() {
             if (NoteTab* tab = currentNoteTab()) {
                 tab->togglePreviewEditMode();
             }
         }},
        {QStringLiteral("切换分栏对照视图"), QString(), [this]() { toggleSplitModeForCurrentNote(); }},
        {QStringLiteral("页内查找"), m_hotkeys.displayShortcut(QStringLiteral("editor:open-search")),
         [this]() {
             if (NoteTab* tab = currentNoteTab()) {
                 tab->showPageFind();
             }
         }},
        {QStringLiteral("页内查找与替换"), m_hotkeys.displayShortcut(QStringLiteral("editor:open-search-replace")),
         [this]() {
             if (NoteTab* tab = currentNoteTab()) {
                 tab->showPageReplace();
             }
         }},
        {QStringLiteral("重命名当前笔记"), QString(), [this]() {
             if (!m_activeRelPath.isEmpty()) {
                 renameNoteAt(m_activeRelPath);
             }
         }},
        {QStringLiteral("移动当前笔记到文件夹…"), m_hotkeys.displayShortcut(QStringLiteral("file-explorer:move-file")),
         [this]() { moveCurrentNote(); }},
        {QStringLiteral("删除当前笔记"), m_hotkeys.displayShortcut(QStringLiteral("app:delete-file")),
         [this]() { deleteCurrentNote(); }},
        {QStringLiteral("打开全局知识图谱"), m_hotkeys.displayShortcut(QStringLiteral("graph:open")),
         [this]() { showGraphTab(); }},
        {QStringLiteral("打开当前笔记局部图谱"), QString(), [this]() {
             if (!m_activeRelPath.isEmpty()) {
                 showGraphTab();
                 if (m_graphView) {
                     m_graphView->setActiveNote(m_activeRelPath);
                     m_graphView->setLocalMode(true);
                 }
             }
         }},
        {QStringLiteral("关闭当前标签页"), m_hotkeys.displayShortcut(QStringLiteral("workspace:close")),
         [this]() { closeCurrentTab(); }},
        {QStringLiteral("向右分屏当前标签页"), m_hotkeys.displayShortcut(QStringLiteral("workspace:split-vertical")),
         [this]() { splitCurrentTabRight(); }},
        {QStringLiteral("向下分屏当前标签页"), m_hotkeys.displayShortcut(QStringLiteral("workspace:split-horizontal")),
         [this]() { splitCurrentTabDown(); }},
        {QStringLiteral("固定 / 取消固定当前标签页"), m_hotkeys.displayShortcut(QStringLiteral("workspace:toggle-pin")),
         [this]() {
             if (QTabWidget* tabs = activeTabs()) {
                 togglePinTab(tabs, tabs->currentIndex());
             }
         }},
        {QStringLiteral("在文件树中定位当前笔记"), QString(), [this]() { revealActiveNoteInTree(); }},
        {QStringLiteral("新建文件夹…"), QString(), [this]() { createFolderIn(QString()); }},
        {QStringLiteral("恢复刚关闭的标签页"), m_hotkeys.displayShortcut(QStringLiteral("workspace:undo-close-pane")),
         [this]() { reopenClosedTab(); }},
        {QStringLiteral("下一个标签页"), m_hotkeys.displayShortcut(QStringLiteral("workspace:next-tab")),
         [this]() { nextTab(); }},
        {QStringLiteral("上一个标签页"), m_hotkeys.displayShortcut(QStringLiteral("workspace:previous-tab")),
         [this]() { prevTab(); }},
        {QStringLiteral("切换明 / 暗色主题"), m_hotkeys.displayShortcut(QStringLiteral("theme:toggle-light-dark")),
         [this]() { toggleTheme(); }},
        {QStringLiteral("放大正文"), QStringLiteral("Ctrl++"),
         [this]() { setEditorZoom(m_editorZoom + 0.1); }},
        {QStringLiteral("缩小正文"), QStringLiteral("Ctrl+-"),
         [this]() { setEditorZoom(m_editorZoom - 0.1); }},
        {QStringLiteral("重置正文缩放"), QStringLiteral("Ctrl+0"),
         [this]() { setEditorZoom(1.0); }},
        {QStringLiteral("选择或导入主题…"), QString(), [this]() { openThemeMenu(); }},
        {QStringLiteral("打开 Claudian 面板"), QString(), [this]() {
             if (m_rightPanel) {
                 m_rightPanel->setVisible(true);
             }
             showRightPage(2);
         }},
        {QStringLiteral("Claudian：开启新对话"), QString(), [this]() {
             if (m_rightPanel) {
                 m_rightPanel->setVisible(true);
             }
             showRightPage(2);
             m_aiExtraRelPaths.clear();
             rebuildAiContextPills();
             emit aiNewConversationRequested();
         }},
        {QStringLiteral("打开知识库目录…"), QString(), [this]() { chooseVaultDirectory(); }},
    };

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("命令面板"));
    dialog.resize(540, 400);

    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(14, 14, 14, 14);
    layout->setSpacing(8);

    auto* input = new QLineEdit(&dialog);
    input->setObjectName(QStringLiteral("QuickSwitcherInput"));
    input->setPlaceholderText(QStringLiteral("输入命令…"));
    auto* list = new QListWidget(&dialog);
    layout->addWidget(input);
    layout->addWidget(list, 1);

    auto populate = [&commands, input, list]() {
        const QString query = input->text().trimmed();
        list->clear();
        QVector<QPair<int, int>> ranked;
        for (int i = 0; i < commands.size(); ++i) {
            const auto& cmd = commands.at(i);
            const QString hay = cmd.label + QLatin1Char(' ') + cmd.shortcut;
            const int sc = query.isEmpty() ? (1000 - i) : fuzzyScore(query, hay);
            if (sc > 0) {
                ranked.push_back({sc, i});
            }
        }
        std::sort(ranked.begin(), ranked.end(), [](const QPair<int, int>& a, const QPair<int, int>& b) {
            return a.first != b.first ? (a.first > b.first) : (a.second < b.second);
        });
        for (const auto& entry : ranked) {
            const auto& cmd = commands.at(entry.second);
            const QString text = cmd.shortcut.isEmpty()
                ? cmd.label
                : QStringLiteral("%1    [%2]").arg(cmd.label, cmd.shortcut);
            auto* item = new QListWidgetItem(text, list);
            item->setData(Qt::UserRole, entry.second);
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
    if (dialog.exec() == QDialog::Accepted) {
        if (QListWidgetItem* item = list->currentItem()) {
            const int idx = item->data(Qt::UserRole).toInt();
            if (idx >= 0 && idx < commands.size() && commands.at(idx).action) {
                commands.at(idx).action();
            }
        }
    }
}

void MainWindow::moveCurrentNote()
{
    NoteTab* tab = currentNoteTab();
    if (!tab || tab->relPath().isEmpty()) {
        return;
    }

    const QString oldRelPath = tab->relPath();
    const QString fileName = QFileInfo(oldRelPath).fileName();

    QStringList folders;
    for (auto it = m_folderCounts.cbegin(); it != m_folderCounts.cend(); ++it) {
        if (!it.key().isEmpty()) {
            folders.push_back(it.key());
        }
    }
    folders.removeDuplicates();
    std::sort(folders.begin(), folders.end(), [](const QString& a, const QString& b) {
        return QString::localeAwareCompare(a, b) < 0;
    });

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("移动笔记"));
    dialog.resize(480, 360);

    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(14, 14, 14, 14);
    layout->setSpacing(8);

    auto* input = new QLineEdit(&dialog);
    input->setObjectName(QStringLiteral("QuickSwitcherInput"));
    input->setPlaceholderText(QStringLiteral("筛选目标目录或输入新路径（如 课程/算法）"));
    auto* list = new QListWidget(&dialog);
    layout->addWidget(input);
    layout->addWidget(list, 1);

    auto populate = [&folders, input, list]() {
        const QString query = input->text().trimmed();
        list->clear();
        auto addFolderItem = [list](const QString& label, const QString& folderVal, bool isCreate) {
            auto* item = new QListWidgetItem(label, list);
            item->setData(Qt::UserRole, folderVal);
            item->setData(Qt::UserRole + 1, isCreate);
        };
        if (query.isEmpty() || QStringLiteral("根目录").contains(query, Qt::CaseInsensitive)) {
            addFolderItem(QStringLiteral("（根目录）"), QString(), false);
        }
        bool exactMatch = query.isEmpty();
        for (const QString& f : folders) {
            if (f.compare(query, Qt::CaseInsensitive) == 0) {
                exactMatch = true;
            }
            if (query.isEmpty() || fuzzyScore(query, f) > 0) {
                addFolderItem(f, f, false);
            }
        }
        if (!exactMatch) {
            QString clean = query;
            clean.replace(QLatin1Char('\\'), QLatin1Char('/'));
            while (clean.startsWith(QLatin1Char('/'))) {
                clean.remove(0, 1);
            }
            while (clean.endsWith(QLatin1Char('/'))) {
                clean.chop(1);
            }
            if (!clean.isEmpty()) {
                addFolderItem(QStringLiteral("移动到新目录「%1」").arg(clean), clean, true);
            }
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
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    QListWidgetItem* chosen = list->currentItem();
    if (!chosen) {
        return;
    }
    const QString targetFolder = chosen->data(Qt::UserRole).toString().trimmed();
    const QString targetSpec = targetFolder.isEmpty()
        ? (QStringLiteral("./") + fileName)
        : (targetFolder + QLatin1Char('/') + fileName);
    const QString expectedRel = targetFolder.isEmpty()
        ? fileName
        : (targetFolder + QLatin1Char('/') + fileName);
    if (expectedRel != oldRelPath) {
        emit renameNoteRequested(oldRelPath, targetSpec);
    }
}

void MainWindow::closeCurrentTab()
{
    QTabWidget* tabs = activeTabs();
    if (!tabs || tabs->count() == 0) {
        return;
    }
    const int idx = tabs->currentIndex();
    if (idx < 0) {
        return;
    }
    if (auto* noteTab = qobject_cast<NoteTab*>(tabs->widget(idx))) {
        if (m_pinnedTabs.contains(noteTab->relPath())) {
            return;
        }
    }
    closeTabInPane(tabs, idx);
}

void MainWindow::reopenClosedTab()
{
    while (!m_closedTabs.isEmpty()) {
        const QString relPath = m_closedTabs.takeLast();
        if (m_knownNotes.contains(relPath)) {
            emit noteSelected(relPath);
            return;
        }
    }
}

void MainWindow::nextTab()
{
    QTabWidget* tabs = activeTabs();
    if (!tabs || tabs->count() <= 1) {
        return;
    }
    const int next = (tabs->currentIndex() + 1) % tabs->count();
    tabs->setCurrentIndex(next);
}

void MainWindow::prevTab()
{
    QTabWidget* tabs = activeTabs();
    if (!tabs || tabs->count() <= 1) {
        return;
    }
    const int count = tabs->count();
    const int prev = (tabs->currentIndex() - 1 + count) % count;
    tabs->setCurrentIndex(prev);
}

void MainWindow::focusGlobalSearch()
{
    showLeftPanel(1);
    if (m_searchEdit) {
        m_searchEdit->setFocus();
        m_searchEdit->selectAll();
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
    createNoteInFolder(defaultNewNoteFolder());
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
    m_fileTreeInitialized = false;
    m_attachments.clear();
    m_createdFolders.clear();
    if (vaultRootPath.isEmpty()) {
        if (m_vaultButton) {
            m_vaultButton->setText(QStringLiteral("未打开知识库"));
            m_vaultButton->setToolTip(QStringLiteral("点击打开知识库目录"));
        }
        setWindowTitle(QStringLiteral("MiniObsidian"));
        updateStatusBar();
        return;
    }

    const QString name = QDir(vaultRootPath).dirName();
    if (m_vaultButton) {
        m_vaultButton->setText(name.isEmpty() ? QStringLiteral("知识库") : name);
        m_vaultButton->setToolTip(vaultRootPath);
    }
    setWindowTitle(QStringLiteral("%1 — MiniObsidian").arg(name));
    updateStatusBar();
    loadObsidianThemeFonts(vaultRootPath);
    loadBookmarksFromVault();
    reloadHotkeysFromVault();
    if (m_graphView) {
        m_graphView->setVaultRoot(vaultRootPath);
    }
    auto& tm = ThemeManager::instance();
    tm.scanObsidianVaultThemes(vaultRootPath);
    QString wantedTheme = tm.preferredVaultThemeId(vaultRootPath);
    if (wantedTheme.isEmpty()) {
        wantedTheme = tm.savedThemeId();
    }
    if (!wantedTheme.isEmpty() && wantedTheme != m_colors.id) {
        for (const ThemeColors& t : tm.themes()) {
            if (t.id == wantedTheme) {
                m_colors = t;
                applyTheme();
                break;
            }
        }
    }
    for (QTabWidget* tabs : allPanes()) {
        if (!tabs) {
            continue;
        }
        for (int i = 0; i < tabs->count(); ++i) {
            if (auto* tab = qobject_cast<NoteTab*>(tabs->widget(i))) {
                tab->setVaultRoot(vaultRootPath);
            } else if (auto* baseView = qobject_cast<BaseViewWidget*>(tabs->widget(i))) {
                baseView->setVaultRoot(vaultRootPath);
            }
        }
    }
}

void MainWindow::setAttachments(const QStringList& attachmentRelPaths)
{
    m_attachments = attachmentRelPaths;
    if (!m_vaultRoot.isEmpty() && m_fileTreeInitialized) {
        setNoteTree(m_allNotes, m_folderCounts);
    }
}

void MainWindow::setNoteTree(const QVector<NoteMeta>& notes,
                             const QHash<QString, int>& folderCounts)
{
    m_allNotes = notes;
    m_folderCounts = folderCounts;
    m_knownNotes.clear();
    m_journalPathByDate.clear();
    QSet<QDate> journalDates;
    const DailyNotesSettings dailyCfg = readDailyNotesSettings(m_vaultRoot);
    for (const NoteMeta& note : notes) {
        m_knownNotes.insert(note.relPath);
        const QDate jd = parseJournalDateFromPath(note.relPath);
        if (jd.isValid()) {
            journalDates.insert(jd);
            const bool inDailyFolder = !dailyCfg.folder.isEmpty()
                && note.relPath.startsWith(dailyCfg.folder + QLatin1Char('/'));
            if (!m_journalPathByDate.contains(jd) || inDailyFolder) {
                m_journalPathByDate.insert(jd, note.relPath);
            }
        }
    }
    if (m_journalCalendar) {
        m_journalCalendar->setJournalDates(journalDates);
    }
    refreshCompletionData();

    // Close tabs whose note is gone from disk (renamed or deleted) so an old
    // title cannot survive next to the fresh one.
    for (QTabWidget* tabs : allPanes()) {
        if (!tabs) {
            continue;
        }
        for (int i = tabs->count() - 1; i >= 0; --i) {
            auto* tab = qobject_cast<NoteTab*>(tabs->widget(i));
            if (tab && !m_knownNotes.contains(tab->relPath())) {
                closeTabInPane(tabs, i);
            }
        }
    }

    QSet<QString> expandedFolders;
    QSet<QString> previousFolders;
    QString selectedRelPath;
    int savedScroll = 0;
    if (m_fileTreeInitialized) {
        if (QScrollBar* sb = m_fileTree->verticalScrollBar()) {
            savedScroll = sb->value();
        }
        if (QTreeWidgetItem* cur = m_fileTree->currentItem()) {
            selectedRelPath = cur->data(0, Qt::UserRole).toString();
        }
        std::function<void(QTreeWidgetItem*)> collectState = [&](QTreeWidgetItem* node) {
            if (!node) {
                return;
            }
            const QString folderKey = node->data(0, Qt::UserRole + 1).toString();
            if (!folderKey.isEmpty()) {
                previousFolders.insert(folderKey);
                if (node->isExpanded()) {
                    expandedFolders.insert(folderKey);
                }
            }
            for (int c = 0; c < node->childCount(); ++c) {
                collectState(node->child(c));
            }
        };
        for (int i = 0; i < m_fileTree->topLevelItemCount(); ++i) {
            collectState(m_fileTree->topLevelItem(i));
        }
    }

    m_fileTree->clear();

    QVector<NoteMeta> sorted = notes;
    std::sort(sorted.begin(), sorted.end(), [this](const NoteMeta& left, const NoteMeta& right) {
        switch (m_fileSortMode) {
        case 1:
            return QString::localeAwareCompare(left.relPath, right.relPath) > 0;
        case 2:
            if (left.mtimeMs != right.mtimeMs) {
                return left.mtimeMs > right.mtimeMs;
            }
            return QString::localeAwareCompare(left.relPath, right.relPath) < 0;
        case 3:
            if (left.mtimeMs != right.mtimeMs) {
                return left.mtimeMs < right.mtimeMs;
            }
            return QString::localeAwareCompare(left.relPath, right.relPath) < 0;
        case 0:
        default:
            return QString::localeAwareCompare(left.relPath, right.relPath) < 0;
        }
    });

    const QBrush countBrush(m_colors.muted);
    QHash<QString, QTreeWidgetItem*> folders;
    auto ensureFolderChain = [&](const QString& folderRel) -> QTreeWidgetItem* {
        if (folderRel.isEmpty()) {
            return nullptr;
        }
        QTreeWidgetItem* parent = nullptr;
        QString accumulated;
        const QStringList parts = folderRel.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        for (const QString& part : parts) {
            accumulated = accumulated.isEmpty() ? part
                                                : accumulated + QLatin1Char('/') + part;
            auto found = folders.constFind(accumulated);
            if (found == folders.constEnd()) {
                auto* folderItem =
                    parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(m_fileTree);
                folderItem->setText(0, part);
                folderItem->setData(0, Qt::UserRole, QString());
                folderItem->setData(0, Qt::UserRole + 1, accumulated);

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
        return parent;
    };

    QTreeWidgetItem* itemToSelect = nullptr;
    for (const NoteMeta& note : sorted) {
        QTreeWidgetItem* parent = ensureFolderChain(note.folderPath);

        auto* item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(m_fileTree);
        item->setText(0, note.title.isEmpty() ? noteTitleFromPath(note.relPath) : note.title);
        item->setData(0, Qt::UserRole, note.relPath);
        item->setToolTip(0, note.relPath);
        if (!selectedRelPath.isEmpty() && note.relPath == selectedRelPath) {
            itemToSelect = item;
        }
    }

    for (const QString& emptyFolder : m_createdFolders) {
        if (!m_vaultRoot.isEmpty() && QFileInfo(QDir(m_vaultRoot).filePath(emptyFolder)).isDir()) {
            ensureFolderChain(emptyFolder);
        }
    }

    const QJsonObject appCfg = readObsidianAppConfig();
    if (appCfg.value(QStringLiteral("showUnsupportedFiles")).toBool(false)) {
        for (const QString& attRel : m_attachments) {
            const QString attFolder = QFileInfo(attRel).path();
            QTreeWidgetItem* parent =
                (attFolder == QLatin1String(".") || attFolder.isEmpty())
                    ? nullptr
                    : ensureFolderChain(attFolder);
            auto* item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(m_fileTree);
            item->setText(0, QFileInfo(attRel).fileName());
            item->setData(0, Qt::UserRole, attRel);
            item->setData(0, Qt::UserRole + 2, true);
            item->setForeground(0, QBrush(m_colors.muted));
            item->setToolTip(0, attRel);
        }
    }

    if (!m_fileTreeInitialized) {
        if (folders.size() <= 15) {
            m_fileTree->expandAll();
        } else {
            for (int i = 0; i < m_fileTree->topLevelItemCount(); ++i) {
                m_fileTree->topLevelItem(i)->setExpanded(true);
            }
        }
        m_fileTreeInitialized = true;
    } else {
        for (auto it = folders.cbegin(); it != folders.cend(); ++it) {
            const bool shouldExpand = expandedFolders.contains(it.key())
                || !previousFolders.contains(it.key());
            it.value()->setExpanded(shouldExpand);
        }
        if (itemToSelect) {
            m_fileTree->setCurrentItem(itemToSelect);
        }
        if (QScrollBar* sb = m_fileTree->verticalScrollBar()) {
            sb->setValue(savedScroll);
        }
    }

    for (QTabWidget* tabs : allPanes()) {
        if (!tabs) {
            continue;
        }
        for (int i = 0; i < tabs->count(); ++i) {
            if (auto* tab = qobject_cast<NoteTab*>(tabs->widget(i))) {
                syncTabCompletion(tab);
            }
        }
    }
    applyFileTreeFilter();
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
    if (!fileName.contains(QLatin1Char('/')) && !fileName.contains(QLatin1Char('\\'))) {
        const QString folder = defaultNewNoteFolder();
        if (!folder.isEmpty()) {
            fileName = folder + QLatin1Char('/') + fileName;
        }
    }
    emit createNoteRequested(fileName, trimmed);
}

NoteTab* MainWindow::createNoteTabWidget(const NoteDocument& doc,
                                           const QString& previewMarkdown,
                                           QWidget* parent)
{
    auto* tab = new NoteTab(doc, previewMarkdown, parent);
    tab->setVaultRoot(m_vaultRoot);
    tab->setTheme(m_colors);
    tab->setHotkeys(m_hotkeys);
    tab->setZoomScale(m_editorZoom);
    syncTabCompletion(tab);
    connect(tab, &NoteTab::zoomChanged, this, &MainWindow::setEditorZoom);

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
    connect(tab, &NoteTab::embedRequested, this, &MainWindow::embedRequested);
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
    connect(tab, &NoteTab::navigateBackRequested, this, &MainWindow::goBack);
    connect(tab, &NoteTab::navigateForwardRequested, this, &MainWindow::goForward);
    connect(tab, &NoteTab::journalDateRequested, this, &MainWindow::openJournalForDate);
    connect(tab, &NoteTab::backlinkBadgeClicked, this, [this]() { showRightPage(0); });
    connect(tab, &NoteTab::outlineChanged, this, [this, tab](const QVector<OutlineEntry>&) {
        if (tab == currentNoteTab()) {
            refreshOutline();
        }
    });
    connect(tab, &NoteTab::statusChanged, this, [this, tab](int characters) {
        if (tab == currentNoteTab()) {
            m_charCount = characters;
            m_wordCount = countWords(tab->content());
            m_propCount = tab->propertyCount();
            updateStatusBar();
        }
    });
    return tab;
}

void MainWindow::openNoteTab(const NoteDocument& doc, const QString& previewMarkdown)
{
    if (doc.meta.relPath.isEmpty()) {
        return;
    }

    if (NoteTab* existing = noteTabAt(doc.meta.relPath)) {
        existing->setVaultRoot(m_vaultRoot);
        existing->updateContent(doc, previewMarkdown);
        if (QTabWidget* pane = paneForWidget(existing)) {
            ++m_tabSwitchGuard;
            pane->setCurrentWidget(existing);
            if (m_workspace) {
                m_workspace->setActivePane(pane);
            }
            refreshPinBadge(pane, pane->indexOf(existing));
            --m_tabSwitchGuard;
        }
        recordHistory(doc.meta.relPath);
        refreshActiveNote();
        refreshOutline();
        updateStatusBar();
        return;
    }

    QTabWidget* targetTabs = activeTabs();
    if (!targetTabs) {
        return;
    }

    consumeWelcomePageInPane(targetTabs);
    NoteTab* tab = createNoteTabWidget(doc, previewMarkdown, targetTabs);

    ++m_tabSwitchGuard;
    const int index = targetTabs->addTab(tab, tab->title());
    targetTabs->setTabToolTip(index, doc.meta.relPath);
    attachTabCloseButton(targetTabs, index);
    refreshPinBadge(targetTabs, index);
    targetTabs->setCurrentIndex(index);
    if (m_workspace) {
        m_workspace->setActivePane(targetTabs);
    }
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
    QVector<SearchHit> sorted = hits;
    const int sortMode = m_searchSortCombo ? m_searchSortCombo->currentIndex() : 0;
    if (sortMode == 1) {
        std::sort(sorted.begin(), sorted.end(), [](const SearchHit& a, const SearchHit& b) {
            return QString::compare(a.title, b.title, Qt::CaseInsensitive) < 0;
        });
    } else if (sortMode == 2) {
        QHash<QString, qint64> mtimes;
        mtimes.reserve(m_allNotes.size());
        for (const NoteMeta& meta : m_allNotes) {
            mtimes.insert(meta.relPath, meta.mtimeMs);
        }
        std::sort(sorted.begin(), sorted.end(), [&mtimes](const SearchHit& a, const SearchHit& b) {
            return mtimes.value(a.relPath, 0) > mtimes.value(b.relPath, 0);
        });
    }
    m_searchTree->clear();
    for (const SearchHit& hit : sorted) {
        addSearchHitItem(hit);
    }
    if (sorted.size() <= 3) {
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
    QVector<TagStat> sorted = tags;
    std::sort(sorted.begin(), sorted.end(), [](const TagStat& left, const TagStat& right) {
        if (left.noteCount != right.noteCount) {
            return left.noteCount > right.noteCount;
        }
        return QString::localeAwareCompare(left.tagName, right.tagName) < 0;
    });

    auto populateList = [&sorted, this](QListWidget* list) {
        if (!list) {
            return;
        }
        list->clear();
        for (const TagStat& tag : sorted) {
            auto* item = new QListWidgetItem(list);
            item->setData(Qt::UserRole, tag.tagName);
            item->setSizeHint(QSize(0, 26));
            list->setItemWidget(item, makeTagEntry(tag.tagName, tag.noteCount, m_colors, list));
        }
    };
    populateList(m_tagList);
    populateList(m_rightTagList);
}

void MainWindow::setPropertyKeyStats(const QVector<QPair<QString, int>>& stats)
{
    m_propertyKeyStats = stats;
    if (m_searchPropMenu) {
        emit m_searchPropMenu->aboutToShow();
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
    if (m_aiApprovalCombo) {
        const QSignalBlocker blocker(m_aiApprovalCombo);
        m_aiApprovalCombo->setCurrentIndex(m_aiConfig.autoApply ? 1 : 0);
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
    if (m_aiSessionsToggleBtn) {
        m_aiSessionsToggleBtn->setIcon(makeIcon(UiIcon::SidebarRight, iconColor));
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
        auto* claudeStdinPreset = new QToolButton(presetRow);
        claudeStdinPreset->setObjectName(QStringLiteral("AiChip"));
        claudeStdinPreset->setText(QStringLiteral("Claude (Stdin)"));
        claudeStdinPreset->setToolTip(QStringLiteral("通过标准输入传递长提示词，避免 Windows cmd.exe 参数长度与换行限制"));
        claudeStdinPreset->setFixedHeight(20);
        claudeStdinPreset->setCursor(Qt::PointingHandCursor);
        connect(claudeStdinPreset, &QToolButton::clicked, this, [this]() {
            m_aiSettingsModeCombo->setCurrentIndex(1);
            m_aiCliPathEdit->setText(QStringLiteral("claude"));
            m_aiArgsEdit->setText(QStringLiteral("-p {stdin}"));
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
        presetLayout->addWidget(claudeStdinPreset);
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

    auto* metricLabel = new QLabel(bubble);
    metricLabel->setObjectName(QStringLiteral("AiMetricLabel"));
    metricLabel->hide();

    actionBar->addWidget(copyBtn);
    actionBar->addWidget(insertBtn);
    actionBar->addWidget(regenBtn);
    actionBar->addStretch();
    actionBar->addWidget(metricLabel);

    bubbleLayout->addWidget(thinkToggle);
    bubbleLayout->addWidget(thinkBody);

    auto* toolsContainer = new QWidget(bubble);
    toolsContainer->setObjectName(QStringLiteral("AiToolsContainer"));
    auto* toolsLayout = new QVBoxLayout(toolsContainer);
    toolsLayout->setContentsMargins(0, 0, 0, 0);
    toolsLayout->setSpacing(2);
    toolsContainer->hide();
    bubbleLayout->addWidget(toolsContainer);

    bubbleLayout->addWidget(browser);
    bubbleLayout->addLayout(actionBar);

    bubble->setProperty("thinkToggle", QVariant::fromValue(static_cast<QObject*>(thinkToggle)));
    bubble->setProperty("thinkBody", QVariant::fromValue(static_cast<QObject*>(thinkBody)));
    bubble->setProperty("toolsContainer", QVariant::fromValue(static_cast<QObject*>(toolsContainer)));
    bubble->setProperty("browser", QVariant::fromValue(static_cast<QObject*>(browser)));
    bubble->setProperty("metricLabel", QVariant::fromValue(static_cast<QObject*>(metricLabel)));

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
    html.replace(QStringLiteral("padding:8px 10px"), QStringLiteral("padding:4px 7px"));
    html.replace(QStringLiteral("padding:7px 9px"), QStringLiteral("padding:4px 7px"));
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
    m_aiLoadedMessages.push_back(AiMessage{QStringLiteral("user"), prompt});
    m_aiInput->clear();
    m_aiStreamBubble = nullptr;
    m_aiStreamText.clear();
    m_aiStreamThinking.clear();
    m_aiStreamChars = 0;
    m_aiStreamTimer.start();
    m_aiStatusLabel->setText(QStringLiteral("正在思考…"));
    setAiBusy(true);
    updateAiContextRing();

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

void MainWindow::appendAiToolEvent(const AiToolEvent& event)
{
    if (!m_aiChatLayout) {
        return;
    }
    QFrame* bubble = ensureAiStreamBubbleWidget();
    if (!bubble) {
        return;
    }
    auto* toolsContainer = qobject_cast<QWidget*>(
        bubble->property("toolsContainer").value<QObject*>());
    if (!toolsContainer || !toolsContainer->layout()) {
        return;
    }
    toolsContainer->show();

    const QString key = event.callId.isEmpty() ? event.toolName : event.callId;
    QWidget* row = nullptr;
    for (QWidget* child : toolsContainer->findChildren<QWidget*>(QStringLiteral("AiToolRow"), Qt::FindDirectChildrenOnly)) {
        if (child->property("toolCallKey").toString() == key) {
            row = child;
            break;
        }
    }
    if (!row) {
        row = new QWidget(toolsContainer);
        row->setObjectName(QStringLiteral("AiToolRow"));
        row->setProperty("toolCallKey", key);
        auto* rowVbox = new QVBoxLayout(row);
        rowVbox->setContentsMargins(0, 0, 0, 0);
        rowVbox->setSpacing(1);

        auto* headerBtn = new QToolButton(row);
        headerBtn->setObjectName(QStringLiteral("AiThinkToggle"));
        headerBtn->setCheckable(true);
        headerBtn->setChecked(false);
        headerBtn->setCursor(Qt::PointingHandCursor);
        auto* detailLbl = new QLabel(row);
        detailLbl->setObjectName(QStringLiteral("AiThinkBody"));
        detailLbl->setWordWrap(true);
        detailLbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
        detailLbl->hide();
        connect(headerBtn, &QToolButton::toggled, this, [detailLbl](bool open) {
            detailLbl->setVisible(open && !detailLbl->text().isEmpty());
        });

        row->setProperty("headerBtn", QVariant::fromValue(static_cast<QObject*>(headerBtn)));
        row->setProperty("detailLbl", QVariant::fromValue(static_cast<QObject*>(detailLbl)));
        rowVbox->addWidget(headerBtn);
        rowVbox->addWidget(detailLbl);
        toolsContainer->layout()->addWidget(row);
    }

    auto* headerBtn = qobject_cast<QToolButton*>(row->property("headerBtn").value<QObject*>());
    auto* detailLbl = qobject_cast<QLabel*>(row->property("detailLbl").value<QObject*>());
    if (headerBtn) {
        const QString icon = event.finished ? (event.ok ? QStringLiteral("✓") : QStringLiteral("✗"))
                                            : QStringLiteral("⏳");
        const QString name = event.toolName.isEmpty() ? headerBtn->property("toolName").toString()
                                                      : event.toolName;
        if (!name.isEmpty()) {
            headerBtn->setProperty("toolName", name);
        }
        headerBtn->setText(QStringLiteral("%1 %2%3")
                               .arg(icon,
                                    name.isEmpty() ? QStringLiteral("tool") : name,
                                    event.summary.isEmpty() ? QString()
                                                            : (QStringLiteral(" · ") + event.summary)));
    }
    if (detailLbl && !event.detail.isEmpty()) {
        detailLbl->setText(event.detail);
        if (headerBtn && headerBtn->isChecked()) {
            detailLbl->show();
        }
    }
    scrollAiToBottom();
}

void MainWindow::appendAiAppliedFileChip(const QString& relPath, const QString& label)
{
    if (!m_aiChatLayout || relPath.isEmpty()) {
        return;
    }
    auto* row = new QWidget(m_aiChatBody);
    auto* hbox = new QHBoxLayout(row);
    hbox->setContentsMargins(0, 2, 0, 2);
    hbox->setSpacing(6);

    auto* chipBtn = new QToolButton(row);
    chipBtn->setObjectName(QStringLiteral("AiAppliedFileChip"));
    chipBtn->setText(QStringLiteral("✓ 已写入 · %1").arg(QFileInfo(relPath).fileName()));
    chipBtn->setToolTip(label.isEmpty() ? relPath : (relPath + QStringLiteral(" — ") + label));
    chipBtn->setCursor(Qt::PointingHandCursor);
    chipBtn->setProperty("targetRelPath", relPath);
    chipBtn->setStyleSheet(QStringLiteral(
        "QToolButton#AiAppliedFileChip { border: 1px solid rgba(123,108,217,0.45); "
        "border-radius: 10px; padding: 2px 8px; font-size: 11px; }"
        "QToolButton#AiAppliedFileChip:hover { border-color: #7b6cd9; }"));
    connect(chipBtn, &QToolButton::clicked, this, [this, relPath]() {
        emit noteSelected(relPath);
    });
    hbox->addWidget(chipBtn);
    hbox->addStretch(1);

    m_aiChatLayout->insertWidget(qMax(0, m_aiChatLayout->count() - 1), row);
    scrollAiToBottom();
}

void MainWindow::flushAiStreamRender()
{
    if (m_aiRenderTimer) {
        m_aiRenderTimer->stop();
    }
    if (m_aiStreamBubble) {
        renderAiAssistantBubbleContent(m_aiStreamBubble);
        scrollAiToBottom();
    }
}

void MainWindow::prepareAiResend(const QString& prompt)
{
    if (prompt.trimmed().isEmpty()) {
        return;
    }
    if (m_aiRenderTimer) {
        m_aiRenderTimer->stop();
    }
    appendUserBubble(prompt);
    m_aiStreamBubble = nullptr;
    m_aiStreamText.clear();
    m_aiStreamThinking.clear();
    m_aiStreamChars = 0;
    m_aiStreamTimer.start();
    if (m_aiStatusLabel) {
        m_aiStatusLabel->setText(QStringLiteral("正在重新生成…"));
    }
    setAiBusy(true);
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
    const bool firstChunk = m_aiStreamText.isEmpty();
    m_aiStreamText += delta;
    m_aiStreamChars += delta.size();
    bubble->setProperty("rawMarkdown", m_aiStreamText);
    if (firstChunk || !m_aiRenderTimer) {
        flushAiStreamRender();
    } else if (!m_aiRenderTimer->isActive()) {
        m_aiRenderTimer->start();
    }
    updateAiContextRing();
}

void MainWindow::setAiStatus(const QString& status)
{
    if (m_aiStatusLabel) {
        m_aiStatusLabel->setText(status);
    }
    if (!status.startsWith(QStringLiteral("正在"))) {
        flushAiStreamRender();
        if (!m_aiStreamText.isEmpty()) {
            m_aiLoadedMessages.push_back(AiMessage{QStringLiteral("assistant"), m_aiStreamText});
        }
        if (m_aiStreamBubble && m_aiStreamChars > 0 && m_aiStreamTimer.isValid()) {
            const double sec = m_aiStreamTimer.elapsed() / 1000.0;
            if (sec > 0.05) {
                const double estTokens = m_aiStreamChars / 1.8;
                if (auto* metric = qobject_cast<QLabel*>(
                        m_aiStreamBubble->property("metricLabel").value<QObject*>())) {
                    metric->setText(QStringLiteral("%1 tok/s").arg(estTokens / sec, 0, 'f', 1));
                    metric->show();
                }
            }
        }
        setAiBusy(false);
    }
}

void MainWindow::clearAiMessages()
{
    if (m_aiRenderTimer) {
        m_aiRenderTimer->stop();
    }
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
    if (m_aiSessionsPanel && m_aiSessionMetas.size() != sessions.size()) {
        QVector<AiSessionMeta> fallback;
        fallback.reserve(sessions.size());
        for (const auto& s : sessions) {
            AiSessionMeta meta;
            meta.id = s.first;
            meta.title = s.second;
            fallback.push_back(meta);
        }
        m_aiSessionsPanel->setSessions(fallback, activeSessionId);
    }
}

void MainWindow::setAiSessionList(const QVector<AiSessionMeta>& sessions,
                                  const QString& activeSessionId)
{
    m_aiSessionMetas = sessions;
    m_aiActiveSessionId = activeSessionId;
    if (m_aiSessionsPanel) {
        m_aiSessionsPanel->setSessions(sessions, activeSessionId);
    }
}

void MainWindow::loadAiConversationMessages(const QVector<AiMessage>& messages)
{
    clearAiMessages();
    m_aiLoadedMessages = messages;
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
    updateAiContextRing();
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
    updateAiContextRing();
}

void MainWindow::updateAiContextRing()
{
    if (!m_aiContextRing) {
        return;
    }
    int totalChars = m_aiStreamText.size();
    for (const AiMessage& m : m_aiLoadedMessages) {
        totalChars += m.content.size();
    }
    if (NoteTab* tab = currentNoteTab()) {
        totalChars += tab->content().size();
    }
    const int linkedCount = (m_aiLinkedBox && m_aiLinkedBox->isChecked())
        ? (m_outgoingCount + m_incomingCount)
        : 0;
    totalChars += linkedCount * 1000 + m_aiExtraRelPaths.size() * 1400;

    constexpr int kMaxWindowChars = 128000;
    const int pct = qBound(0, qRound((static_cast<double>(totalChars) / kMaxWindowChars) * 100.0), 99);
    const int estTokens = qRound(totalChars / 1.8);
    m_aiContextRing->setUsage(
        pct,
        QStringLiteral("当前上下文估算约 %1 tokens（占用 %2%）").arg(estTokens).arg(pct));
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
    if (QTabWidget* pane = paneForWidget(tab)) {
        if (m_workspace) {
            m_workspace->setActivePane(pane);
        }
        pane->setCurrentWidget(tab);
    }
    tab->goToLine(lineNumber, highlightTerm);
}

void MainWindow::jumpToLine(const QString& relPath, int lineNumber, const QString& term)
{
    if (relPath.isEmpty()) {
        return;
    }
    emit noteLineSelected(relPath, lineNumber, term);
    if (receivers(SIGNAL(noteLineSelected(QString,int,QString))) == 0) {
        openNoteAtLine(relPath, lineNumber, term);
    }
}

void MainWindow::setLivePreviewMarkdown(const QString& relPath, const QString& previewMarkdown)
{
    if (NoteTab* tab = noteTabAt(relPath)) {
        tab->setLivePreviewMarkdown(previewMarkdown);
    }
}

void MainWindow::setHoverPreviewData(const HoverPreviewData& preview)
{
    for (QTabWidget* tabs : allPanes()) {
        if (!tabs) {
            continue;
        }
        for (int i = 0; i < tabs->count(); ++i) {
            if (auto* tab = qobject_cast<NoteTab*>(tabs->widget(i))) {
                tab->setHoverPreviewData(preview);
            }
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
    for (QTabWidget* tabs : allPanes()) {
        if (!tabs) {
            continue;
        }
        for (int i = 0; i < tabs->count(); ++i) {
            if (auto* tab = qobject_cast<NoteTab*>(tabs->widget(i))) {
                tab->setHeadings(targetTitle, headings);
            }
        }
    }
}

void MainWindow::setEmbedContent(const QString& fromRelPath, const QString& key, const QString& markdown)
{
    if (NoteTab* tab = noteTabAt(fromRelPath)) {
        tab->setEmbedContent(key, markdown);
    }
}

void MainWindow::invalidateOpenNoteEmbeds(const QString& suffixFilter)
{
    for (QTabWidget* tabs : allPanes()) {
        if (!tabs) {
            continue;
        }
        for (int i = 0; i < tabs->count(); ++i) {
            if (auto* tab = qobject_cast<NoteTab*>(tabs->widget(i))) {
                tab->invalidateEmbeds(suffixFilter);
            }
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
