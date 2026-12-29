#pragma once

#include "contracts/VaultModels.h"
#include "ui/Theme.h"

#include <QPlainTextEdit>
#include <QString>
#include <QVector>
#include <QWidget>

class QFrame;
class QLabel;
class QSplitter;
class QTextBrowser;
class QTimer;
class QToolButton;
class QUrl;

namespace miniobsidian {

struct OutlineEntry {
    int level = 1;   // 1..3, parsed from # / ## / ###
    int line = 0;    // zero-based block number in the editor
    QString text;
};

// Source editor with the team lead's Obsidian-style key habits baked in.
class NoteEditor : public QPlainTextEdit {
public:
    explicit NoteEditor(QWidget* parent = nullptr);

protected:
    void keyPressEvent(QKeyEvent* event) override;

private:
    void applyHeadingLevel(int level);
    void moveCurrentLine(int direction);
    void deleteCurrentLine();
};

// One note tab: breadcrumb + backlink pill, editor/preview switch, split view,
// refactor menu, dangling-link styling with hover preview and the external
// change banner.
class NoteTab : public QWidget {
    Q_OBJECT
public:
    NoteTab(const NoteDocument& doc, const QString& previewMarkdown, QWidget* parent = nullptr);
    ~NoteTab() override;

    QString relPath() const { return m_relPath; }
    QString title() const { return m_title; }
    QString content() const;
    int backlinkCount() const { return m_backlinkCount; }

    void updateContent(const NoteDocument& doc, const QString& previewMarkdown);
    void updateBacklinkCount(int count);
    void showExternalBanner();
    void hideExternalBanner();
    void setTheme(const ThemeColors& colors);
    void goToLine(int lineNumber);
    QVector<OutlineEntry> outline() const;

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

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    enum class Mode {
        Edit,
        Preview,
        Split
    };

    void buildBanner();
    void buildTopBar();
    void applyMode();
    void refreshPreview();
    void styleDanglingLinks();
    void handleAnchor(const QUrl& url);
    void showEditorMenu(const QPoint& position);
    void emitOutline();
    void emitStatus();
    void updateBreadcrumb();
    void updateBadge();
    void showHoverCard(const QString& target, bool dangling);
    void hideHoverCard();

    QString m_relPath;
    QString m_title;
    QString m_previewSource;
    QString m_loadedContent;
    int m_backlinkCount = 0;
    bool m_loading = false;
    Mode m_mode = Mode::Edit;
    ThemeColors m_colors = ThemeColors::darkTheme();

    QWidget* m_banner = nullptr;
    QWidget* m_topBar = nullptr;
    QLabel* m_breadcrumb = nullptr;
    QToolButton* m_badgeButton = nullptr;
    QToolButton* m_moreButton = nullptr;
    QPlainTextEdit* m_editor = nullptr;
    QTextBrowser* m_preview = nullptr;
    QSplitter* m_splitter = nullptr;
    QToolButton* m_modeButton = nullptr;
    QToolButton* m_splitButton = nullptr;

    QTimer* m_hoverTimer = nullptr;
    QFrame* m_hoverCard = nullptr;
    QLabel* m_hoverTitle = nullptr;
    QLabel* m_hoverBody = nullptr;
    QString m_hoverTarget;
    bool m_hoverDangling = false;
};

} // namespace miniobsidian
