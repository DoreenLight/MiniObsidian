#include "app/AppController.h"
#include "core/DefaultKnowledgeEngine.h"
#include "data/SqliteNoteRepository.h"
#include "ui/MainWindow.h"

#include <QApplication>
#include <memory>

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("MiniObsidian"));
    app.setOrganizationName(QStringLiteral("MiniObsidianTeam"));

    auto repo = std::make_unique<miniobsidian::SqliteNoteRepository>();
    auto engine = std::make_unique<miniobsidian::DefaultKnowledgeEngine>();
    miniobsidian::MainWindow window;
    miniobsidian::AppController controller(std::move(repo), std::move(engine), &window);

    window.show();
    return app.exec();
}
