#pragma once

#include "contracts/VaultModels.h"

#include <QDateTime>
#include <QSizeF>
#include <QString>
#include <QVector>
#include <functional>

namespace miniobsidian {

// Implemented by Core module (黄曲月).
// Pure logic/algorithms: no filesystem, SQLite, or QtWidgets dependencies.
class IKnowledgeEngine {
public:
    virtual ~IKnowledgeEngine() = default;

    // Parse frontmatter, [[wikilinks]], #tags, and summary from raw markdown
    virtual ParsedNote parseNote(const QString& relPath, const QString& rawMarkdown) const = 0;

    // Convert [[target|alias]] to [alias](wikilink://target) for QTextBrowser::setMarkdown()
    virtual QString toPreviewMarkdown(
        const QString& rawMarkdown,
        const std::function<QString(const QString&)>& resolveTarget) const = 0;

    // Note Refactor: extract selection into a new note and replace selection with [[newTitle]]
    virtual RefactorResult refactorSelection(const QString& sourceContent,
                                             int selStart,
                                             int selLength,
                                             const QString& newTitle) const = 0;

    // Templater / TimeStamper variable substitution: {{title}}, {{date}}, {{time}}, {{datetime}}
    virtual QString renderTemplate(
        const QString& templateContent,
        const QString& title,
        const QDateTime& now = QDateTime::currentDateTime()) const = 0;

    // Graph topology + layout coordinates (global when centerRelPath empty; local N-hop otherwise)
    virtual GraphData computeGraphLayout(
        const QVector<NoteMeta>& notes,
        const QVector<NoteLink>& links,
        const QString& centerRelPath = {},
        int maxHops = 0,
        const QSizeF& canvasSize = QSizeF(1000.0, 700.0)) const = 0;

    // Claudian AI context assembly & structured vault-action parsing
    virtual QString buildApiSystemPrompt(const AiRequest& request) const = 0;
    virtual QVector<AiFileAction> parseAiFileActions(const QString& aiResponseText) const = 0;
};

} // namespace miniobsidian
