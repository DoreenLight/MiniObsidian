#pragma once

#include <QHash>
#include <QMap>
#include <QMetaType>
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
};

struct ParsedNote {
    QString relPath;
    QString title;
    QString summary;
    QStringList tags;
    QMap<QString, QString> frontmatter;
    QVector<NoteLink> outgoingLinks;
};

struct GraphNode {
    QString id;          // relPath for existing notes, or "dangling:<title>"
    QString title;
    QString relPath;     // Empty when isDangling == true
    double x = 0.0;
    double y = 0.0;
    int degree = 0;
    QString primaryTag;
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

struct SearchHit {
    QString relPath;
    QString title;
    QString snippet;
    QStringList tags;
    double score = 0.0;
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

} // namespace miniobsidian

Q_DECLARE_METATYPE(miniobsidian::AiFileAction)
