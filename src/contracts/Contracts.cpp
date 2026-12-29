#include "contracts/IAiBackend.h"
#include "contracts/IKnowledgeEngine.h"
#include "contracts/INoteRepository.h"
#include "contracts/VaultModels.h"

namespace miniobsidian {

IAiBackend::IAiBackend(QObject* parent)
    : QObject(parent)
{
    qRegisterMetaType<miniobsidian::AiFileAction>("miniobsidian::AiFileAction");
}

} // namespace miniobsidian
