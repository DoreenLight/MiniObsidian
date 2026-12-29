#include "app/StubAiBackend.h"

namespace miniobsidian {

StubAiBackend::StubAiBackend(QObject* parent)
    : IAiBackend(parent)
{
}

AiBackendType StubAiBackend::backendType() const
{
    return AiBackendType::HttpApi;
}

void StubAiBackend::sendRequest(const AiRequest& request, const AiConfig& config)
{
    Q_UNUSED(config);
    emit statusChanged(QStringLiteral("就绪"));
    emit finished(QStringLiteral("[M0 占位] 已收到请求: ") + request.userPrompt);
}

void StubAiBackend::cancel()
{
}

} // namespace miniobsidian
