#pragma once

#include "contracts/VaultModels.h"

#include <QHash>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>
#include <optional>

namespace miniobsidian {

// Implemented by Data module (焦怡煖).
// Completely decoupled from IKnowledgeEngine: AppController parses markdown via IKnowledgeEngine
// and passes ParsedNote into repository methods.
class INoteRepository {
public:
    virtual ~INoteRepository() = default;

    // Vault lifecycle
    virtual bool openVault(const QString& vaultRootPath, QString* errorMsg = nullptr) = 0;
    virtual void closeVault() = 0;
    virtual bool isOpen() const = 0;
    virtual QString vaultRootPath() const = 0;

    // Incremental sync support (disk vs SQLite mtimeMs)
    virtual QVector<VaultFileEntry> scanDiskChanges() const = 0;
    virtual bool upsertNoteIndex(const NoteDocument& doc,
                                 const ParsedNote& parsed,
                                 QString* errorMsg = nullptr) = 0;
    virtual bool removeNoteIndex(const QString& relPath, QString* errorMsg = nullptr) = 0;

    // Note CRUD & queries
    virtual QVector<NoteMeta> listAllNotes() const = 0;
    virtual QHash<QString, int> folderNoteCounts() const = 0;
    virtual std::optional<NoteDocument> readNote(const QString& relPath,
                                                 QString* errorMsg = nullptr) const = 0;
    virtual bool saveNote(const QString& relPath,
                          const QString& content,
                          const ParsedNote& parsed,
                          QString* errorMsg = nullptr) = 0;
    virtual bool createNote(const QString& relPath,
                            const QString& initialContent,
                            const ParsedNote& parsed,
                            QString* errorMsg = nullptr) = 0;
    virtual bool renameNote(const QString& oldRelPath,
                            const QString& newRelPath,
                            const ParsedNote& parsed,
                            QString* errorMsg = nullptr) = 0;
    virtual bool deleteNote(const QString& relPath, QString* errorMsg = nullptr) = 0;
    virtual qint64 getDiskMtimeMs(const QString& relPath) const = 0;

    // Wikilinks & Backlinks
    virtual QString resolveLinkTarget(const QString& targetTitle,
                                      const QString& fromRelPath = {}) const = 0;
    virtual QVector<NoteLink> getOutgoingLinks(const QString& relPath) const = 0;
    virtual QVector<NoteLink> getBacklinks(const QString& relPath) const = 0;
    virtual QVector<NoteLink> getAllLinks() const = 0;

    // Tags
    virtual QVector<TagStat> listTagStats() const = 0;
    virtual QVector<NoteMeta> getNotesByTag(const QString& tagName) const = 0;
    virtual int renameTagAcrossVault(const QString& oldTag,
                                     const QString& newTag,
                                     QString* errorMsg = nullptr) = 0;

    // Templates (_templates/*.md)
    virtual QStringList listTemplates() const = 0;
    virtual std::optional<QString> readTemplate(const QString& templateRelPath) const = 0;

    // Full-text search (FTS5 trigram + short-query LIKE fallback)
    virtual QVector<SearchHit> searchNotes(const QString& query,
                                           const QString& tagFilter = {}) const = 0;

    // --- [v2.0] Non-pure virtual extensions with backward-compatible fallbacks ---

    // Advanced search: multi-term AND, -exclude, operators, BM25 title boost, per-line matches
    virtual QVector<SearchHit> searchNotesAdvanced(const SearchQuerySpec& spec) const
    {
        const QString tag = spec.tagFilters.isEmpty() ? QString() : spec.tagFilters.first();
        return searchNotes(spec.rawQuery, tag);
    }

    // Find prose mentions of this note's title or YAML aliases that are not yet [[wikilinked]]
    virtual QVector<UnlinkedMention> findUnlinkedMentions(const QString& relPath,
                                                          int maxResults = 50) const
    {
        Q_UNUSED(relPath);
        Q_UNUSED(maxResults);
        return {};
    }

    // Return (0-based lineNumber, headingText) pairs for [[note#heading]] completion & jump
    virtual QVector<QPair<int, QString>> getNoteHeadings(const QString& relPath) const
    {
        Q_UNUSED(relPath);
        return {};
    }

    // --- [v3.0] Folder management & vault attachments ---
    virtual bool createFolder(const QString& relFolder, QString* errorMsg = nullptr)
    {
        Q_UNUSED(relFolder);
        Q_UNUSED(errorMsg);
        return false;
    }

    virtual bool renameFolder(const QString& oldFolder,
                              const QString& newFolder,
                              QString* errorMsg = nullptr)
    {
        Q_UNUSED(oldFolder);
        Q_UNUSED(newFolder);
        Q_UNUSED(errorMsg);
        return false;
    }

    virtual bool deleteFolder(const QString& relFolder, QString* errorMsg = nullptr)
    {
        Q_UNUSED(relFolder);
        Q_UNUSED(errorMsg);
        return false;
    }

    virtual QStringList listAttachments() const { return {}; }

    // --- [v3.0 Phase 3B] YAML frontmatter properties index ---
    virtual QMap<QString, QString> getNoteProperties(const QString& relPath) const
    {
        Q_UNUSED(relPath);
        return {};
    }

    virtual QHash<QString, QMap<QString, QString>> listAllNoteProperties() const { return {}; }

    virtual QVector<QPair<QString, int>> listPropertyKeyStats() const { return {}; }

    virtual QStringList listPropertyValues(const QString& key, int limit = 50) const
    {
        Q_UNUSED(key);
        Q_UNUSED(limit);
        return {};
    }
};

} // namespace miniobsidian
