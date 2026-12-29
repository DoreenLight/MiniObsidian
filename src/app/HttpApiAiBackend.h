#pragma once

#include "contracts/IAiBackend.h"
#include "contracts/IKnowledgeEngine.h"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QNetworkAccessManager>
#include <QPointer>
#include <QUrl>
#include <functional>

class QNetworkReply;

namespace miniobsidian {

// OpenAI-compatible HTTP SSE streaming backend for Claudian with multi-turn tool-use loop.
class HttpApiAiBackend final : public IAiBackend {
    Q_OBJECT
public:
    using ToolExecutor = std::function<QString(const QString& toolName,
                                               const QJsonObject& args,
                                               QVector<AiFileAction>* proposedActions)>;

    explicit HttpApiAiBackend(const IKnowledgeEngine* engine = nullptr,
                              QObject* parent = nullptr);
    ~HttpApiAiBackend() override;

    AiBackendType backendType() const override;
    void sendRequest(const AiRequest& request, const AiConfig& config) override;
    void cancel() override;

    void setTransferTimeoutMs(int ms);
    void setToolExecutor(ToolExecutor executor);
    QString sessionId() const;

    static QUrl buildEndpointUrl(const QString& baseUrl);
    static QString parseSseLine(const QByteArray& rawLine, bool* isDone = nullptr);
    static QString parseSseThinkingLine(const QByteArray& rawLine);
    static QString parseNonStreamResponse(const QByteArray& body);

signals:
    void thinkingChunkReceived(const QString& delta);

private slots:
    void onReadyRead();
    void onReplyFinished();

private:
    struct PendingToolCall {
        QString id;
        QString name;
        QString argsJson;
    };

    void sendLoopRequest();
    void consumeSseBuffer(bool flushRemainder);

    const IKnowledgeEngine* m_engine = nullptr;
    ToolExecutor m_toolExecutor;
    QNetworkAccessManager m_nam;
    QPointer<QNetworkReply> m_reply;
    QString m_sessionId;
    QByteArray m_sseBuffer;
    QString m_accumulatedText;
    QString m_turnText;
    AiConfig m_activeConfig;
    QJsonArray m_loopMessages;
    QMap<int, PendingToolCall> m_pendingToolCalls;
    int m_toolLoopStep = 0;
    int m_transferTimeoutMs = 60000;
    bool m_cancelled = false;
    bool m_seenDone = false;
};

} // namespace miniobsidian
