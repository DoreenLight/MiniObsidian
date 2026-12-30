#pragma once

#include "ui/Theme.h"

#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QPoint>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QWidget>

class QWebChannel;
class QWebEngineView;

namespace miniobsidian {

class WebEditorBridge;

// Embedded Chromium CodeMirror 6 + KaTeX + Mermaid + Highlight.js note view
// bridged over QWebChannel and a local vault:// attachment scheme.
class WebNoteEditor : public QWidget {
    Q_OBJECT
public:
    explicit WebNoteEditor(QWidget* parent = nullptr);
    ~WebNoteEditor() override = default;

    static void registerUrlSchemes();
    static bool isRuntimeEnabled();
    static void invalidateVaultAssetCache(const QString& vaultRoot = {});

    void setVaultRoot(const QString& vaultRoot);
    void setDocument(const QString& relPath,
                     const QString& title,
                     const QString& content,
                     const QString& mode);
    void setMode(const QString& mode);
    void setTheme(const ThemeColors& colors);
    void setCustomCss(const QString& css);
    void setZoom(double scale);
    void setReadableLineLength(bool enabled);
    void goToLine(int lineNumber, const QString& highlightTerm = {});
    void setKnownTitles(const QSet<QString>& titles);
    void setCompletionItems(const QJsonArray& items);
    void setHeadings(const QString& targetTitle, const QStringList& headings);
    void setEmbedContent(const QString& key, const QString& markdown);
    void invalidateEmbeds(const QString& suffixFilter = {});
    void setPropertyTypes(const QJsonObject& types);
    void setHotkeys(const QJsonObject& keymap);
    void insertText(const QString& text);
    void openFind();
    void openReplace();

signals:
    void contentChanged(const QString& content);
    void wikilinkClicked(const QString& target, const QString& anchor);
    void externalUrlClicked(const QUrl& url);
    void hoverPreviewRequested(const QString& target,
                               const QString& fromRelPath,
                               const QPoint& globalPos);
    void hoverPreviewHidden();
    void noteHeadingsRequested(const QString& targetTitle);
    void embedRequested(const QString& key, const QString& target, const QString& anchor);
    void pasteImageRequested(const QImage& image);
    void zoomChanged(double scale);
    void renameRequested(const QString& newTitle);
    void journalDateClicked(const QString& isoDate);
    void activeLineChanged(int lineNumber);
    void propertyTypeChanged(const QString& key, const QString& type);
    void contextMenuRequested(const QString& selectedText,
                              int selStart,
                              int selLength,
                              bool canRefactor,
                              const QPoint& globalPos);

private:
    friend class WebEditorBridge;

    void onBridgeReady();
    void syncAllToPage();
    void runJs(const QString& script);

    QWebEngineView* m_view = nullptr;
    QWebChannel* m_channel = nullptr;
    WebEditorBridge* m_bridge = nullptr;

    bool m_ready = false;
    QString m_vaultRoot;
    QString m_relPath;
    QString m_title;
    QString m_content;
    QString m_mode = QStringLiteral("live");
    ThemeColors m_colors = ThemeColors::lightTheme();
    QString m_customCss;
    double m_zoom = 1.0;
    bool m_readableLineLength = true;
    QSet<QString> m_knownTitles;
    QJsonArray m_completionItems;
    QJsonObject m_propertyTypes;
    QJsonObject m_hotkeysJson;
};

} // namespace miniobsidian
