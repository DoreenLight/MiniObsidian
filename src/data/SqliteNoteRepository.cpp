#include "data/SqliteNoteRepository.h"

#include "MarkdownRewrite.h"

#include <QRegularExpression>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>

namespace miniobsidian {
namespace {
bool fail(QString* error, const QString& message)
{
    if (error)
        *error = message;
    return false;
}

bool isIgnoredDirName(const QString& name, bool allowTemplates)
{
    if (!name.compare(".git", Qt::CaseInsensitive)
        || !name.compare(".miniobsidian", Qt::CaseInsensitive)
        || !name.compare(".obsidian", Qt::CaseInsensitive)
        || !name.compare(".trash", Qt::CaseInsensitive)
        || !name.compare(".stfolder", Qt::CaseInsensitive)
        || !name.compare("node_modules", Qt::CaseInsensitive)) {
        return true;
    }
    return !allowTemplates && !name.compare("_templates", Qt::CaseInsensitive);
}

// Reject aliases and links before creating directories or opening files.
QString checkedPath(const QString& root, const QString& rel, bool templ = false)
{
    if (root.isEmpty() || !rel.endsWith(".md", Qt::CaseInsensitive)
        || rel.contains('\\') || rel.contains(':') || rel.contains(QChar::Null)
        || templ != rel.startsWith("_templates/"))
        return {};
    QString path = root;
    const QStringList parts = rel.split('/');
    for (int i = 0; i < parts.size(); ++i) {
        const auto& part = parts.at(i);
        const bool isDirSegment = (i + 1 < parts.size());
        if (part.isEmpty() || part.endsWith('.') || part.endsWith(' ')
            || (isDirSegment && isIgnoredDirName(part, templ))
            || (!isDirSegment && (!part.compare(".git", Qt::CaseInsensitive)
                                  || !part.compare(".miniobsidian", Qt::CaseInsensitive)
                                  || !part.compare(".obsidian", Qt::CaseInsensitive)
                                  || !part.compare(".trash", Qt::CaseInsensitive)
                                  || (!templ && !part.compare("_templates", Qt::CaseInsensitive)))))
            return {};
        path = QDir(path).filePath(part);
        QFileInfo info(path);
        if (info.isSymLink() || info.isJunction())
            return {};
    }
    return path;
}

QString checkedFolderPath(const QString& root, const QString& relFolder)
{
    if (root.isEmpty() || relFolder.isEmpty()
        || relFolder.contains('\\') || relFolder.contains(':') || relFolder.contains(QChar::Null)) {
        return {};
    }
    QString path = root;
    const QStringList parts = relFolder.split('/');
    for (const QString& part : parts) {
        if (part.isEmpty() || part == QLatin1String(".") || part == QLatin1String("..")
            || part.endsWith('.') || part.endsWith(' ')
            || isIgnoredDirName(part, false)) {
            return {};
        }
        path = QDir(path).filePath(part);
        const QFileInfo info(path);
        if (info.isSymLink() || info.isJunction()) {
            return {};
        }
    }
    return path;
}

QString folder(const QString& path)
{
    return path.contains('/') ? path.left(path.lastIndexOf('/')) : QStringLiteral("");
}

QSqlQuery query(const QSqlDatabase& db, const QString& sql, const QVariantList& args = {})
{
    QSqlQuery q(db);
    if (q.prepare(sql)) {
        for (const auto& arg : args)
            q.addBindValue(arg);
        if (q.exec())
            return q;
    }
    qWarning() << q.lastError().text();
    return q;
}

template<class Operation>
bool transaction(QSqlDatabase db, QString* error, Operation op)
{
    // SQLite savepoints nest, so a vault rewrite can reuse the single-note transactions.
    QSqlQuery control(db);
    if (!control.exec("SAVEPOINT note_write"))
        return fail(error, control.lastError().text());
    auto exec = [&](const QString& sql, const QVariantList& args = {}) {
        auto q = query(db, sql, args);
        return q.isActive() || fail(error, q.lastError().text());
    };
    if (op(exec)) {
        if (control.exec("RELEASE note_write"))
            return true;
        fail(error, control.lastError().text());
    }
    control.exec("ROLLBACK TO note_write");
    control.exec("RELEASE note_write");
    return false;
}

QStringList aliasesFor(const QSqlDatabase& db, const QString& path)
{
    QStringList aliases;
    auto q = query(db, "SELECT alias FROM note_aliases WHERE path=? ORDER BY rowid", {path});
    while (q.next())
        aliases << q.value(0).toString();
    return aliases;
}

QStringList tagsFor(const QSqlDatabase& db, const QString& path)
{
    QStringList tags;
    auto q = query(db, "SELECT tag FROM tags WHERE path=? ORDER BY rowid", {path});
    while (q.next())
        tags << q.value(0).toString();
    return tags;
}

QVector<NoteMeta> metadata(const QSqlDatabase& db, const QString& where = {},
                           const QVariantList& args = {})
{
    QVector<NoteMeta> result;
    auto q = query(db, "SELECT path,title,mtime,summary,"
                       "(SELECT COUNT(DISTINCT source) FROM links WHERE target_path=n.path) "
                       "FROM notes n " + where + " ORDER BY path", args);
    while (q.next()) {
        const auto path = q.value(0).toString();
        result.append(NoteMeta{path, q.value(1).toString(), folder(path), q.value(2).toLongLong(),
                               q.value(3).toString(), q.value(4).toInt(), tagsFor(db, path),
                               aliasesFor(db, path)});
    }
    return result;
}

QVector<NoteLink> linksFor(const QSqlDatabase& db, const QString& where = {},
                           const QVariantList& args = {})
{
    QVector<NoteLink> result;
    auto q = query(db, "SELECT source,target,target_path,alias,anchor,line_no,context FROM links " + where
                       + " ORDER BY source,rowid", args);
    while (q.next())
        result.append(NoteLink{q.value(0).toString(), q.value(1).toString(), q.value(2).toString(),
                               q.value(3).toString(), !q.isNull(2), q.value(4).toString(),
                               q.value(5).toInt(), q.value(6).toString()});
    return result;
}

QString linkKey(QString title)
{
    title = title.trimmed();
    if (title.startsWith("[[") && title.endsWith("]]"))
        title = title.mid(2, title.size() - 4).section('|', 0, 0).trimmed();
    title = title.section('#', 0, 0).trimmed();
    if (title.endsWith(".md", Qt::CaseInsensitive))
        title.chop(3);
    return title;
}

// Keep the pre-edit bytes until the SQLite batch commits. Never restore over an external edit.
struct FileEdit {
    QString path;
    QByteArray before;
    QByteArray after;
};

bool replaceFile(const FileEdit& edit, QString* error)
{
    QFile file(edit.path);
    if (!file.open(QIODevice::ReadOnly) || file.readAll() != edit.before
        || file.error() != QFileDevice::NoError)
        return fail(error, "File changed during rewrite: " + edit.path);
    file.close();
    QSaveFile output(edit.path);
    if (!output.open(QIODevice::WriteOnly) || output.write(edit.after) != edit.after.size()
        || !output.commit())
        return fail(error, output.errorString());
    return true;
}

class RewriteBatch {
public:
    RewriteBatch(SqliteNoteRepository& repo, const QSqlDatabase& db) : repo(repo), db(db) {}

    // Cached links and tags describe the last indexed text, not unsynced external changes.
    std::optional<NoteDocument> read(const QString& path, QString* error) const
    {
        auto doc = repo.readNote(path, error);
        if (!doc)
            return std::nullopt;
        auto q = query(db, "SELECT body FROM notes_fts JOIN notes n ON n.id=notes_fts.rowid "
                           "WHERE n.path=?", {path});
        if (!q.next() || q.value(0).toString() != doc->content) {
            fail(error, "Sync external changes before renaming: " + path);
            return std::nullopt;
        }
        return doc;
    }

    bool apply(NoteDocument doc, const QString& content, ParsedNote parsed, QString* error)
    {
        const auto path = doc.meta.relPath;
        const auto full = checkedPath(repo.vaultRootPath(), path);
        QFile file(full);
        if (full.isEmpty() || !file.open(QIODevice::ReadOnly))
            return fail(error, "Cannot open " + path);
        const auto bytes = file.readAll();
        file.close();
        const QByteArray bom = bytes.startsWith("\xef\xbb\xbf") ? QByteArray("\xef\xbb\xbf") : QByteArray();
        if (bytes != bom + doc.content.toUtf8())
            return fail(error, "Invalid UTF-8 or concurrent edit: " + path);
        FileEdit edit{full, bytes, bom + content.toUtf8()};
        if (!replaceFile(edit, error))
            return false;
        edits.append(edit);
        doc.content = content;
        doc.meta.mtimeMs = repo.getDiskMtimeMs(path);
        parsed.aliases = doc.meta.aliases;
        parsed.headings = repo.getNoteHeadings(path);
        const auto lines = content.split('\n');
        for (auto& link : parsed.outgoingLinks)
            if (link.lineNumber >= 0 && link.lineNumber < lines.size())
                link.contextSnippet = lines.at(link.lineNumber).trimmed();
        for (auto& heading : parsed.headings)
            if (heading.first >= 0 && heading.first < lines.size())
                heading.second = lines.at(heading.first).trimmed().remove(QRegularExpression("^#+\\s+"));
        parsed.summary = rewrite::summary(content);
        return repo.upsertNoteIndex(doc, parsed, error);
    }

    void restore(QString* error)
    {
        for (const auto& edit : edits) {
            QString reason;
            if (!replaceFile({edit.path, edit.after, edit.before}, &reason)) {
                if (error)
                    *error += "\nRollback failed: " + reason;
                qWarning() << reason;
            }
        }
    }

private:
    SqliteNoteRepository& repo;
    const QSqlDatabase& db;
    QVector<FileEdit> edits;
};
} // namespace

SqliteNoteRepository::~SqliteNoteRepository()
{
    closeVault();
}

bool SqliteNoteRepository::openVault(const QString& path, QString* error)
{
    closeVault();
    if (path.isEmpty() || !QFileInfo(path).isDir())
        return fail(error, "Vault directory does not exist");
    QDir root(QFileInfo(path).canonicalFilePath());
    QFileInfo cache(root.filePath(".miniobsidian"));
    QFileInfo index(root.filePath(".miniobsidian/index.db"));
    if (cache.isSymLink() || cache.isJunction() || index.isSymLink()
        || !root.mkpath(".miniobsidian"))
        return fail(error, "Invalid vault cache directory");

    if (!QSqlDatabase::isDriverAvailable(QStringLiteral("QSQLITE"))) {
        return fail(error,
                    QStringLiteral("QSQLITE driver not loaded (available drivers: [%1]). "
                                   "Please check sqldrivers/qsqlite.dll.")
                        .arg(QSqlDatabase::drivers().join(QStringLiteral(", "))));
    }

    m_db = QSqlDatabase::addDatabase("QSQLITE", QUuid::createUuid().toString());
    m_db.setDatabaseName(index.absoluteFilePath());
    if (!m_db.open()) {
        fail(error, m_db.lastError().text());
        closeVault();
        return false;
    }
    query(m_db, "PRAGMA journal_mode = WAL");
    query(m_db, "PRAGMA synchronous = NORMAL");
    query(m_db, "PRAGMA temp_store = MEMORY");
    query(m_db, "PRAGMA cache_size = -16000");
    int version = -1;
    {
        auto q = query(m_db, "PRAGMA user_version");
        if (q.next())
            version = q.value(0).toInt();
    }
    if (version < 0 || version > 3) {
        closeVault();
        return fail(error, "Unsupported index version");
    }
    const QStringList schema = {
        "CREATE TABLE IF NOT EXISTS notes(id INTEGER PRIMARY KEY,path TEXT UNIQUE,title TEXT,mtime INTEGER,summary TEXT)",
        "CREATE INDEX IF NOT EXISTS titles ON notes(title)",
        "CREATE TABLE IF NOT EXISTS links(source TEXT,target TEXT,target_path TEXT,alias TEXT,key_title TEXT,"
        "anchor TEXT DEFAULT '',line_no INTEGER DEFAULT -1,context TEXT DEFAULT '')",
        "CREATE TABLE IF NOT EXISTS note_aliases(path TEXT,alias TEXT,PRIMARY KEY(path,alias))",
        "CREATE INDEX IF NOT EXISTS idx_aliases_name ON note_aliases(alias)",
        "CREATE TABLE IF NOT EXISTS note_headings(path TEXT,line_no INTEGER,heading TEXT)",
        "CREATE INDEX IF NOT EXISTS idx_headings_path ON note_headings(path,line_no)",
        "CREATE TABLE IF NOT EXISTS note_properties(path TEXT,key TEXT,value TEXT)",
        "CREATE INDEX IF NOT EXISTS idx_props_kv ON note_properties(key,value)",
        "CREATE INDEX IF NOT EXISTS idx_props_path ON note_properties(path)",
        "CREATE INDEX IF NOT EXISTS sources ON links(source)",
        "CREATE INDEX IF NOT EXISTS targets ON links(target_path)",
        "CREATE INDEX IF NOT EXISTS link_titles ON links(key_title)",
        "CREATE TABLE IF NOT EXISTS tags(path TEXT,tag TEXT,PRIMARY KEY(path,tag))",
        "CREATE INDEX IF NOT EXISTS tag_names ON tags(tag)",
        "CREATE VIRTUAL TABLE IF NOT EXISTS notes_fts USING fts5(title,body,tokenize='trigram')"
    };
    if (!transaction(m_db, error, [&](auto exec) {
            // Only the index is disposable. The next disk scan reports every Markdown file.
            if (version < 3) {
                for (const auto* table :
                     {"notes_fts", "links", "tags", "note_aliases", "note_headings", "note_properties", "notes"})
                    if (!exec(QStringLiteral("DROP TABLE IF EXISTS ") + table))
                        return false;
            }
            for (const auto& sql : schema)
                if (!exec(sql))
                    return false;
            return version == 3 || exec("PRAGMA user_version = 3");
        })) {
        closeVault();
        return false;
    }
    m_vaultRootPath = root.absolutePath();
    return true;
}

void SqliteNoteRepository::closeVault()
{
    m_vaultRootPath.clear();
    if (!m_db.isValid())
        return;
    if (m_db.isOpen()) {
        if (m_inBulkIndex) {
            rollbackBulkIndex();
        }
        query(m_db, "PRAGMA wal_checkpoint(TRUNCATE)");
    }
    const auto name = m_db.connectionName();
    m_db.close();
    m_db = QSqlDatabase();
    QSqlDatabase::removeDatabase(name);
}

bool SqliteNoteRepository::isOpen() const { return m_db.isOpen(); }
QString SqliteNoteRepository::vaultRootPath() const { return m_vaultRootPath; }

QVector<VaultFileEntry> SqliteNoteRepository::scanDiskChanges() const
{
    QVector<VaultFileEntry> changes;
    if (!isOpen())
        return changes;
    QMap<QString, qint64> indexed;
    auto q = query(m_db, "SELECT path,mtime FROM notes");
    while (q.next())
        indexed.insert(q.value(0).toString(), q.value(1).toLongLong());

    QStringList dirs{""};
    while (!dirs.isEmpty()) {
        const auto prefix = dirs.takeLast();
        QDir dir(QDir(m_vaultRootPath).filePath(prefix));
        for (const auto& info : dir.entryInfoList(QDir::AllEntries | QDir::Hidden
                                                 | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
            const auto name = info.fileName();
            if (info.isJunction() || isIgnoredDirName(name, false))
                continue;
            const auto path = prefix + name;
            if (info.isDir()) {
                dirs << path + "/";
            } else if (name.endsWith(".md", Qt::CaseInsensitive)) {
                const auto time = info.lastModified().toMSecsSinceEpoch();
                if (!indexed.contains(path) || indexed.value(path) != time)
                    changes.append(VaultFileEntry{path, time, false});
                indexed.remove(path);
            }
        }
    }
    for (auto it = indexed.cbegin(); it != indexed.cend(); ++it)
        changes.append(VaultFileEntry{it.key(), 0, true});
    return changes;
}

QString SqliteNoteRepository::resolveLinkTarget(const QString& title, const QString& from) const
{
    if (!isOpen())
        return {};
    const auto key = linkKey(title);
    if (key.isEmpty())
        return from;
    if (key.contains('/')) {
        auto q = query(m_db, "SELECT path FROM notes WHERE path=?", {key + ".md"});
        return q.next() ? q.value(0).toString() : QString();
    }
    // Prefer a sibling, then the root note, then stable lexical order.
    const auto dir = folder(from);
    const auto local = dir.isEmpty() ? key + ".md" : dir + "/" + key + ".md";
    auto q = query(m_db, "SELECT path FROM notes WHERE title=? "
                         "ORDER BY path=? DESC,path=? DESC,path LIMIT 1", {key, local, key + ".md"});
    if (q.next())
        return q.value(0).toString();
    auto alias = query(m_db, "SELECT path FROM note_aliases WHERE alias=? ORDER BY path LIMIT 1", {key});
    return alias.next() ? alias.value(0).toString() : QString();
}

// One transaction also covers both sides of a rename. Disk sync calls never rewrite Markdown.
bool SqliteNoteRepository::updateIndex(const QString& oldPath, const NoteDocument* doc,
                                       const ParsedNote* parsed, QString* error)
{
    const auto path = doc ? doc->meta.relPath : oldPath;
    if (checkedPath(m_vaultRootPath, path).isEmpty()
        || (!oldPath.isEmpty() && checkedPath(m_vaultRootPath, oldPath).isEmpty()))
        return fail(error, "Invalid note path or closed vault");
    return transaction(m_db, error, [&](auto exec) {
        QStringList affected;
        QStringList paths{path};
        if (!oldPath.isEmpty() && oldPath != path)
            paths << oldPath;
        for (const auto& p : paths) {
            affected << QFileInfo(p).completeBaseName() << aliasesFor(m_db, p);
            if (!exec("DELETE FROM notes_fts WHERE rowid=(SELECT rowid FROM notes WHERE path=?)", {p})
                || !exec("DELETE FROM note_aliases WHERE path=?", {p})
                || !exec("DELETE FROM note_headings WHERE path=?", {p})
                || !exec("DELETE FROM note_properties WHERE path=?", {p})
                || !exec("DELETE FROM tags WHERE path=?", {p})
                || !exec("DELETE FROM links WHERE source=?", {p})
                || !exec("DELETE FROM notes WHERE path=?", {p}))
                return false;
        }
        if (doc) {
            const auto title = QFileInfo(path).completeBaseName();
            if (!exec("INSERT INTO notes(path,title,mtime,summary) VALUES(?,?,?,?)",
                      {path, title, doc->meta.mtimeMs, parsed->summary})
                || !exec("INSERT INTO notes_fts(rowid,title,body) "
                         "SELECT rowid,title,? FROM notes WHERE path=?", {doc->content, path}))
                return false;
            for (const auto& name : parsed->aliases) {
                const auto alias = name.trimmed();
                if (alias.isEmpty())
                    continue;
                affected << alias;
                if (!exec("INSERT OR IGNORE INTO note_aliases VALUES(?,?)", {path, alias}))
                    return false;
            }
            for (const auto& heading : parsed->headings)
                if (!exec("INSERT INTO note_headings VALUES(?,?,?)", {path, heading.first, heading.second}))
                    return false;
            for (const auto& tag : parsed->tags)
                if (!tag.isEmpty() && !exec("INSERT OR IGNORE INTO tags VALUES(?,?)", {path, tag}))
                    return false;
            for (auto it = parsed->frontmatter.cbegin(); it != parsed->frontmatter.cend(); ++it) {
                const auto propKey = it.key().trimmed();
                if (!propKey.isEmpty()
                    && !exec("INSERT INTO note_properties VALUES(?,?,?)", {path, propKey, it.value()}))
                    return false;
            }
            for (const auto& link : parsed->outgoingLinks) {
                const auto target = link.targetTitle;
                const auto resolved = resolveLinkTarget(target, path);
                if (!exec("INSERT INTO links VALUES(?,?,?,?,?,?,?,?)",
                          {path, target, resolved.isEmpty() ? QVariant() : QVariant(resolved), link.alias,
                           linkKey(target).section('/', -1), link.anchor, link.lineNumber, link.contextSnippet}))
                    return false;
            }
        }
        // A new/deleted sibling can change resolution even for previously resolved links.
        if (m_inBulkIndex) {
            for (const auto& title : affected)
                m_bulkAffectedTitles.insert(title);
            return true;
        }
        affected.removeDuplicates();
        for (const auto& title : affected) {
            auto q = query(m_db, "SELECT rowid,source,target FROM links WHERE key_title=?", {title});
            if (!q.isActive())
                return fail(error, q.lastError().text());
            while (q.next()) {
                const auto resolved = resolveLinkTarget(q.value(2).toString(), q.value(1).toString());
                if (!exec("UPDATE links SET target_path=? WHERE rowid=?", {resolved.isEmpty() ? QVariant() : QVariant(resolved), q.value(0)}))
                    return false;
            }
        }
        return true;
    });
}

bool SqliteNoteRepository::beginBulkIndex(QString* error)
{
    if (!isOpen())
        return fail(error, "Vault is not open");
    if (m_inBulkIndex)
        return true;
    QSqlQuery q(m_db);
    if (!q.exec("BEGIN IMMEDIATE"))
        return fail(error, q.lastError().text());
    m_inBulkIndex = true;
    m_bulkAffectedTitles.clear();
    return true;
}

bool SqliteNoteRepository::endBulkIndex(QString* error)
{
    if (!m_inBulkIndex)
        return true;
    auto finishRollback = [&]() {
        QSqlQuery rb(m_db);
        rb.exec("ROLLBACK");
        m_inBulkIndex = false;
        m_bulkAffectedTitles.clear();
    };
    QSqlQuery q(m_db);
    if (!q.exec("SELECT rowid,source,target,key_title,target_path FROM links")) {
        fail(error, q.lastError().text());
        finishRollback();
        return false;
    }
    struct PendingUpdate {
        QVariant rowid;
        QVariant resolved;
    };
    QVector<PendingUpdate> updates;
    while (q.next()) {
        const auto keyTitle = q.value(3).toString();
        if (!q.isNull(4) && !m_bulkAffectedTitles.contains(keyTitle))
            continue;
        const auto resolved = resolveLinkTarget(q.value(2).toString(), q.value(1).toString());
        const QVariant nextVal = resolved.isEmpty() ? QVariant() : QVariant(resolved);
        if (nextVal != q.value(4))
            updates.push_back({q.value(0), nextVal});
    }
    q.finish();
    if (!updates.isEmpty()) {
        QSqlQuery upd(m_db);
        if (!upd.prepare("UPDATE links SET target_path=? WHERE rowid=?")) {
            fail(error, upd.lastError().text());
            finishRollback();
            return false;
        }
        for (const auto& item : updates) {
            upd.addBindValue(item.resolved);
            upd.addBindValue(item.rowid);
            if (!upd.exec()) {
                fail(error, upd.lastError().text());
                finishRollback();
                return false;
            }
        }
    }
    QSqlQuery commitQ(m_db);
    if (!commitQ.exec("COMMIT")) {
        fail(error, commitQ.lastError().text());
        finishRollback();
        return false;
    }
    m_inBulkIndex = false;
    m_bulkAffectedTitles.clear();
    return true;
}

void SqliteNoteRepository::rollbackBulkIndex()
{
    if (!m_inBulkIndex)
        return;
    QSqlQuery rb(m_db);
    rb.exec("ROLLBACK");
    m_inBulkIndex = false;
    m_bulkAffectedTitles.clear();
}

bool SqliteNoteRepository::upsertNoteIndex(const NoteDocument& doc, const ParsedNote& parsed,
                                           QString* error)
{
    return updateIndex({}, &doc, &parsed, error);
}

bool SqliteNoteRepository::removeNoteIndex(const QString& path, QString* error)
{
    return updateIndex(path, nullptr, nullptr, error);
}

QVector<NoteMeta> SqliteNoteRepository::listAllNotes() const
{
    return isOpen() ? metadata(m_db) : QVector<NoteMeta>{};
}

QHash<QString, int> SqliteNoteRepository::folderNoteCounts() const
{
    QHash<QString, int> counts;
    if (isOpen()) {
        auto q = query(m_db, "SELECT path FROM notes");
        while (q.next()) {
            auto dir = folder(q.value(0).toString());
            while (!dir.isEmpty()) {
                ++counts[dir];
                dir = folder(dir);
            }
            ++counts[QStringLiteral("")];
        }
    }
    return counts;
}

qint64 SqliteNoteRepository::getDiskMtimeMs(const QString& path) const
{
    const auto full = checkedPath(m_vaultRootPath, path);
    if (full.isEmpty())
        return 0;
    const QFileInfo file(full);
    return file.isFile() ? file.lastModified().toMSecsSinceEpoch() : 0;
}

std::optional<NoteDocument> SqliteNoteRepository::readNote(const QString& path, QString* error) const
{
    QFile file(checkedPath(m_vaultRootPath, path));
    if (file.fileName().isEmpty() || !file.open(QIODevice::ReadOnly)) {
        fail(error, "Cannot read note: " + path);
        return std::nullopt;
    }
    auto meta = metadata(m_db, "WHERE path=?", {path}).value(0);
    meta.relPath = path;
    meta.title = QFileInfo(path).completeBaseName();
    meta.folderPath = folder(path);
    meta.mtimeMs = getDiskMtimeMs(path);
    const auto bytes = file.readAll();
    if (file.error() != QFileDevice::NoError) {
        fail(error, file.errorString());
        return std::nullopt;
    }
    return NoteDocument{meta, QString::fromUtf8(bytes)};
}

bool SqliteNoteRepository::saveNote(const QString& path, const QString& content,
                                    const ParsedNote& parsed, QString* error)
{
    const auto full = checkedPath(m_vaultRootPath, path);
    if (full.isEmpty() || !QDir().mkpath(QFileInfo(full).absolutePath()))
        return fail(error, "Invalid or inaccessible note path");
    QSaveFile file(full);
    const auto bytes = content.toUtf8();
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        return fail(error, file.errorString());

    // Disk is authoritative. A failed index commit is recoverable by the next scan.
    NoteDocument doc;
    doc.meta.relPath = path;
    doc.meta.mtimeMs = getDiskMtimeMs(path);
    doc.content = content;
    return upsertNoteIndex(doc, parsed, error);
}

bool SqliteNoteRepository::createNote(const QString& path, const QString& content,
                                      const ParsedNote& parsed, QString* error)
{
    const auto full = checkedPath(m_vaultRootPath, path);
    if (full.isEmpty() || !QDir().mkpath(QFileInfo(full).absolutePath()))
        return fail(error, "Invalid or inaccessible note path");
    QFile file(full);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return fail(error, file.errorString());
    const auto bytes = content.toUtf8();
    if (file.write(bytes) != bytes.size() || !file.flush()) {
        fail(error, file.errorString());
        file.remove();
        return false;
    }
    file.close();
    NoteDocument doc;
    doc.meta.relPath = path;
    doc.meta.mtimeMs = getDiskMtimeMs(path);
    doc.content = content;
    return upsertNoteIndex(doc, parsed, error);
}

bool SqliteNoteRepository::renameNote(const QString& oldPath, const QString& path,
                                      const ParsedNote& parsed, QString* error)
{
    const auto src = checkedPath(m_vaultRootPath, oldPath);
    const auto dst = checkedPath(m_vaultRootPath, path);
    if (src.isEmpty() || !QFileInfo(src).isFile() || dst.isEmpty() || QFileInfo::exists(dst))
        return fail(error, "Cannot rename note to " + path);

    // Capture the old resolution before moving. Identical titles in other folders are unrelated.
    QHash<QString, QHash<QString, QString>> replacements;
    QHash<QString, QVector<NoteLink>> outgoing;
    const auto title = QFileInfo(path).completeBaseName();
    const auto explicitTarget = path.chopped(3);
    for (const auto& link : getBacklinks(oldPath)) {
        const auto source = link.sourcePath;
        if (source == oldPath || parsed.aliases.contains(link.targetTitle))
            continue;
        const auto conflict = resolveLinkTarget(title, source);
        const bool ambiguous = !conflict.isEmpty() && conflict != oldPath
            && folder(path) != folder(source);
        if (ambiguous && folder(path).isEmpty() && folder(conflict) == folder(source))
            return fail(error, "A local note shadows the new root title in " + source);
        const bool moved = QFileInfo(oldPath).completeBaseName() == title;
        const auto target = ambiguous || (moved && link.targetTitle.contains('/'))
            ? explicitTarget : title;
        replacements[source].insert(link.targetTitle, target);
        if (!outgoing.contains(source))
            outgoing.insert(source, getOutgoingLinks(source));
    }

    RewriteBatch batch(*this, m_db);
    bool movedFile = false;
    const bool ok = transaction(m_db, error, [&](auto) {
        if (!QDir().mkpath(QFileInfo(dst).absolutePath()) || !QFile::rename(src, dst))
            return fail(error, "Cannot rename note to " + path);
        movedFile = true;
        const auto renamed = readNote(path, error);
        if (!renamed || !updateIndex(oldPath, &*renamed, &parsed, error))
            return false;
        for (auto it = replacements.cbegin(); it != replacements.cend(); ++it) {
            const auto doc = batch.read(it.key(), error);
            if (!doc)
                return false;
            const auto content = rewrite::links(doc->content, it.value());
            if (content == doc->content)
                continue;
            ParsedNote source;
            source.tags = doc->meta.tags;
            source.outgoingLinks = outgoing.value(it.key());
            for (auto& link : source.outgoingLinks) {
                if (link.targetPath == oldPath)
                    link.targetTitle = it.value().value(link.targetTitle, link.targetTitle);
            }
            if (!batch.apply(*doc, content, source, error))
                return false;
        }
        return true;
    });
    if (!ok) {
        batch.restore(error);
        if (movedFile && !QFile::rename(dst, src))
            return fail(error, "Could not restore renamed file: " + path);
    }
    return ok;
}

bool SqliteNoteRepository::deleteNote(const QString& path, QString* error)
{
    const auto full = checkedPath(m_vaultRootPath, path);
    if (full.isEmpty() || (!QFile::moveToTrash(full) && !QFile::remove(full)))
        return fail(error, "Cannot delete note: " + path);
    return removeNoteIndex(path, error);
}

QVector<NoteLink> SqliteNoteRepository::getOutgoingLinks(const QString& path) const
{
    return isOpen() ? linksFor(m_db, "WHERE source=?", {path}) : QVector<NoteLink>{};
}

QVector<NoteLink> SqliteNoteRepository::getBacklinks(const QString& path) const
{
    return isOpen() ? linksFor(m_db, "WHERE target_path=?", {path}) : QVector<NoteLink>{};
}

QVector<NoteLink> SqliteNoteRepository::getAllLinks() const
{
    return isOpen() ? linksFor(m_db) : QVector<NoteLink>{};
}

QVector<TagStat> SqliteNoteRepository::listTagStats() const
{
    QVector<TagStat> stats;
    if (isOpen()) {
        auto q = query(m_db, "SELECT tag,COUNT(*) FROM tags GROUP BY tag ORDER BY tag");
        while (q.next())
            stats.append(TagStat{q.value(0).toString(), q.value(1).toInt()});
    }
    return stats;
}

QVector<NoteMeta> SqliteNoteRepository::getNotesByTag(const QString& tag) const
{
    return isOpen() ? metadata(m_db, "WHERE path IN (SELECT path FROM tags WHERE tag=?)", {tag})
                    : QVector<NoteMeta>{};
}

int SqliteNoteRepository::renameTagAcrossVault(const QString& oldTag, const QString& newTag,
                                               QString* error)
{
    auto normalize = [](QString name) {
        name = name.trimmed();
        return name.startsWith('#') ? name.mid(1) : name;
    };
    const auto from = normalize(oldTag);
    const auto to = normalize(newTag);
    static const QRegularExpression valid(R"(\A[\p{L}\p{N}_/-]+\z)");
    if (!isOpen() || !valid.match(from).hasMatch() || !valid.match(to).hasMatch()) {
        fail(error, "Invalid tag or closed vault");
        return 0;
    }
    if (from == to)
        return 0;
    RewriteBatch batch(*this, m_db);
    int changed = 0;
    const bool ok = transaction(m_db, error, [&](auto) {
        for (const auto& meta : getNotesByTag(from)) {
            const auto doc = batch.read(meta.relPath, error);
            if (!doc)
                return false;
            const auto content = rewrite::tags(doc->content, from, to);
            if (content == doc->content)
                continue;
            ParsedNote parsed;
            parsed.tags = meta.tags;
            parsed.tags.replace(meta.tags.indexOf(from), to);
            parsed.tags.removeDuplicates();
            parsed.outgoingLinks = getOutgoingLinks(meta.relPath);
            if (!batch.apply(*doc, content, parsed, error))
                return false;
            ++changed;
        }
        return true;
    });
    if (!ok) {
        batch.restore(error);
        return 0;
    }
    return changed;
}

QString normalizeRelFolder(QString raw)
{
    raw = raw.trimmed();
    raw.replace('\\', '/');
    while (raw.startsWith("./"))
        raw.remove(0, 2);
    while (raw.startsWith('/'))
        raw.remove(0, 1);
    while (raw.endsWith('/'))
        raw.chop(1);
    return raw;
}

void obsidianTemplateConfig(const QString& root, QStringList* foldersOut, QString* dailyTemplateOut)
{
    QStringList folders;
    QString dailyTpl;
    if (!root.isEmpty()) {
        const QDir obs(QDir(root).filePath(QStringLiteral(".obsidian")));
        if (obs.exists()) {
            QFile tplFile(obs.filePath(QStringLiteral("templates.json")));
            if (tplFile.open(QIODevice::ReadOnly)) {
                const QJsonDocument doc = QJsonDocument::fromJson(tplFile.readAll());
                if (doc.isObject()) {
                    const QString f = normalizeRelFolder(doc.object().value(QStringLiteral("folder")).toString());
                    if (!f.isEmpty())
                        folders << f;
                }
            }
            QFile dailyFile(obs.filePath(QStringLiteral("daily-notes.json")));
            if (dailyFile.open(QIODevice::ReadOnly)) {
                const QJsonDocument doc = QJsonDocument::fromJson(dailyFile.readAll());
                if (doc.isObject()) {
                    QString tpl = normalizeRelFolder(doc.object().value(QStringLiteral("template")).toString());
                    if (!tpl.isEmpty()) {
                        if (!tpl.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive))
                            tpl += QStringLiteral(".md");
                        dailyTpl = tpl;
                        const int slash = tpl.lastIndexOf('/');
                        if (slash > 0)
                            folders << tpl.left(slash);
                    }
                }
            }
            QFile templaterFile(obs.filePath(QStringLiteral("plugins/templater-obsidian/data.json")));
            if (templaterFile.open(QIODevice::ReadOnly)) {
                const QJsonDocument doc = QJsonDocument::fromJson(templaterFile.readAll());
                if (doc.isObject()) {
                    const QString tpFolder = normalizeRelFolder(
                        doc.object().value(QStringLiteral("templates_folder")).toString());
                    if (!tpFolder.isEmpty())
                        folders << tpFolder;
                }
            }
        }
    }
    folders.removeDuplicates();
    if (foldersOut)
        *foldersOut = folders;
    if (dailyTemplateOut)
        *dailyTemplateOut = dailyTpl;
}

QStringList SqliteNoteRepository::listTemplates() const
{
    QStringList result;
    if (!isOpen())
        return result;
    const QFileInfo templates(QDir(m_vaultRootPath).filePath("_templates"));
    if (templates.isDir() && !templates.isSymLink() && !templates.isJunction()) {
        QDir dir(templates.absoluteFilePath());
        for (const auto& name : dir.entryList({"*.md"}, QDir::Files | QDir::NoSymLinks, QDir::Name))
            result << "_templates/" + name;
    }

    QStringList obsFolders;
    obsidianTemplateConfig(m_vaultRootPath, &obsFolders, nullptr);
    for (const QString& relDir : obsFolders) {
        if (isIgnoredDirName(relDir.section('/', 0, 0), true))
            continue;
        const QFileInfo fi(QDir(m_vaultRootPath).filePath(relDir));
        if (!fi.isDir() || fi.isSymLink() || fi.isJunction())
            continue;
        QDir dir(fi.absoluteFilePath());
        for (const auto& name : dir.entryList({"*.md"}, QDir::Files | QDir::NoSymLinks, QDir::Name)) {
            const QString candidate = relDir + QLatin1Char('/') + name;
            if (!result.contains(candidate))
                result << candidate;
        }
    }
    return result;
}

std::optional<QString> SqliteNoteRepository::readTemplate(const QString& path) const
{
    QString diskPath = checkedPath(m_vaultRootPath, path, true);
    if (diskPath.isEmpty() && isOpen()) {
        QString norm = normalizeRelFolder(path);
        if (!norm.isEmpty() && !norm.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive))
            norm += QStringLiteral(".md");
        QStringList obsFolders;
        QString dailyTpl;
        obsidianTemplateConfig(m_vaultRootPath, &obsFolders, &dailyTpl);
        bool allowed = (!dailyTpl.isEmpty() && norm.compare(dailyTpl, Qt::CaseInsensitive) == 0);
        if (!allowed) {
            for (const QString& folderPrefix : obsFolders) {
                if (norm.startsWith(folderPrefix + QLatin1Char('/'), Qt::CaseInsensitive)) {
                    allowed = true;
                    break;
                }
            }
        }
        if (allowed)
            diskPath = checkedPath(m_vaultRootPath, norm, false);
    }
    QFile file(diskPath);
    if (file.fileName().isEmpty() || !file.open(QIODevice::ReadOnly))
        return std::nullopt;
    return QString::fromUtf8(file.readAll());
}

QVector<QPair<int, QString>> SqliteNoteRepository::getNoteHeadings(const QString& path) const
{
    QVector<QPair<int, QString>> result;
    if (isOpen()) {
        auto q = query(m_db, "SELECT line_no,heading FROM note_headings WHERE path=? ORDER BY line_no", {path});
        while (q.next())
            result.append(qMakePair(q.value(0).toInt(), q.value(1).toString()));
    }
    return result;
}

QMap<QString, QString> SqliteNoteRepository::getNoteProperties(const QString& relPath) const
{
    QMap<QString, QString> result;
    if (isOpen()) {
        auto q = query(m_db, "SELECT key,value FROM note_properties WHERE path=?", {relPath});
        while (q.next())
            result.insert(q.value(0).toString(), q.value(1).toString());
    }
    return result;
}

QHash<QString, QMap<QString, QString>> SqliteNoteRepository::listAllNoteProperties() const
{
    QHash<QString, QMap<QString, QString>> result;
    if (isOpen()) {
        auto q = query(m_db, "SELECT path,key,value FROM note_properties");
        while (q.next())
            result[q.value(0).toString()].insert(q.value(1).toString(), q.value(2).toString());
    }
    return result;
}

QVector<QPair<QString, int>> SqliteNoteRepository::listPropertyKeyStats() const
{
    QVector<QPair<QString, int>> result;
    if (isOpen()) {
        auto q = query(m_db,
                       "SELECT key, COUNT(DISTINCT path) AS cnt "
                       "FROM note_properties "
                       "GROUP BY key "
                       "ORDER BY cnt DESC, key ASC");
        while (q.next()) {
            result.append(qMakePair(q.value(0).toString(), q.value(1).toInt()));
        }
    }
    return result;
}

QStringList SqliteNoteRepository::listPropertyValues(const QString& key, int limit) const
{
    QStringList result;
    const QString cleanKey = key.trimmed();
    if (!isOpen() || cleanKey.isEmpty() || limit <= 0) {
        return result;
    }
    auto q = query(m_db,
                   "SELECT DISTINCT value FROM note_properties "
                   "WHERE key=? COLLATE NOCASE AND trim(value)<>'' "
                   "ORDER BY value ASC LIMIT ?",
                   {cleanKey, limit});
    while (q.next()) {
        result.append(q.value(0).toString());
    }
    return result;
}

bool SqliteNoteRepository::createFolder(const QString& relFolder, QString* error)
{
    if (!isOpen())
        return fail(error, "Vault is not open");
    const QString norm = normalizeRelFolder(relFolder);
    const QString absDir = checkedFolderPath(m_vaultRootPath, norm);
    if (absDir.isEmpty())
        return fail(error, "Invalid folder path: " + relFolder);
    if (!QDir().mkpath(absDir))
        return fail(error, "Cannot create folder: " + norm);
    return true;
}

bool SqliteNoteRepository::renameFolder(const QString& oldFolder,
                                        const QString& newFolder,
                                        QString* error)
{
    if (!isOpen())
        return fail(error, "Vault is not open");
    const QString normOld = normalizeRelFolder(oldFolder);
    const QString normNew = normalizeRelFolder(newFolder);
    if (normOld.isEmpty() || normNew.isEmpty() || normOld == normNew)
        return fail(error, "Invalid folder rename target");
    if (normNew.startsWith(normOld + QLatin1Char('/')))
        return fail(error, "Cannot move a folder inside itself");

    const QString oldAbs = checkedFolderPath(m_vaultRootPath, normOld);
    const QString newAbs = checkedFolderPath(m_vaultRootPath, normNew);
    if (oldAbs.isEmpty() || newAbs.isEmpty() || !QFileInfo(oldAbs).isDir() || QFileInfo::exists(newAbs))
        return fail(error, "Cannot rename folder to " + normNew);

    QString escapedPrefix = normOld;
    escapedPrefix.replace('!', "!!").replace('%', "!%").replace('_', "!_");
    QStringList childNotes;
    auto q = query(m_db, "SELECT path FROM notes WHERE path LIKE ? ESCAPE '!' ORDER BY path",
                   {escapedPrefix + QStringLiteral("/%")});
    while (q.next()) {
        childNotes << q.value(0).toString();
    }

    if (!QDir().mkpath(newAbs))
        return fail(error, "Cannot create destination folder: " + normNew);

    for (const QString& oldNotePath : childNotes) {
        const QString newNotePath = normNew + oldNotePath.mid(normOld.size());
        const auto doc = readNote(oldNotePath, error);
        if (!doc.has_value())
            return false;
        ParsedNote parsed;
        parsed.relPath = newNotePath;
        parsed.title = QFileInfo(newNotePath).completeBaseName();
        parsed.summary = doc->meta.summary;
        parsed.tags = doc->meta.tags;
        parsed.aliases = doc->meta.aliases;
        parsed.outgoingLinks = getOutgoingLinks(oldNotePath);
        parsed.headings = getNoteHeadings(oldNotePath);
        if (!renameNote(oldNotePath, newNotePath, parsed, error))
            return false;
    }

    // Move remaining non-markdown attachments and subdirectories
    const QDir oldDir(oldAbs);
    const QDir newDir(newAbs);
    QStringList subdirs;
    QDirIterator dirIt(oldAbs, QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (dirIt.hasNext()) {
        subdirs << oldDir.relativeFilePath(dirIt.next());
    }
    for (const QString& sub : subdirs) {
        QDir().mkpath(newDir.filePath(sub));
    }
    QDirIterator fileIt(oldAbs, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (fileIt.hasNext()) {
        const QString srcFile = fileIt.next();
        const QString rel = oldDir.relativeFilePath(srcFile);
        const QString dstFile = newDir.filePath(rel);
        QDir().mkpath(QFileInfo(dstFile).absolutePath());
        QFile::rename(srcFile, dstFile);
    }
    QDir(oldAbs).removeRecursively();
    return true;
}

bool SqliteNoteRepository::deleteFolder(const QString& relFolder, QString* error)
{
    if (!isOpen())
        return fail(error, "Vault is not open");
    const QString norm = normalizeRelFolder(relFolder);
    const QString absDir = checkedFolderPath(m_vaultRootPath, norm);
    if (absDir.isEmpty() || !QFileInfo(absDir).isDir())
        return fail(error, "Folder does not exist: " + relFolder);

    QString escapedPrefix = norm;
    escapedPrefix.replace('!', "!!").replace('%', "!%").replace('_', "!_");
    QStringList childNotes;
    auto q = query(m_db, "SELECT path FROM notes WHERE path LIKE ? ESCAPE '!'",
                   {escapedPrefix + QStringLiteral("/%")});
    while (q.next()) {
        childNotes << q.value(0).toString();
    }

    if (!QFile::moveToTrash(absDir) && !QDir(absDir).removeRecursively())
        return fail(error, "Cannot delete folder: " + norm);

    for (const QString& notePath : childNotes) {
        if (!removeNoteIndex(notePath, error))
            return false;
    }
    return true;
}

QStringList SqliteNoteRepository::listAttachments() const
{
    QStringList result;
    if (!isOpen())
        return result;
    QStringList dirs{QString()};
    while (!dirs.isEmpty()) {
        const QString prefix = dirs.takeLast();
        QDir dir(QDir(m_vaultRootPath).filePath(prefix));
        for (const auto& info : dir.entryInfoList(QDir::AllEntries | QDir::Hidden
                                                 | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
            const auto name = info.fileName();
            if (info.isJunction() || isIgnoredDirName(name, false))
                continue;
            const QString rel = prefix + name;
            if (info.isDir()) {
                dirs << rel + QLatin1Char('/');
            } else if (!name.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive)) {
                result << rel;
            }
        }
    }
    std::sort(result.begin(), result.end(), [](const QString& a, const QString& b) {
        return QString::localeAwareCompare(a, b) < 0;
    });
    return result;
}

} // namespace miniobsidian
