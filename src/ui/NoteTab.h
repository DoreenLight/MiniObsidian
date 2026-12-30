#pragma once

#include "contracts/VaultModels.h"
#include "ui/HotkeyManager.h"
#include "ui/Theme.h"

#include <QDate>
#include <QPlainTextEdit>
#include <QPoint>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>
#include <functional>

class QCheckBox;
class QFrame;
class QImage;
class QLabel;
class QLineEdit;
class QListWidget;
class QSplitter;
class QTextBrowser;
class QTimer;
class QToolButton;
class QUrl;
class QVBoxLayout;

namespace miniobsidian {

class MarkdownHighlighter;
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
class WebNoteEditor;
#endif

struct OutlineEntry {
    int level = 1;   // 1..6, parsed from # .. ######
    int line = 0;    // zero-based block number in the editor
    QString text;
};

// One row of the [[ completion popup.
struct CompletionItem {
    QString label;   // text shown in the popup
    QString insert;  // text written between [[ and ]]
    QString search;  // extra haystack (path / alias) for fuzzy matching
};

// Source editor with the team lead's Obsidian-style key habits baked in.
class NoteEditor : public QPlainTextEdit {
public:
    explicit NoteEditor(QWidget* parent = nullptr);

    using KeyHandler = std::function<bool(QKeyEvent*)>;
    using WikilinkHandler = std::function<void(const QString&, const QString&)>;
    using PasteImageHandler = std::function<bool(const QImage&)>;

    void setKeyHandler(KeyHandler handler) { m_keyHandler = std::move(handler); }
    void setWikilinkHandler(WikilinkHandler handler) { m_wikilinkHandler = std::move(handler); }
    void setPasteImageHandler(PasteImageHandler handler) { m_pasteImageHandler = std::move(handler); }
    void setHotkeys(const HotkeyManager& hotkeys) { m_hotkeys = hotkeys; }
    void setEditorMargins(int left, int top, int right, int bottom)
    {
        setViewportMargins(left, top, right, bottom);
    }
    bool isComposing() const { return m_composing; }

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void inputMethodEvent(QInputMethodEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;

private:
    void applyHeadingLevel(int level);
    void moveCurrentLine(int direction);
    void deleteCurrentLine();
    void wrapSelection(const QString& prefix, const QString& suffix,
                       const QString& placeholder = {});
    bool handleListReturn();
    bool handleListIndent(bool dedent);
    bool handleAutoPair(QKeyEvent* event);
    bool wikilinkAt(const QPoint& position, QString* target, QString* anchor) const;

    KeyHandler m_keyHandler;
    WikilinkHandler m_wikilinkHandler;
    PasteImageHandler m_pasteImageHandler;
    HotkeyManager m_hotkeys;
    bool m_composing = false;
};

// One note tab: breadcrumb + backlink pill, editor/preview switch, split view,
// refactor menu, dangling-link styling, [[ completion popup, inline page find,
// real hover previews and the external change banner.
class NoteTab : public QWidget {
    Q_OBJECT
public:
    NoteTab(const NoteDocument& doc, const QString& previewMarkdown, QWidget* parent = nullptr);
    ~NoteTab() override;

    QString relPath() const { return m_relPath; }
    QString title() const { return m_title; }
    QString content() const;
    int backlinkCount() const { return m_backlinkCount; }
    int propertyCount() const { return m_currentProperties.size(); }

    void updateContent(const NoteDocument& doc, const QString& previewMarkdown);
    void updateBacklinkCount(int count);
    void showExternalBanner();
    void hideExternalBanner();
    void setVaultRoot(const QString& vaultRoot);
    void setTheme(const ThemeColors& colors);
    void setHotkeys(const HotkeyManager& hotkeys);
    void setZoomScale(double scale);
    double zoomScale() const { return m_zoomScale; }
    void setReadableLineLength(bool enabled);
    bool readableLineLength() const { return m_readableLineLength; }
    void goToLine(int lineNumber, const QString& highlightTerm = QString());
    QVector<OutlineEntry> outline() const;

    void setNoteTitles(const QSet<QString>& titles);
    void setCompletionItems(const QVector<CompletionItem>& items);
    void setHeadings(const QString& targetTitle, const QStringList& headings);
    void setEmbedContent(const QString& key, const QString& markdown);
    void invalidateEmbeds(const QString& suffixFilter = {});
    void setLivePreviewMarkdown(const QString& previewMarkdown);
    void setHoverPreviewData(const miniobsidian::HoverPreviewData& data);
    void showPageFind();
    void showPageReplace();
    void insertTextAtCursor(const QString& text);
    void togglePreviewEditMode();
    void toggleSplitMode();
    bool handlePasteImage(const QImage& image);
    void setPropertyValue(const QString& key, const QString& value);
    void setPropertyType(const QString& key, const QString& type);
    void reloadPropertyTypes();

signals:
    void saveRequested(const QString& relPath, const QString& content);
    void wikilinkClicked(const QString& targetTitle);
    void reloadRequested(const QString& relPath);
    void refactorRequested(const QString& relPath,
                           int selStart,
                           int selLength,
                           const QString& newTitle);
    void renameRequested(const QString& relPath, const QString& newTitle);
    void deleteRequested(const QString& relPath);
    void localGraphRequested(const QString& relPath);
    void outlineChanged(const QVector<miniobsidian::OutlineEntry>& entries);
    void statusChanged(int characterCount);
    void backlinkBadgeClicked();
    // v2.0 additions: anchor navigation, live split preview, real hover cards
    // and heading completion for [[笔记#.
    void wikilinkClickedWithAnchor(const QString& targetTitle, const QString& anchor);
    void livePreviewRequested(const QString& relPath, const QString& rawContent);
    void hoverPreviewRequested(const QString& targetTitle, const QString& fromRelPath);
    void noteHeadingsRequested(const QString& targetTitle);
    void embedRequested(const QString& relPath,
                        const QString& key,
                        const QString& target,
                        const QString& anchor);
    void sendSelectionToAiRequested(const QString& relPath, const QString& selectedText);
    void zoomChanged(double scale);
    void folderBreadcrumbClicked(const QString& folderRelPath);
    void cursorLineChanged(int lineNumber);
    void propertyTypesChanged();
    void navigateBackRequested();
    void navigateForwardRequested();
    void journalDateRequested(const QDate& date);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    enum class Mode {
        Edit,
        Preview,
        Source,
        Split
    };

    void buildBanner();
    void buildTopBar();
    void buildFindBar();
    void buildPropertiesPanel();
    void flushPendingWebSync();
    void refreshPropertiesPanel(bool forceRebuild = false);
    void loadPropertyTypes(const QString& vaultRoot);
    void rewriteFrontmatterProperties(const QVector<QPair<QString, QString>>& entries);
    void buildHoverCard();
    void buildCompletionPopup();
    void applyMode();
    void refreshPreview();
    void updatePreviewMargins();
    void updateEditorMargins();
    void enterEditNearPreviewPos(const QPoint& pos);
    void styleDanglingLinks();
    void handleAnchor(const QUrl& url);
    void showEditorMenu(const QPoint& position);
    void emitOutline();
    void emitStatus();
    void updateBreadcrumb();
    void updateBadge();
    void showHoverCard(const QString& target, bool dangling, const QPoint& anchorPos = {});
    void hideHoverCard();

    bool handleEditorKey(QKeyEvent* event);
    void activateWikilink(const QString& target, const QString& anchor);
    void maybeShowCompletion();
    void moveCompletion(int delta);
    void acceptCompletion();
    void closeCompletion();

    void runFind(bool backwards);
    void updateFindState();
    void replaceCurrentMatch();
    void replaceAllMatches();
    void toggleTaskAtLine(int lineNumber);
    void flashRange(int start, int length);
    void clearFlash();

    QString m_relPath;
    QString m_title;
    QString m_vaultRoot;
    QString m_previewSource;
    QString m_loadedContent;
    QString m_liveSnapshot;
    QString m_lastText;
    QString m_lastRenderedRaw;
    QString m_lastRenderedPreview;
    int m_backlinkCount = 0;
    bool m_loading = false;
    Mode m_mode = Mode::Edit;
    ThemeColors m_colors = ThemeColors::lightTheme();

    QWidget* m_banner = nullptr;
    QWidget* m_topBar = nullptr;
    QToolButton* m_backButton = nullptr;
    QToolButton* m_forwardButton = nullptr;
    QLabel* m_breadcrumb = nullptr;
    QToolButton* m_badgeButton = nullptr;
    QToolButton* m_moreButton = nullptr;
    NoteEditor* m_editor = nullptr;
    MarkdownHighlighter* m_highlighter = nullptr;
    QTextBrowser* m_preview = nullptr;
    QSplitter* m_splitter = nullptr;
    QToolButton* m_modeButton = nullptr;
    QToolButton* m_splitButton = nullptr;
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    WebNoteEditor* m_webEditor = nullptr;
#endif

    // Page find & replace (Ctrl+F / Ctrl+H)
    QWidget* m_findBar = nullptr;
    QWidget* m_replaceRow = nullptr;
    QToolButton* m_replaceToggle = nullptr;
    QLineEdit* m_findEdit = nullptr;
    QLineEdit* m_replaceEdit = nullptr;
    QLabel* m_findCount = nullptr;
    QToolButton* m_findCaseButton = nullptr;
    QVector<int> m_findPositions;
    int m_findIndex = -1;
    bool m_syncingScroll = false;
    QTimer* m_flashTimer = nullptr;
    bool m_flashOn = false;
    int m_flashStart = -1;
    int m_flashLength = 0;

    // [[ completion
    QFrame* m_completionCard = nullptr;
    QListWidget* m_completionList = nullptr;
    QVector<CompletionItem> m_completionItems;
    QStringList m_completionReplace;
    QSet<QString> m_noteTitles;
    QString m_headingTarget;
    QStringList m_headingCache;
    int m_completionAnchorStart = 0;
    int m_completionAnchorEnd = 0;
    bool m_completionHeadingMode = false;
    bool m_completionHasItems = false;

    QTimer* m_hoverTimer = nullptr;
    QFrame* m_hoverCard = nullptr;
    QLabel* m_hoverTitle = nullptr;
    QLabel* m_hoverTags = nullptr;
    QTextBrowser* m_hoverBody = nullptr;
    QHash<QString, HoverPreviewData> m_hoverCache;
    QString m_hoverTarget;
    bool m_hoverDangling = false;

    QTimer* m_liveTimer = nullptr;
    QTimer* m_webSyncTimer = nullptr;
    QString m_pendingWebText;
    HotkeyManager m_hotkeys;
    double m_zoomScale = 1.0;
    bool m_readableLineLength = true;
    int m_tabSize = 4;

    // Collapsible YAML properties panel
    QWidget* m_propsContainer = nullptr;
    QToolButton* m_propsHeaderBtn = nullptr;
    QWidget* m_propsBody = nullptr;
    QVBoxLayout* m_propsRowsLayout = nullptr;
    bool m_propsExpanded = false;
    QHash<QString, QString> m_propertyTypes;
    QVector<QPair<QString, QString>> m_currentProperties;
};

} // namespace miniobsidian
