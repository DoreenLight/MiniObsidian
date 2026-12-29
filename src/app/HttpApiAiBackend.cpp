#include "app/HttpApiAiBackend.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkProxyFactory>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUuid>

namespace miniobsidian {

HttpApiAiBackend::HttpApiAiBackend(const IKnowledgeEngine* engine, QObject* parent)
    : IAiBackend(parent)
    , m_engine(engine)
    , m_sessionId(QUuid::createUuid().toString(QUuid::WithoutBraces))
{
    QNetworkProxyFactory::setUseSystemConfiguration(true);
}

void HttpApiAiBackend::setTransferTimeoutMs(int ms)
{
    m_transferTimeoutMs = ms;
}

QString HttpApiAiBackend::sessionId() const
{
    return m_sessionId;
}

HttpApiAiBackend::~HttpApiAiBackend()
{
    cancel();
}

AiBackendType HttpApiAiBackend::backendType() const
{
    return AiBackendType::HttpApi;
}

QUrl HttpApiAiBackend::buildEndpointUrl(const QString& baseUrl)
{
    QString trimmed = baseUrl.trimmed();
    while (trimmed.endsWith(QLatin1Char('/'))) {
        trimmed.chop(1);
    }
    if (trimmed.isEmpty()) {
        return {};
    }
    if (!trimmed.endsWith(QStringLiteral("/chat/completions"), Qt::CaseInsensitive)) {
        trimmed.append(QStringLiteral("/chat/completions"));
    }
    return QUrl(trimmed);
}

QString HttpApiAiBackend::parseSseLine(const QByteArray& rawLine, bool* isDone)
{
    if (isDone) {
        *isDone = false;
    }
    const QByteArray line = rawLine.trimmed();
    if (!line.startsWith("data:")) {
        return {};
    }
    const QByteArray payload = line.mid(5).trimmed();
    if (payload.isEmpty()) {
        return {};
    }
    if (payload == "[DONE]") {
        if (isDone) {
            *isDone = true;
        }
        return {};
    }

    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(payload, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return {};
    }

    const QJsonArray choices = doc.object().value(QStringLiteral("choices")).toArray();
    if (choices.isEmpty()) {
        return {};
    }

    const QJsonObject firstChoice = choices.first().toObject();
    const QJsonObject delta = firstChoice.value(QStringLiteral("delta")).toObject();
    const QString content = delta.value(QStringLiteral("content")).toString();
    if (!content.isEmpty()) {
        return content;
    }
    return firstChoice.value(QStringLiteral("text")).toString();
}

QString HttpApiAiBackend::parseNonStreamResponse(const QByteArray& body)
{
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(body.trimmed(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return {};
    }

    const QJsonArray choices = doc.object().value(QStringLiteral("choices")).toArray();
    if (choices.isEmpty()) {
        return {};
    }

    const QJsonObject firstChoice = choices.first().toObject();
    const QJsonObject message = firstChoice.value(QStringLiteral("message")).toObject();
    const QString content = message.value(QStringLiteral("content")).toString();
    if (!content.isEmpty()) {
        return content;
    }
    return firstChoice.value(QStringLiteral("text")).toString();
}

QString HttpApiAiBackend::parseSseThinkingLine(const QByteArray& rawLine)
{
    const QByteArray line = rawLine.trimmed();
    if (!line.startsWith("data:")) {
        return {};
    }
    const QByteArray payload = line.mid(5).trimmed();
    if (payload.isEmpty() || payload == "[DONE]") {
        return {};
    }
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(payload, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return {};
    }
    const QJsonArray choices = doc.object().value(QStringLiteral("choices")).toArray();
    if (choices.isEmpty()) {
        return {};
    }
    const QJsonObject delta = choices.first().toObject().value(QStringLiteral("delta")).toObject();
    const QString reasoning = delta.value(QStringLiteral("reasoning_content")).toString();
    if (!reasoning.isEmpty()) {
        return reasoning;
    }
    return delta.value(QStringLiteral("reasoning")).toString();
}

void HttpApiAiBackend::sendRequest(const AiRequest& request, const AiConfig& config)
{
    if (m_reply) {
        m_cancelled = true;
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }

    m_cancelled = false;
    m_seenDone = false;
    m_sseBuffer.clear();
    m_accumulatedText.clear();

    const QUrl endpoint = buildEndpointUrl(config.apiBaseUrl);
    if (!endpoint.isValid() || endpoint.isEmpty()) {
        emit statusChanged(QStringLiteral("配置有误"));
        emit errorOccurred(QStringLiteral("请先配置有效的 API Base URL"));
        return;
    }

    const QString apiKey = config.apiKey.trimmed();
    const QString host = endpoint.host().toLower();
    const bool isLocal = (host == QLatin1String("localhost")
                          || host == QLatin1String("127.0.0.1")
                          || host == QLatin1String("::1"));
    if (apiKey.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
        || apiKey.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)
        || (!apiKey.isEmpty() && apiKey == config.apiBaseUrl.trimmed())) {
        emit statusChanged(QStringLiteral("配置有误"));
        emit errorOccurred(QStringLiteral("API Key 似乎误填成了接口网址，请点右上角设置检查并重新填入正确的 API Key。"));
        return;
    }
    if (apiKey.isEmpty() && !isLocal) {
        emit statusChanged(QStringLiteral("配置有误"));
        emit errorOccurred(QStringLiteral("请先在设置中填写 API Key（或切换为 CLI 模式）。"));
        return;
    }

    const QString model = config.apiModel.trimmed();
    if (model.isEmpty()) {
        emit statusChanged(QStringLiteral("配置有误"));
        emit errorOccurred(QStringLiteral("请先配置模型名称"));
        return;
    }

    QJsonArray messages;
    const QString systemPrompt = m_engine
        ? m_engine->buildApiSystemPrompt(request)
        : QStringLiteral("你是 MiniObsidian 本地知识库 AI 协作者。");
    if (!systemPrompt.trimmed().isEmpty()) {
        QJsonObject sysObj;
        sysObj.insert(QStringLiteral("role"), QStringLiteral("system"));
        sysObj.insert(QStringLiteral("content"), systemPrompt);
        messages.append(sysObj);
    }

    for (const AiMessage& hist : request.history) {
        if (hist.role.isEmpty() || hist.content.isEmpty()) {
            continue;
        }
        QJsonObject msgObj;
        msgObj.insert(QStringLiteral("role"), hist.role);
        msgObj.insert(QStringLiteral("content"), hist.content);
        messages.append(msgObj);
    }

    QJsonObject userObj;
    userObj.insert(QStringLiteral("role"), QStringLiteral("user"));
    userObj.insert(QStringLiteral("content"), request.userPrompt);
    messages.append(userObj);

    QJsonObject body;
    body.insert(QStringLiteral("model"), model);
    body.insert(QStringLiteral("stream"), true);
    body.insert(QStringLiteral("messages"), messages);

    QNetworkRequest netReq(endpoint);
    netReq.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    netReq.setRawHeader("Accept", "text/event-stream");
    netReq.setRawHeader("User-Agent", "MiniObsidian/2.0");
    if (host.contains(QStringLiteral("commandcode"), Qt::CaseInsensitive)
        || config.apiBaseUrl.contains(QStringLiteral("commandcode"), Qt::CaseInsensitive)) {
        netReq.setRawHeader("CommandCode-Session-Id", m_sessionId.toUtf8());
    }
    if (m_transferTimeoutMs > 0) {
        netReq.setTransferTimeout(m_transferTimeoutMs);
    }
    if (!config.apiKey.trimmed().isEmpty()) {
        netReq.setRawHeader("Authorization",
                            QStringLiteral("Bearer %1").arg(config.apiKey.trimmed()).toUtf8());
    }

    emit statusChanged(QStringLiteral("正在连接 AI 接口…"));
    m_reply = m_nam.post(netReq, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(m_reply, &QNetworkReply::readyRead, this, &HttpApiAiBackend::onReadyRead);
    connect(m_reply, &QNetworkReply::finished, this, &HttpApiAiBackend::onReplyFinished);
}

void HttpApiAiBackend::cancel()
{
    if (!m_reply) {
        return;
    }
    m_cancelled = true;
    m_reply->abort();
    emit statusChanged(QStringLiteral("已停止"));
}

void HttpApiAiBackend::onReadyRead()
{
    if (!m_reply || m_cancelled) {
        return;
    }
    m_sseBuffer.append(m_reply->readAll());
    const int httpStatus = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (httpStatus < 400) {
        consumeSseBuffer(false);
    }
}

void HttpApiAiBackend::consumeSseBuffer(bool flushRemainder)
{
    while (true) {
        const qsizetype nl = m_sseBuffer.indexOf('\n');
        if (nl < 0) {
            break;
        }
        const QByteArray line = m_sseBuffer.left(nl);
        m_sseBuffer.remove(0, nl + 1);

        bool done = false;
        const QString thinkingDelta = parseSseThinkingLine(line);
        if (!thinkingDelta.isEmpty()) {
            emit thinkingChunkReceived(thinkingDelta);
        }
        const QString delta = parseSseLine(line, &done);
        if (done) {
            m_seenDone = true;
        }
        if (!delta.isEmpty()) {
            m_accumulatedText.append(delta);
            emit chunkReceived(delta);
        }
    }

    if (flushRemainder && !m_sseBuffer.trimmed().isEmpty()) {
        bool done = false;
        const QString thinkingDelta = parseSseThinkingLine(m_sseBuffer);
        if (!thinkingDelta.isEmpty()) {
            emit thinkingChunkReceived(thinkingDelta);
        }
        const QString delta = parseSseLine(m_sseBuffer, &done);
        if (done) {
            m_seenDone = true;
        }
        if (!delta.isEmpty()) {
            m_accumulatedText.append(delta);
            emit chunkReceived(delta);
            m_sseBuffer.clear();
        }
    }
}

void HttpApiAiBackend::onReplyFinished()
{
    QNetworkReply* reply = m_reply.data();
    m_reply = nullptr;
    if (!reply) {
        return;
    }

    const QByteArray trailing = reply->readAll();
    if (!trailing.isEmpty()) {
        m_sseBuffer.append(trailing);
    }

    if (m_cancelled) {
        reply->deleteLater();
        return;
    }

    const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() != QNetworkReply::NoError || (httpStatus >= 400)) {
        QString errMsg = reply->errorString();
        const QString rawBody = QString::fromUtf8(m_sseBuffer).trimmed();
        const QJsonDocument errDoc = QJsonDocument::fromJson(m_sseBuffer.trimmed());
        if (errDoc.isObject()) {
            const QJsonObject root = errDoc.object();
            QString apiMsg = root.value(QStringLiteral("error"))
                                 .toObject()
                                 .value(QStringLiteral("message"))
                                 .toString();
            if (apiMsg.isEmpty()) {
                apiMsg = root.value(QStringLiteral("message")).toString();
            }
            if (apiMsg.isEmpty()) {
                apiMsg = root.value(QStringLiteral("detail")).toString();
            }
            if (!apiMsg.isEmpty()) {
                errMsg = apiMsg;
            } else if (!rawBody.isEmpty()) {
                errMsg = rawBody.left(300);
            }
        } else if (!rawBody.isEmpty()) {
            errMsg = rawBody.left(300);
        }
        if (httpStatus > 0) {
            errMsg = QStringLiteral("HTTP %1: %2").arg(httpStatus).arg(errMsg);
        }
        reply->deleteLater();
        emit statusChanged(QStringLiteral("请求失败"));
        emit errorOccurred(errMsg);
        return;
    }

    consumeSseBuffer(true);

    // Fallback when server ignores stream=true and returns a single JSON object.
    if (m_accumulatedText.isEmpty() && !m_sseBuffer.trimmed().isEmpty()) {
        const QString nonStream = parseNonStreamResponse(m_sseBuffer);
        if (!nonStream.isEmpty()) {
            m_accumulatedText = nonStream;
            emit chunkReceived(nonStream);
        }
    }

    reply->deleteLater();
    if (m_accumulatedText.isEmpty()) {
        emit statusChanged(QStringLiteral("请求失败"));
        emit errorOccurred(QStringLiteral("接口返回了空响应，请检查模型名称或服务端日志。"));
        return;
    }
    emit statusChanged(QStringLiteral("完成"));
    emit finished(m_accumulatedText);
}

} // namespace miniobsidian
