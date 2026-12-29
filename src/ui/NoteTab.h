#pragma once

#include "contracts/VaultModels.h"

#include <QWidget>

class QPlainTextEdit;
class QSplitter;
class QTextBrowser;
class QToolButton;
class QUrl;

namespace miniobsidian {

// One note tab: editor <-> preview single-pane toggle, optional split view,
// wikilink interception and the single-line external-change banner.
class NoteTab : public QWidget {
    Q_OBJECT
public:
    NoteTab(const NoteDocument& doc, const QString& previewMarkdown, QWidget* parent = nullptr);

    QString relPath() const { return m_relPath; }
    QString title() const { return m_title; }

    void updateContent(const NoteDocument& doc, const QString& previewMarkdown);
    void showExternalBanner();
    void hideExternalBanner();

signals:
    void saveRequested(const QString& relPath, const QString& content);
    void wikilinkClicked(const QString& targetTitle);
    void reloadRequested(const QString& relPath);

private:
    enum class Mode {
        Edit,
        Preview,
        Split
    };

    void applyMode();
    void refreshPreview();
    void handleAnchor(const QUrl& url);

    QString m_relPath;
    QString m_title;
    QString m_previewSource;
    QString m_loadedContent;
    bool m_loading = false;
    Mode m_mode = Mode::Edit;

    QWidget* m_banner = nullptr;
    QPlainTextEdit* m_editor = nullptr;
    QTextBrowser* m_preview = nullptr;
    QSplitter* m_splitter = nullptr;
    QToolButton* m_modeButton = nullptr;
    QToolButton* m_splitButton = nullptr;
};

} // namespace miniobsidian
