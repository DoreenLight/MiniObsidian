#pragma once

#include "contracts/IAiBackend.h"
#include "contracts/IKnowledgeEngine.h"
#include "contracts/INoteRepository.h"

#include <QObject>
#include <memory>

namespace miniobsidian {

class MainWindow;

// Owned by 肖子翎 (Integration Lead).
// Glues MainWindow <-> INoteRepository <-> IKnowledgeEngine <-> IAiBackend.
class AppController : public QObject {
    Q_OBJECT
public:
    AppController(std::unique_ptr<INoteRepository> repo,
                  std::unique_ptr<IKnowledgeEngine> engine,
                  MainWindow* window,
                  QObject* parent = nullptr);
    ~AppController() override = default;

private slots:
    void onOpenVaultRequested(const QString& vaultRootPath);

private:
    std::unique_ptr<INoteRepository> m_repo;
    std::unique_ptr<IKnowledgeEngine> m_engine;
    std::unique_ptr<IAiBackend> m_aiBackend;
    MainWindow* m_window = nullptr;
};

} // namespace miniobsidian
