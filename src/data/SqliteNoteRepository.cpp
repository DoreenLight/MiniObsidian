#include "data/SqliteNoteRepository.h"

namespace miniobsidian {

SqliteNoteRepository::~SqliteNoteRepository()
{
    closeVault();
}

bool SqliteNoteRepository::openVault(const QString& vaultRootPath, QString* errorMsg)
{
    Q_UNUSED(errorMsg);
    m_vaultRootPath = vaultRootPath;
    m_open = !vaultRootPath.isEmpty();
    return m_open;
}

void SqliteNoteRepository::closeVault()
{
    m_open = false;
    m_vaultRootPath.clear();
}

bool SqliteNoteRepository::isOpen() const
{
    return m_open;
}

QString SqliteNoteRepository::vaultRootPath() const
{
    return m_vaultRootPath;
}

QVector<VaultFileEntry> SqliteNoteRepository::scanDiskChanges() const
{
    return {};
}

bool SqliteNoteRepository::upsertNoteIndex(const NoteDocument& doc,
                                           const ParsedNote& parsed,
                                           QString* errorMsg)
{
    Q_UNUSED(doc);
    Q_UNUSED(parsed);
    Q_UNUSED(errorMsg);
    return true;
}

bool SqliteNoteRepository::removeNoteIndex(const QString& relPath, QString* errorMsg)
{
    Q_UNUSED(relPath);
    Q_UNUSED(errorMsg);
    return true;
}

QVector<NoteMeta> SqliteNoteRepository::listAllNotes() const
{
    return {};
}

QHash<QString, int> SqliteNoteRepository::folderNoteCounts() const
{
    return {};
}

std::optional<NoteDocument> SqliteNoteRepository::readNote(const QString& relPath,
                                                           QString* errorMsg) const
{
    Q_UNUSED(relPath);
    Q_UNUSED(errorMsg);
    return std::nullopt;
}

bool SqliteNoteRepository::saveNote(const QString& relPath,
                                    const QString& content,
                                    const ParsedNote& parsed,
                                    QString* errorMsg)
{
    Q_UNUSED(relPath);
    Q_UNUSED(content);
    Q_UNUSED(parsed);
    Q_UNUSED(errorMsg);
    return false;
}

bool SqliteNoteRepository::createNote(const QString& relPath,
                                      const QString& initialContent,
                                      const ParsedNote& parsed,
                                      QString* errorMsg)
{
    Q_UNUSED(relPath);
    Q_UNUSED(initialContent);
    Q_UNUSED(parsed);
    Q_UNUSED(errorMsg);
    return false;
}

bool SqliteNoteRepository::renameNote(const QString& oldRelPath,
                                      const QString& newRelPath,
                                      const ParsedNote& parsed,
                                      QString* errorMsg)
{
    Q_UNUSED(oldRelPath);
    Q_UNUSED(newRelPath);
    Q_UNUSED(parsed);
    Q_UNUSED(errorMsg);
    return false;
}

bool SqliteNoteRepository::deleteNote(const QString& relPath, QString* errorMsg)
{
    Q_UNUSED(relPath);
    Q_UNUSED(errorMsg);
    return false;
}

qint64 SqliteNoteRepository::getDiskMtimeMs(const QString& relPath) const
{
    Q_UNUSED(relPath);
    return 0;
}

QString SqliteNoteRepository::resolveLinkTarget(const QString& targetTitle,
                                                  const QString& fromRelPath) const
{
    Q_UNUSED(targetTitle);
    Q_UNUSED(fromRelPath);
    return {};
}

QVector<NoteLink> SqliteNoteRepository::getOutgoingLinks(const QString& relPath) const
{
    Q_UNUSED(relPath);
    return {};
}

QVector<NoteLink> SqliteNoteRepository::getBacklinks(const QString& relPath) const
{
    Q_UNUSED(relPath);
    return {};
}

QVector<NoteLink> SqliteNoteRepository::getAllLinks() const
{
    return {};
}

QVector<TagStat> SqliteNoteRepository::listTagStats() const
{
    return {};
}

QVector<NoteMeta> SqliteNoteRepository::getNotesByTag(const QString& tagName) const
{
    Q_UNUSED(tagName);
    return {};
}

int SqliteNoteRepository::renameTagAcrossVault(const QString& oldTag,
                                               const QString& newTag,
                                               QString* errorMsg)
{
    Q_UNUSED(oldTag);
    Q_UNUSED(newTag);
    Q_UNUSED(errorMsg);
    return 0;
}

QStringList SqliteNoteRepository::listTemplates() const
{
    return {};
}

std::optional<QString> SqliteNoteRepository::readTemplate(const QString& templateRelPath) const
{
    Q_UNUSED(templateRelPath);
    return std::nullopt;
}

QVector<SearchHit> SqliteNoteRepository::searchNotes(const QString& query,
                                                     const QString& tagFilter) const
{
    Q_UNUSED(query);
    Q_UNUSED(tagFilter);
    return {};
}

} // namespace miniobsidian
