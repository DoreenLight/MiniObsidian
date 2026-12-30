#pragma once

#include "contracts/INoteRepository.h"

#include <QSet>
#include <QSqlDatabase>

namespace miniobsidian {

// Owned by 焦怡煖 (Data/Test module).

class SqliteNoteRepository final : public INoteRepository {
public:
    SqliteNoteRepository() = default;
    ~SqliteNoteRepository() override;

    bool openVault(const QString& vaultRootPath, QString* errorMsg = nullptr) override;
    void closeVault() override;
    bool isOpen() const override;
    QString vaultRootPath() const override;

    QVector<VaultFileEntry> scanDiskChanges() const override;
    bool upsertNoteIndex(const NoteDocument& doc,
                         const ParsedNote& parsed,
                         QString* errorMsg = nullptr) override;
    bool removeNoteIndex(const QString& relPath, QString* errorMsg = nullptr) override;

    QVector<NoteMeta> listAllNotes() const override;
    QHash<QString, int> folderNoteCounts() const override;
    std::optional<NoteDocument> readNote(const QString& relPath,
                                         QString* errorMsg = nullptr) const override;
    bool saveNote(const QString& relPath,
                  const QString& content,
                  const ParsedNote& parsed,
                  QString* errorMsg = nullptr) override;
    bool createNote(const QString& relPath,
                    const QString& initialContent,
                    const ParsedNote& parsed,
                    QString* errorMsg = nullptr) override;
    bool renameNote(const QString& oldRelPath,
                    const QString& newRelPath,
                    const ParsedNote& parsed,
                    QString* errorMsg = nullptr) override;
    bool deleteNote(const QString& relPath, QString* errorMsg = nullptr) override;
    qint64 getDiskMtimeMs(const QString& relPath) const override;

    QString resolveLinkTarget(const QString& targetTitle,
                              const QString& fromRelPath = {}) const override;
    QVector<NoteLink> getOutgoingLinks(const QString& relPath) const override;
    QVector<NoteLink> getBacklinks(const QString& relPath) const override;
    QVector<NoteLink> getAllLinks() const override;

    QVector<TagStat> listTagStats() const override;
    QVector<NoteMeta> getNotesByTag(const QString& tagName) const override;
    int renameTagAcrossVault(const QString& oldTag,
                             const QString& newTag,
                             QString* errorMsg = nullptr) override;

    QStringList listTemplates() const override;
    std::optional<QString> readTemplate(const QString& templateRelPath) const override;

    QVector<SearchHit> searchNotes(const QString& query,
                                   const QString& tagFilter = {}) const override;

    QVector<SearchHit> searchNotesAdvanced(const SearchQuerySpec& spec) const override;
    QVector<UnlinkedMention> findUnlinkedMentions(const QString& relPath, int maxResults = 50) const override;
    QVector<QPair<int, QString>> getNoteHeadings(const QString& relPath) const override;

    bool createFolder(const QString& relFolder, QString* errorMsg = nullptr) override;
    bool renameFolder(const QString& oldFolder,
                      const QString& newFolder,
                      QString* errorMsg = nullptr) override;
    bool deleteFolder(const QString& relFolder, QString* errorMsg = nullptr) override;
    QStringList listAttachments() const override;

    QMap<QString, QString> getNoteProperties(const QString& relPath) const override;
    QHash<QString, QMap<QString, QString>> listAllNoteProperties() const override;
    QVector<QPair<QString, int>> listPropertyKeyStats() const override;
    QStringList listPropertyValues(const QString& key, int limit = 50) const override;

    bool beginBulkIndex(QString* errorMsg = nullptr);
    bool endBulkIndex(QString* errorMsg = nullptr);
    void rollbackBulkIndex();

private:
    QString m_vaultRootPath;
    Q_DISABLE_COPY(SqliteNoteRepository)
    QSqlDatabase m_db;
    bool m_inBulkIndex = false;
    QSet<QString> m_bulkAffectedTitles;
    bool updateIndex(const QString& oldPath, const NoteDocument* doc,
                     const ParsedNote* parsed, QString* error);
};

} // namespace miniobsidian
