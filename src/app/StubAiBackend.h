#pragma once

#include "contracts/IAiBackend.h"

namespace miniobsidian {

// M0 placeholder for IAiBackend; replaced by HttpApiBackend & LocalCliBackend in M3.
class StubAiBackend final : public IAiBackend {
    Q_OBJECT
public:
    explicit StubAiBackend(QObject* parent = nullptr);

    AiBackendType backendType() const override;
    void sendRequest(const AiRequest& request, const AiConfig& config) override;
    void cancel() override;
};

} // namespace miniobsidian
