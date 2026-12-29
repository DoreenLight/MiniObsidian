#pragma once

#include "contracts/IKnowledgeEngine.h"

namespace miniobsidian {

// Owned by 黄曲月 (Core module).
// M0 stub: implement full markdown/wikilink/tag parsing, refactor, templates, and graph layout in M1/M2.
class DefaultKnowledgeEngine final : public IKnowledgeEngine {
public:
    DefaultKnowledgeEngine() = default;
    ~DefaultKnowledgeEngine() override = default;

    ParsedNote parseNote(const QString& relPath, const QString& rawMarkdown) const override;

    QString toPreviewMarkdown(
        const QString& rawMarkdown,
        const std::function<QString(const QString&)>& resolveTarget) const override;

    RefactorResult refactorSelection(const QString& sourceContent,
                                     int selStart,
                                     int selLength,
                                     const QString& newTitle) const override;

    QString renderTemplate(
        const QString& templateContent,
        const QString& title,
        const QDateTime& now = QDateTime::currentDateTime()) const override;

    TemplateRenderResult renderTemplateEx(
        const QString& templateContent,
        const QString& title,
        const QDateTime& now = QDateTime::currentDateTime()) const override;

    GraphData computeGraphLayout(
        const QVector<NoteMeta>& notes,
        const QVector<NoteLink>& links,
        const QString& centerRelPath = {},
        int maxHops = 0,
        const QSizeF& canvasSize = QSizeF(1000.0, 700.0)) const override;

    QString buildApiSystemPrompt(const AiRequest& request) const override;
    QVector<AiFileAction> parseAiFileActions(const QString& aiResponseText) const override;

    // --- [v2.0] Query syntax, unbounded Barnes-Hut graph, anchors & hover preview ---
    SearchQuerySpec parseSearchQuery(const QString& rawQuery,
                                     const QString& extraTagFilter = {}) const override;

    GraphData computeGraphLayoutEx(const QVector<NoteMeta>& notes,
                                   const QVector<NoteLink>& links,
                                   const GraphFilterOptions& options) const override;

    QString linkMentionInMarkdown(const QString& rawMarkdown,
                                  const UnlinkedMention& mention,
                                  const QString& targetTitle) const override;

    QString toHoverPreviewMarkdown(
        const QString& rawMarkdown,
        const std::function<QString(const QString&)>& resolveTarget,
        int maxChars = 500) const override;
};

} // namespace miniobsidian
