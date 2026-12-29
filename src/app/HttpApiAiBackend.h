#pragma once

#include "contracts/IAiBackend.h"
#include "contracts/IKnowledgeEngine.h"

#include <QByteArray>
#include <QNetworkAccessManager>
#include <QPointer>
#include <QUrl>

class QNetworkReply;

namespace miniobsidian {

// OpenAI-compatible HTTP SSE streaming backend for Claudian.
class HttpApiAiBackend final : public IAiBackend {
    Q_OBJECT
public:
    explicit HttpApiAiBackend(const IKnowledgeEngine* engine = nullptr,
                              QObject* parent = nullptr);
    ~HttpApiAiBackend() override;

    AiBackendType backendType() const override;
    void sendRequest(const AiRequest& request, const AiConfig& config) override;
    void cancel() override;

    void setTransferTimeoutMs(int ms);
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
    void consumeSseBuffer(bool flushRemainder);

    const IKnowledgeEngine* m_engine = nullptr;
    QNetworkAccessManager m_nam;
    QPointer<QNetworkReply> m_reply;
    QString m_sessionId;
    QByteArray m_sseBuffer;
    QString m_accumulatedText;
    int m_transferTimeoutMs = 60000;
    bool m_cancelled = false;
    bool m_seenDone = false;
};

} // namespace miniobsidian
