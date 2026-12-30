#include "app/AppController.h"
#include "core/DefaultKnowledgeEngine.h"
#include "data/SqliteNoteRepository.h"
#include "ui/MainWindow.h"
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
#include "ui/WebNoteEditor.h"
#endif

#include <QApplication>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIcon>
#include <QMutex>
#include <QMutexLocker>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdio>
#include <cstring>
#include <memory>

namespace {

QMutex g_logMutex;
std::unique_ptr<QFile> g_logFile;

const char* msgLevelLabel(QtMsgType type)
{
    switch (type) {
    case QtDebugMsg:
        return "DEBUG";
    case QtInfoMsg:
        return "INFO";
    case QtWarningMsg:
        return "WARN";
    case QtCriticalMsg:
        return "CRIT";
    case QtFatalMsg:
        return "FATAL";
    }
    return "INFO";
}

void fileLogHandler(QtMsgType type, const QMessageLogContext& context, const QString& msg)
{
    Q_UNUSED(context);
    const QString line = QStringLiteral("[%1] [%2] %3\n")
                             .arg(QDateTime::currentDateTime().toString(
                                      QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")),
                                  QLatin1String(msgLevelLabel(type)),
                                  msg);
    const QByteArray utf8 = line.toUtf8();

    {
        QMutexLocker lock(&g_logMutex);
        if (g_logFile && g_logFile->isOpen()) {
            g_logFile->write(utf8);
            g_logFile->flush();
        }
    }

    if (stderr) {
        std::fwrite(utf8.constData(), 1, static_cast<size_t>(utf8.size()), stderr);
        std::fflush(stderr);
    }
}

bool tryOpenLogInDir(const QString& dirPath, QString* outPath)
{
    QDir dir(dirPath);
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        return false;
    }

    const QString logPath = dir.filePath(QStringLiteral("miniobsidian.log"));
    const QFileInfo info(logPath);
    constexpr qint64 kMaxLogBytes = 2 * 1024 * 1024;
    if (info.exists() && info.size() > kMaxLogBytes) {
        const QString backupPath = dir.filePath(QStringLiteral("miniobsidian.log.1"));
        QFile::remove(backupPath);
        QFile::rename(logPath, backupPath);
    }

    auto file = std::make_unique<QFile>(logPath);
    if (!file->open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        return false;
    }

    QMutexLocker lock(&g_logMutex);
    g_logFile = std::move(file);
    if (outPath) {
        *outPath = QFileInfo(logPath).absoluteFilePath();
    }
    return true;
}

QString installFileLogger()
{
    QString resolvedPath;
    const QString appLogDir =
        QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("logs"));
    if (!tryOpenLogInDir(appLogDir, &resolvedPath)) {
        const QString localData =
            QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        if (!localData.isEmpty()) {
            const QString fallbackDir = QDir(localData).filePath(QStringLiteral("logs"));
            tryOpenLogInDir(fallbackDir, &resolvedPath);
        }
    }

    qInstallMessageHandler(fileLogHandler);
    return resolvedPath;
}

void shutdownFileLogger()
{
    qInstallMessageHandler(nullptr);
    QMutexLocker lock(&g_logMutex);
    if (g_logFile) {
        if (g_logFile->isOpen()) {
            g_logFile->flush();
            g_logFile->close();
        }
        g_logFile.reset();
    }
}

int runSqliteSelfCheck()
{
    const QStringList drivers = QSqlDatabase::drivers();
    const bool hasSqlite = drivers.contains(QStringLiteral("QSQLITE"))
        && QSqlDatabase::isDriverAvailable(QStringLiteral("QSQLITE"));
    qInfo().noquote() << QStringLiteral("[SELF-CHECK] 1/4 drivers: [%1] -> %2")
                             .arg(drivers.join(QStringLiteral(", ")),
                                  hasSqlite ? QStringLiteral("PASS") : QStringLiteral("FAIL"));
    if (!hasSqlite) {
        qCritical().noquote() << QStringLiteral("[SELF-CHECK] RESULT: FAIL");
        return 1;
    }

    QTemporaryDir tmpDir;
    if (!tmpDir.isValid()) {
        qCritical().noquote()
            << QStringLiteral("[SELF-CHECK] 2/4 temp directory creation -> FAIL");
        qCritical().noquote() << QStringLiteral("[SELF-CHECK] RESULT: FAIL");
        return 1;
    }

    const QString dbPath = tmpDir.filePath(QStringLiteral("selfcheck.db"));
    const QString connName = QStringLiteral("miniobsidian_selfcheck_conn");
    bool ok = false;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connName);
        db.setDatabaseName(dbPath);
        if (!db.open() || !QFileInfo::exists(dbPath)) {
            qCritical().noquote()
                << QStringLiteral("[SELF-CHECK] 2/4 disk DB open (%1) -> FAIL: %2")
                       .arg(dbPath, db.lastError().text());
        } else {
            QSqlQuery query(db);
            const bool created = query.exec(QStringLiteral(
                "CREATE TABLE selfcheck(id INTEGER PRIMARY KEY AUTOINCREMENT, label TEXT NOT NULL)"));
            const bool inserted = created
                && query.exec(QStringLiteral(
                    "INSERT INTO selfcheck(label) VALUES ('sqlite-selfcheck-ok')"));
            qInfo().noquote()
                << QStringLiteral("[SELF-CHECK] 2/4 disk DB & CREATE/INSERT (%1) -> %2")
                       .arg(dbPath, inserted ? QStringLiteral("PASS") : QStringLiteral("FAIL"));
            if (!inserted) {
                qCritical().noquote() << QStringLiteral("[SELF-CHECK] SQL error: %1")
                                             .arg(query.lastError().text());
            } else {
                const bool selected =
                    query.exec(QStringLiteral("SELECT id, label FROM selfcheck"))
                    && query.next()
                    && query.value(0).toInt() == 1
                    && query.value(1).toString() == QStringLiteral("sqlite-selfcheck-ok");
                qInfo().noquote()
                    << QStringLiteral("[SELF-CHECK] 3/4 SELECT readback (1, sqlite-selfcheck-ok) -> %1")
                           .arg(selected ? QStringLiteral("PASS") : QStringLiteral("FAIL"));
                if (!selected) {
                    qCritical().noquote() << QStringLiteral("[SELF-CHECK] Readback error: %1")
                                                 .arg(query.lastError().text());
                } else {
                    const bool ftsCreated = query.exec(QStringLiteral(
                        "CREATE VIRTUAL TABLE selfcheck_fts USING fts5(title, body, tokenize='trigram')"));
                    bool ftsInserted = false;
                    if (ftsCreated
                        && query.prepare(QStringLiteral(
                            "INSERT INTO selfcheck_fts(title, body) VALUES (:title, :body)"))) {
                        query.bindValue(QStringLiteral(":title"), QStringLiteral("知识图谱算法设计"));
                        query.bindValue(QStringLiteral(":body"),
                                        QStringLiteral("通过力导向布局和双链构建本地单机知识网络。"));
                        ftsInserted = query.exec();
                    }
                    const bool ftsQueried = ftsInserted
                        && query.exec(QStringLiteral(
                            "SELECT title FROM selfcheck_fts WHERE selfcheck_fts MATCH '图谱算'"))
                        && query.next()
                        && query.value(0).toString() == QStringLiteral("知识图谱算法设计");
                    qInfo().noquote()
                        << QStringLiteral("[SELF-CHECK] 4/4 FTS5 trigram Chinese search -> %1")
                               .arg(ftsQueried ? QStringLiteral("PASS") : QStringLiteral("FAIL"));
                    if (!ftsQueried) {
                        qCritical().noquote() << QStringLiteral("[SELF-CHECK] FTS5 error: %1")
                                                     .arg(query.lastError().text());
                    }
                    ok = ftsQueried;
                }
            }
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(connName);

    qInfo().noquote() << QStringLiteral("[SELF-CHECK] RESULT: %1")
                             .arg(ok ? QStringLiteral("PASS") : QStringLiteral("FAIL"));
    return ok ? 0 : 1;
}

} // namespace

int main(int argc, char* argv[])
{
    bool selfCheckMode = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--self-check") == 0) {
            selfCheckMode = true;
            break;
        }
    }

    if (selfCheckMode) {
        QCoreApplication app(argc, argv);
        app.setApplicationName(QStringLiteral("MiniObsidian"));
        app.setOrganizationName(QStringLiteral("MiniObsidianTeam"));
#ifdef MINIOBSIDIAN_VERSION
        app.setApplicationVersion(QStringLiteral(MINIOBSIDIAN_VERSION));
#else
        app.setApplicationVersion(QStringLiteral("3.3.0"));
#endif
        const QString logFilePath = installFileLogger();
        qInfo().noquote()
            << QStringLiteral("MiniObsidian v%1 self-check | Qt=%2 | log=%3")
                   .arg(app.applicationVersion(),
                        QString::fromLatin1(qVersion()),
                        logFilePath.isEmpty() ? QStringLiteral("<none>") : logFilePath);
        const int rc = runSqliteSelfCheck();
        shutdownFileLogger();
        return rc;
    }

#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    miniobsidian::WebNoteEditor::registerUrlSchemes();
#endif
    QApplication app(argc, argv);
    miniobsidian::registerContractMetaTypes();
    app.setApplicationName(QStringLiteral("MiniObsidian"));
    app.setOrganizationName(QStringLiteral("MiniObsidianTeam"));
#ifdef MINIOBSIDIAN_VERSION
    app.setApplicationVersion(QStringLiteral(MINIOBSIDIAN_VERSION));
#else
    app.setApplicationVersion(QStringLiteral("3.3.0"));
#endif

    const QString logFilePath = installFileLogger();
    const QStringList sqlDrivers = QSqlDatabase::drivers();
    app.setProperty("miniobsidianSqlDrivers", sqlDrivers.join(QStringLiteral(", ")));
    app.setProperty("miniobsidianLogFilePath", logFilePath);

#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    const char* webEngineState = "on";
#else
    const char* webEngineState = "off";
#endif
    qInfo().noquote()
        << QStringLiteral("MiniObsidian v%1 starting | Qt=%2 | WebEngine=%3 | SQL=[%4] | log=%5")
               .arg(app.applicationVersion(),
                    QString::fromLatin1(qVersion()),
                    QLatin1String(webEngineState),
                    sqlDrivers.join(QStringLiteral(", ")),
                    logFilePath.isEmpty() ? QStringLiteral("<none>") : logFilePath);

    QIcon appIcon(QStringLiteral(":/icons/MiniObsidian.png"));
    if (appIcon.isNull()) {
        appIcon = QIcon(QStringLiteral(":/icons/MiniObsidian.ico"));
    }
    app.setWindowIcon(appIcon);

    auto repo = std::make_unique<miniobsidian::SqliteNoteRepository>();
    auto engine = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
    miniobsidian::MainWindow window;
    window.setWindowIcon(appIcon);
    miniobsidian::AppController controller(std::move(repo), std::move(engine), &window);
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &controller, [&controller, &window]() {
        controller.flushPendingSaves();
        controller.saveWorkspaceState();
        window.saveWindowLayout();
    });

    window.restoreWindowLayout();
    window.show();
    QTimer::singleShot(0, &controller, &miniobsidian::AppController::restoreLastWorkspace);
    const int rc = app.exec();
    shutdownFileLogger();
    return rc;
}