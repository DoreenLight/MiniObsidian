#include "contracts/IAiBackend.h"
#include "contracts/IKnowledgeEngine.h"
#include "contracts/INoteRepository.h"
#include "contracts/VaultModels.h"

namespace miniobsidian {

void registerContractMetaTypes()
{
    static const bool registered = []() {
        qRegisterMetaType<miniobsidian::AiFileAction>("miniobsidian::AiFileAction");
        qRegisterMetaType<miniobsidian::AiSessionMeta>("miniobsidian::AiSessionMeta");
        qRegisterMetaType<QVector<miniobsidian::AiSessionMeta>>("QVector<miniobsidian::AiSessionMeta>");
        qRegisterMetaType<miniobsidian::AiToolEvent>("miniobsidian::AiToolEvent");
        qRegisterMetaType<miniobsidian::BaseTableResult>("miniobsidian::BaseTableResult");
        qRegisterMetaType<miniobsidian::GraphColorGroup>("miniobsidian::GraphColorGroup");
        qRegisterMetaType<miniobsidian::GraphData>("miniobsidian::GraphData");
        qRegisterMetaType<miniobsidian::GraphFilterOptions>("miniobsidian::GraphFilterOptions");
        qRegisterMetaType<miniobsidian::HoverPreviewData>("miniobsidian::HoverPreviewData");
        qRegisterMetaType<miniobsidian::SearchHit>("miniobsidian::SearchHit");
        qRegisterMetaType<miniobsidian::SearchQuerySpec>("miniobsidian::SearchQuerySpec");
        qRegisterMetaType<miniobsidian::UnlinkedMention>("miniobsidian::UnlinkedMention");
        return true;
    }();
    Q_UNUSED(registered);
}

IAiBackend::IAiBackend(QObject* parent)
    : QObject(parent)
{
    registerContractMetaTypes();
}

} // namespace miniobsidian
