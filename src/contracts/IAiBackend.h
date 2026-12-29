#pragma once

#include "contracts/VaultModels.h"

#include <QObject>
#include <QString>

namespace miniobsidian {

// Implemented by App / Integration module (肖子翎) for HTTP API & Local CLI backends.
class IAiBackend : public QObject {
    Q_OBJECT
public:
    explicit IAiBackend(QObject* parent = nullptr);
    ~IAiBackend() override = default;

    virtual AiBackendType backendType() const = 0;
    virtual void sendRequest(const AiRequest& request, const AiConfig& config) = 0;
    virtual void cancel() = 0;

signals:
    void chunkReceived(const QString& delta);
    void statusChanged(const QString& status);
    void actionProposed(const miniobsidian::AiFileAction& action);
    void toolEventReceived(const miniobsidian::AiToolEvent& event);
    void finished(const QString& fullText);
    void errorOccurred(const QString& errorMessage);
};

} // namespace miniobsidian
