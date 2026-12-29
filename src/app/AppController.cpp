#include "app/AppController.h"
#include "app/StubAiBackend.h"
#include "ui/MainWindow.h"

namespace miniobsidian {

AppController::AppController(std::unique_ptr<INoteRepository> repo,
                             std::unique_ptr<IKnowledgeEngine> engine,
                             MainWindow* window,
                             QObject* parent)
    : QObject(parent)
    , m_repo(std::move(repo))
    , m_engine(std::move(engine))
    , m_aiBackend(std::make_unique<StubAiBackend>(this))
    , m_window(window)
{
    connect(m_window, &MainWindow::openVaultRequested,
            this, &AppController::onOpenVaultRequested);
}

void AppController::onOpenVaultRequested(const QString& vaultRootPath)
{
    QString err;
    if (m_repo && m_repo->openVault(vaultRootPath, &err)) {
        m_window->setVaultPath(vaultRootPath);
        m_window->setNoteTree(m_repo->listAllNotes(), m_repo->folderNoteCounts());
    }
}

} // namespace miniobsidian
