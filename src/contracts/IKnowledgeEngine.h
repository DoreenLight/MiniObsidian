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

    // --- [v2.0] Non-pure virtual extensions with backward-compatible fallbacks ---

    // Parse query syntax: AND terms, -exclude, "exact phrase", tag:, path:, title:
    virtual SearchQuerySpec parseSearchQuery(const QString& rawQuery,
                                             const QString& extraTagFilter = {}) const
    {
        SearchQuerySpec spec;
        spec.rawQuery = rawQuery.trimmed();
        if (!spec.rawQuery.isEmpty()) {
            spec.includeTerms.push_back(spec.rawQuery);
        }
        const QString tag = extraTagFilter.trimmed();
        if (!tag.isEmpty()) {
            spec.tagFilters.push_back(tag);
        }
        return spec;
    }

    // Extended graph layout: filtering, local 1..3-hop centered layout, unbounded Barnes-Hut O(N log N)
    virtual GraphData computeGraphLayoutEx(const QVector<NoteMeta>& notes,
                                           const QVector<NoteLink>& links,
                                           const GraphFilterOptions& options) const
    {
        return computeGraphLayout(notes, links, options.centerRelPath, options.maxHops);
    }

    // Safely convert an unlinked mention into [[targetTitle]] or [[targetTitle|matchedTerm]]
    virtual QString linkMentionInMarkdown(const QString& rawMarkdown,
                                          const UnlinkedMention& mention,
                                          const QString& targetTitle) const
    {
        Q_UNUSED(mention);
        Q_UNUSED(targetTitle);
        return rawMarkdown;
    }

    // Truncate & preprocess markdown for hover preview cards without breaking fences or wikilinks
    virtual QString toHoverPreviewMarkdown(
        const QString& rawMarkdown,
        const std::function<QString(const QString&)>& resolveTarget,
        int maxChars = 500) const
    {
        const QString full = toPreviewMarkdown(rawMarkdown, resolveTarget);
        return full.size() > maxChars ? full.left(maxChars) : full;
    }

    // Extended template rendering supporting Templater JS blocks and tp.file.move() target redirection
    virtual TemplateRenderResult renderTemplateEx(
        const QString& templateContent,
        const QString& title,
        const QDateTime& now = QDateTime::currentDateTime()) const
    {
        return TemplateRenderResult{renderTemplate(templateContent, title, now), {}};
    }
};

} // namespace miniobsidian
