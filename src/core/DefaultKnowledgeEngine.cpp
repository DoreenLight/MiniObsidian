#include "core/DefaultKnowledgeEngine.h"

#include <QFileInfo>

namespace miniobsidian {

ParsedNote DefaultKnowledgeEngine::parseNote(const QString& relPath, const QString& rawMarkdown) const
{
    ParsedNote parsed;
    parsed.relPath = relPath;
    parsed.title = QFileInfo(relPath).completeBaseName();
    parsed.summary = rawMarkdown.left(150).simplified();
    return parsed;
}

QString DefaultKnowledgeEngine::toPreviewMarkdown(
    const QString& rawMarkdown,
    const std::function<QString(const QString&)>& resolveTarget) const
{
    Q_UNUSED(resolveTarget);
    return rawMarkdown;
}

RefactorResult DefaultKnowledgeEngine::refactorSelection(const QString& sourceContent,
                                                         int selStart,
                                                         int selLength,
                                                         const QString& newTitle) const
{
    RefactorResult res;
    res.newNoteTitle = newTitle;
    res.insertedWikilink = QStringLiteral("[[%1]]").arg(newTitle);
    res.newNoteContent = sourceContent.mid(selStart, selLength);
    res.updatedSourceContent = sourceContent;
    if (selStart >= 0 && selLength >= 0 && selStart + selLength <= sourceContent.size()) {
        res.updatedSourceContent.replace(selStart, selLength, res.insertedWikilink);
    }
    return res;
}

QString DefaultKnowledgeEngine::renderTemplate(const QString& templateContent,
                                               const QString& title,
                                               const QDateTime& now) const
{
    QString out = templateContent;
    out.replace(QStringLiteral("{{title}}"), title);
    out.replace(QStringLiteral("{{date}}"), now.toString(QStringLiteral("yyyy-MM-dd")));
    out.replace(QStringLiteral("{{time}}"), now.toString(QStringLiteral("HH:mm")));
    out.replace(QStringLiteral("{{datetime}}"), now.toString(QStringLiteral("yyyy-MM-dd HH:mm")));
    return out;
}

GraphData DefaultKnowledgeEngine::computeGraphLayout(const QVector<NoteMeta>& notes,
                                                       const QVector<NoteLink>& links,
                                                       const QString& centerRelPath,
                                                       int maxHops,
                                                       const QSizeF& canvasSize) const
{
    Q_UNUSED(links);
    Q_UNUSED(centerRelPath);
    Q_UNUSED(maxHops);
    Q_UNUSED(canvasSize);
    GraphData graph;
    for (int i = 0; i < notes.size(); ++i) {
        GraphNode node;
        node.id = notes[i].relPath;
        node.title = notes[i].title;
        node.relPath = notes[i].relPath;
        node.x = 120.0 + (i % 4) * 180.0;
        node.y = 120.0 + (i / 4) * 140.0;
        graph.nodes.push_back(node);
    }
    return graph;
}

QString DefaultKnowledgeEngine::buildApiSystemPrompt(const AiRequest& request) const
{
    Q_UNUSED(request);
    return QStringLiteral("You are an AI collaborator inside MiniObsidian.");
}

QVector<AiFileAction> DefaultKnowledgeEngine::parseAiFileActions(const QString& aiResponseText) const
{
    Q_UNUSED(aiResponseText);
    return {};
}

} // namespace miniobsidian
