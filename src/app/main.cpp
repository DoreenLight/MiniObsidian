#include "app/AppController.h"
#include "core/DefaultKnowledgeEngine.h"
#include "data/SqliteNoteRepository.h"
#include "ui/MainWindow.h"
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
#include "ui/WebNoteEditor.h"
#endif

#include <QApplication>
#include <QIcon>
#include <QTimer>
#include <memory>

int main(int argc, char* argv[])
{
#ifdef MINIOBSIDIAN_HAS_WEBENGINE
    miniobsidian::WebNoteEditor::registerUrlSchemes();
#endif
    QApplication app(argc, argv);
    miniobsidian::registerContractMetaTypes();
    app.setApplicationName(QStringLiteral("MiniObsidian"));
    app.setOrganizationName(QStringLiteral("MiniObsidianTeam"));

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
    return app.exec();
}
