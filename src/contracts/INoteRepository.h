#pragma once

#include "contracts/VaultModels.h"

#include <QHash>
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
};

} // namespace miniobsidian
