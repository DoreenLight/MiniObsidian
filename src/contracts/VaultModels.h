#pragma once

#include <QHash>
#include <QMap>
#include <QMetaType>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

namespace miniobsidian {

// Path convention across all modules:
// relPath is relative to vault root, uses forward slashes '/', and ends with ".md"
// Example: "algorithm/binary_search.md"

struct NoteMeta {
    QString relPath;
    QString title;       // Filename without ".md"
    QString folderPath;  // Relative folder path, "" for vault root
    qint64 mtimeMs = 0;
    QString summary;     // First ~150 chars for preview & search fallback
    int backlinkCount = 0;
    QStringList tags;
    QStringList aliases = {}; // [v2.0] YAML aliases for completion, resolution, unlinked mentions
};

struct NoteDocument {
    NoteMeta meta;
    QString content;
};

struct NoteLink {
    QString sourcePath;
    QString targetTitle;
    QString targetPath;  // Empty when dangling (target note does not exist yet)
    QString alias;
    bool resolved = false;
    QString anchor = {};         // [v2.0] [[note#heading]] anchor heading
    int lineNumber = -1;         // [v2.0] 0-based line number in source note
    QString contextSnippet = {}; // [v2.0] surrounding line/paragraph snippet
};

struct ParsedNote {
    QString relPath;
    QString title;
    QString summary;
    QStringList tags;
    QMap<QString, QString> frontmatter;
    QVector<NoteLink> outgoingLinks;
    QStringList aliases = {};                     // [v2.0] YAML aliases
    QVector<QPair<int, QString>> headings = {};   // [v2.0] (0-based lineNumber, headingText)
};

struct GraphNode {
    QString id;          // relPath for existing notes, or "dangling:<title>"
    QString title;
    QString relPath;     // Empty when isDangling == true
    double x = 0.0;
    double y = 0.0;
    int degree = 0;
    QString primaryTag;
    QStringList tags = {};
    bool isDangling = false;
};

struct GraphEdge {
    QString sourceId;
    QString targetId;
    bool isDangling = false;
};

struct GraphData {
    QVector<GraphNode> nodes;
    QVector<GraphEdge> edges;
};

struct SearchMatchLine {
    int lineNumber = 0;   // 0-based line number for NoteTab::goToLine()
    int column = 0;       // 0-based start offset within line
    int length = 0;       // highlight length
    QString lineText = {};
};

struct SearchHit {
    QString relPath;
    QString title;
    QString snippet;
    QStringList tags;
    double score = 0.0;
    int totalMatches = 0;                 // [v2.0] total occurrences in this note
    QVector<SearchMatchLine> matches = {}; // [v2.0] per-line hit excerpts
};

struct SearchQuerySpec {
    QString rawQuery = {};
    QStringList includeTerms = {}; // AND terms (words, quoted phrases, or regex patterns)
    QStringList excludeTerms = {}; // -excluded terms
    QStringList tagFilters = {};   // tag:#xxx + UI tag chip
    QString pathPrefix = {};       // path:folder/prefix
    QString titleFilter = {};      // title:keyword
    bool caseSensitive = false;
    QVector<QPair<QString, QString>> propertyFilters = {}; // [key:value] or [key]
    QVector<QPair<QString, QString>> excludedPropertyFilters = {}; // -[key:value] or -[key]
    bool useRegex = false;
};

struct BaseTableResult {
    QString basePath = {};
    QString viewName = {};
    QStringList availableViews = {};
    QStringList columns = {};
    QVector<QStringList> rows = {};
    QStringList rowPaths = {};
    QString viewType = QStringLiteral("table"); // "table" or "cards"
    QString imageProperty = {};                 // e.g. "note.封面" / "note.封面色彩代码"
    QString imageFit = QStringLiteral("cover"); // "cover" or "contain"
    double imageAspectRatio = 0.75;             // height / width ratio
    int cardSize = 200;                         // card width px
    QStringList rowImages = {};                 // per-row image/color value
    QVector<int> columnWidths = {};             // per-column width hints from .base columnSize
    QString rowHeight = {};                     // "short", "medium", "tall"
};

struct UnlinkedMention {
    QString sourcePath = {};
    QString sourceTitle = {};
    int lineNumber = 0;       // 0-based
    int matchStart = 0;       // 0-based char offset within line
    int matchLength = 0;
    QString matchedTerm = {}; // matched note title or YAML alias
    QString contextSnippet = {};
};

struct GraphColorGroup {
    QString query = {};
    QString colorHex = {};
};

struct GraphFilterOptions {
    QString centerRelPath = {}; // empty = global graph; non-empty = local subgraph center
    int maxHops = 1;            // 1..3 for local graph
    bool showDangling = true;
    bool showOrphans = true;
    QString searchFilter = {};  // filter nodes by title / path / #tag
    bool showTags = false;
    QVector<GraphColorGroup> colorGroups = {};
    double textFadeThreshold = 0.45;
    double nodeSizeScale = 1.0;
    double linkThickness = 1.0;
    double centerStrength = 1.0;
    double repelStrength = 1.0;
    double linkDistance = 1.0;
};

struct AiToolEvent {
    QString callId = {};
    QString toolName = {};
    QString summary = {};
    QString detail = {};
    bool finished = false;
    bool ok = true;
};

struct HoverPreviewData {
    QString targetTitle = {};
    QString relPath = {};         // empty if dangling
    QString previewMarkdown = {}; // preprocessed first ~500 chars
    QStringList tags = {};
    bool exists = false;
};

struct TagStat {
    QString tagName;
    int noteCount = 0;
};

struct RefactorResult {
    QString updatedSourceContent;
    QString newNoteTitle;
    QString newNoteContent;
    QString insertedWikilink;
};

struct TemplateRenderResult {
    QString content;
    QString targetRelPath = {}; // Non-empty when template invokes tp.file.move(...)
};

struct VaultFileEntry {
    QString relPath;
    qint64 mtimeMs = 0;
    bool deleted = false;
};

enum class AiBackendType {
    HttpApi,
    LocalCli
};

struct AiConfig {
    AiBackendType backendType = AiBackendType::HttpApi;
    QString apiBaseUrl;
    QString apiKey;
    QString apiModel;
    QString cliExecutable;
    QString cliArgsTemplate;
    bool autoApply = false;
};

struct AiMessage {
    QString role; // "user", "assistant", "system"
    QString content;
};

struct AiSessionMeta {
    QString id;
    QString title;
    qint64 updatedAtMs = 0;
    bool archived = false;
};

enum class AiActionType {
    CreateNote,
    ReplaceNote,
    AppendNote,
    InsertLinks
};

struct AiFileAction {
    AiActionType type = AiActionType::CreateNote;
    QString targetRelPath;
    QString content;
    QString description;
};

struct AiRequest {
    QString userPrompt;
    QString vaultRootPath;
    NoteDocument activeNote;
    QVector<NoteDocument> linkedNotes; // 1-hop outgoing + backlink notes
    QVector<NoteDocument> extraNotes;
    QVector<AiMessage> history;
};

void registerContractMetaTypes();

} // namespace miniobsidian

Q_DECLARE_METATYPE(miniobsidian::AiFileAction)
Q_DECLARE_METATYPE(miniobsidian::AiSessionMeta)
Q_DECLARE_METATYPE(miniobsidian::AiToolEvent)
Q_DECLARE_METATYPE(miniobsidian::BaseTableResult)
Q_DECLARE_METATYPE(miniobsidian::GraphColorGroup)
Q_DECLARE_METATYPE(miniobsidian::GraphData)
Q_DECLARE_METATYPE(miniobsidian::GraphFilterOptions)
Q_DECLARE_METATYPE(miniobsidian::HoverPreviewData)
Q_DECLARE_METATYPE(miniobsidian::SearchHit)
Q_DECLARE_METATYPE(miniobsidian::SearchQuerySpec)
Q_DECLARE_METATYPE(miniobsidian::UnlinkedMention)
