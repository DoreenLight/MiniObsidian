#include "app/HttpApiAiBackend.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkProxyFactory>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUuid>

namespace miniobsidian {

namespace {

QJsonArray vaultToolSchemas()
{
    auto makeTool = [](const QString& name, const QString& desc, const QJsonObject& props,
                       const QStringList& required) {
        QJsonObject fn;
        fn.insert(QStringLiteral("name"), name);
        fn.insert(QStringLiteral("description"), desc);
        QJsonObject params;
        params.insert(QStringLiteral("type"), QStringLiteral("object"));
        params.insert(QStringLiteral("properties"), props);
        params.insert(QStringLiteral("required"), QJsonArray::fromStringList(required));
        fn.insert(QStringLiteral("parameters"), params);
        QJsonObject tool;
        tool.insert(QStringLiteral("type"), QStringLiteral("function"));
        tool.insert(QStringLiteral("function"), fn);
        return tool;
    };

    auto strProp = [](const QString& desc) {
        QJsonObject o;
        o.insert(QStringLiteral("type"), QStringLiteral("string"));
        o.insert(QStringLiteral("description"), desc);
        return o;
    };

    QJsonArray tools;
    QJsonObject searchProps;
    searchProps.insert(QStringLiteral("query"),
                       strProp(QStringLiteral("搜索关键词、#tag、path:、[属性:值]、[属性:=精确]、[属性:>=数值或日期]、[属性:empty]、-[属性:排除]")));
    tools.append(makeTool(QStringLiteral("search_notes"), QStringLiteral("全文与属性检索当前知识库笔记"),
                          searchProps, {QStringLiteral("query")}));

    QJsonObject propListProps;
    propListProps.insert(QStringLiteral("key"),
                         strProp(QStringLiteral("可选属性名；留空返回全库高频属性键统计，指定则返回该属性的不重复取值列表")));
    tools.append(makeTool(QStringLiteral("list_properties"), QStringLiteral("查询全库索引属性键频次或指定属性的取值分布"),
                          propListProps, {}));

    QJsonObject baseProps;
    baseProps.insert(QStringLiteral("baseRelPath"), strProp(QStringLiteral(".base 文件相对路径，如 资料库/任务.base")));
    baseProps.insert(QStringLiteral("viewName"), strProp(QStringLiteral("可选视图名称，留空使用默认视图")));
    baseProps.insert(QStringLiteral("contextRelPath"), strProp(QStringLiteral("可选上下文笔记路径，供 this.* 表达式求值")));
    tools.append(makeTool(QStringLiteral("query_base"), QStringLiteral("执行 .base 数据库查询并返回结构化行列结果"),
                          baseProps, {QStringLiteral("baseRelPath")}));

    QJsonObject readProps;
    readProps.insert(QStringLiteral("relPath"), strProp(QStringLiteral("笔记相对路径，如 资料库/目标.md")));
    tools.append(makeTool(QStringLiteral("read_note"), QStringLiteral("读取指定笔记全文内容"),
                          readProps, {QStringLiteral("relPath")}));

    QJsonObject listProps;
    listProps.insert(QStringLiteral("folderPrefix"), strProp(QStringLiteral("可选目录前缀，留空列出全库笔记")));
    tools.append(makeTool(QStringLiteral("list_notes"), QStringLiteral("列出知识库目录中的笔记路径"),
                          listProps, {}));

    QJsonObject backlinkProps;
    backlinkProps.insert(QStringLiteral("relPath"), strProp(QStringLiteral("目标笔记相对路径")));
    tools.append(makeTool(QStringLiteral("get_backlinks"), QStringLiteral("获取引用该笔记的所有反向链接"),
                          backlinkProps, {QStringLiteral("relPath")}));

    QJsonObject actionProps;
    actionProps.insert(QStringLiteral("type"), strProp(QStringLiteral("create / replace / append / insert_links")));
    actionProps.insert(QStringLiteral("targetRelPath"), strProp(QStringLiteral("目标笔记相对路径")));
    actionProps.insert(QStringLiteral("content"), strProp(QStringLiteral("要写入或追加的 Markdown 内容")));
    actionProps.insert(QStringLiteral("description"), strProp(QStringLiteral("修改说明摘要")));
    tools.append(makeTool(QStringLiteral("propose_file_action"),
                          QStringLiteral("向用户提交一个受控文件修改建议卡片（需确认或自动应用）"),
                          actionProps, {QStringLiteral("type"), QStringLiteral("targetRelPath"), QStringLiteral("content")}));
    return tools;
}

} // namespace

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

void HttpApiAiBackend::setToolExecutor(ToolExecutor executor)
{
    m_toolExecutor = std::move(executor);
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
    m_turnText.clear();
    m_pendingToolCalls.clear();
    m_toolLoopStep = 0;
    m_activeConfig = config;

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

    m_loopMessages = QJsonArray();
    const QString systemPrompt = m_engine
        ? m_engine->buildApiSystemPrompt(request)
        : QStringLiteral("你是 MiniObsidian 本地知识库 AI 协作者。");
    if (!systemPrompt.trimmed().isEmpty()) {
        QJsonObject sysObj;
        sysObj.insert(QStringLiteral("role"), QStringLiteral("system"));
        sysObj.insert(QStringLiteral("content"), systemPrompt);
        m_loopMessages.append(sysObj);
    }

    for (const AiMessage& hist : request.history) {
        if (hist.role.isEmpty() || hist.content.isEmpty()) {
            continue;
        }
        QJsonObject msgObj;
        msgObj.insert(QStringLiteral("role"), hist.role);
        msgObj.insert(QStringLiteral("content"), hist.content);
        m_loopMessages.append(msgObj);
    }

    QJsonObject userObj;
    userObj.insert(QStringLiteral("role"), QStringLiteral("user"));
    userObj.insert(QStringLiteral("content"), request.userPrompt);
    m_loopMessages.append(userObj);

    sendLoopRequest();
}

void HttpApiAiBackend::sendLoopRequest()
{
    m_seenDone = false;
    m_sseBuffer.clear();
    m_turnText.clear();
    m_pendingToolCalls.clear();

    const QUrl endpoint = buildEndpointUrl(m_activeConfig.apiBaseUrl);
    const QString host = endpoint.host().toLower();

    QJsonObject body;
    body.insert(QStringLiteral("model"), m_activeConfig.apiModel.trimmed());
    body.insert(QStringLiteral("stream"), true);
    body.insert(QStringLiteral("messages"), m_loopMessages);
    if (m_toolExecutor && m_toolLoopStep < 6) {
        body.insert(QStringLiteral("tools"), vaultToolSchemas());
    }

    QNetworkRequest netReq(endpoint);
    netReq.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    netReq.setRawHeader("Accept", "text/event-stream");
    netReq.setRawHeader("User-Agent", "MiniObsidian/3.0");
    if (host.contains(QStringLiteral("commandcode"), Qt::CaseInsensitive)
        || m_activeConfig.apiBaseUrl.contains(QStringLiteral("commandcode"), Qt::CaseInsensitive)) {
        netReq.setRawHeader("CommandCode-Session-Id", m_sessionId.toUtf8());
    }
    if (m_transferTimeoutMs > 0) {
        netReq.setTransferTimeout(m_transferTimeoutMs);
    }
    if (!m_activeConfig.apiKey.trimmed().isEmpty()) {
        netReq.setRawHeader("Authorization",
                            QStringLiteral("Bearer %1").arg(m_activeConfig.apiKey.trimmed()).toUtf8());
    }

    emit statusChanged(m_toolLoopStep == 0
                           ? QStringLiteral("正在连接 AI 接口…")
                           : QStringLiteral("正在继续推理 (第 %1 轮工具后)…").arg(m_toolLoopStep));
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
    auto consumeLine = [this](const QByteArray& line) {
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
            m_turnText.append(delta);
            m_accumulatedText.append(delta);
            emit chunkReceived(delta);
        }

        const QByteArray trimmed = line.trimmed();
        if (trimmed.startsWith("data:")) {
            const QByteArray payload = trimmed.mid(5).trimmed();
            if (!payload.isEmpty() && payload != "[DONE]") {
                const QJsonDocument doc = QJsonDocument::fromJson(payload);
                const QJsonArray choices = doc.object().value(QStringLiteral("choices")).toArray();
                if (!choices.isEmpty()) {
                    const QJsonObject first = choices.first().toObject();
                    const QJsonArray tcs = first.value(QStringLiteral("delta"))
                                               .toObject()
                                               .value(QStringLiteral("tool_calls"))
                                               .toArray();
                    for (const QJsonValue& tv : tcs) {
                        const QJsonObject tObj = tv.toObject();
                        const int idx = tObj.value(QStringLiteral("index")).toInt(0);
                        PendingToolCall& slot = m_pendingToolCalls[idx];
                        if (tObj.contains(QStringLiteral("id"))) {
                            slot.id = tObj.value(QStringLiteral("id")).toString();
                        }
                        const QJsonObject fn = tObj.value(QStringLiteral("function")).toObject();
                        if (fn.contains(QStringLiteral("name"))) {
                            slot.name += fn.value(QStringLiteral("name")).toString();
                        }
                        if (fn.contains(QStringLiteral("arguments"))) {
                            slot.argsJson += fn.value(QStringLiteral("arguments")).toString();
                        }
                    }
                }
            }
        }
    };

    while (true) {
        const qsizetype nl = m_sseBuffer.indexOf('\n');
        if (nl < 0) {
            break;
        }
        const QByteArray line = m_sseBuffer.left(nl);
        m_sseBuffer.remove(0, nl + 1);
        consumeLine(line);
    }

    if (flushRemainder && !m_sseBuffer.trimmed().isEmpty()) {
        consumeLine(m_sseBuffer);
        if (!m_accumulatedText.isEmpty() || !m_pendingToolCalls.isEmpty()) {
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
    if (m_turnText.isEmpty() && m_pendingToolCalls.isEmpty() && !m_sseBuffer.trimmed().isEmpty()) {
        const QJsonDocument nonStreamDoc = QJsonDocument::fromJson(m_sseBuffer.trimmed());
        const QJsonArray choices = nonStreamDoc.object().value(QStringLiteral("choices")).toArray();
        if (!choices.isEmpty()) {
            const QJsonObject msg = choices.first().toObject().value(QStringLiteral("message")).toObject();
            const QJsonArray tcs = msg.value(QStringLiteral("tool_calls")).toArray();
            for (int i = 0; i < tcs.size(); ++i) {
                const QJsonObject tObj = tcs.at(i).toObject();
                const QJsonObject fn = tObj.value(QStringLiteral("function")).toObject();
                PendingToolCall slot;
                slot.id = tObj.value(QStringLiteral("id")).toString();
                slot.name = fn.value(QStringLiteral("name")).toString();
                slot.argsJson = fn.value(QStringLiteral("arguments")).toString();
                m_pendingToolCalls.insert(i, slot);
            }
        }
        const QString nonStream = parseNonStreamResponse(m_sseBuffer);
        if (!nonStream.isEmpty()) {
            m_turnText = nonStream;
            m_accumulatedText.append(nonStream);
            emit chunkReceived(nonStream);
        }
    }

    reply->deleteLater();

    if (!m_pendingToolCalls.isEmpty() && m_toolExecutor && m_toolLoopStep < 6) {
        QJsonArray toolCallsJson;
        QJsonArray toolResultMessages;
        for (auto it = m_pendingToolCalls.cbegin(); it != m_pendingToolCalls.cend(); ++it) {
            const PendingToolCall& tc = it.value();
            const QString callId = tc.id.isEmpty()
                ? QStringLiteral("call_%1_%2").arg(m_toolLoopStep).arg(it.key())
                : tc.id;

            QJsonObject fnObj;
            fnObj.insert(QStringLiteral("name"), tc.name);
            fnObj.insert(QStringLiteral("arguments"), tc.argsJson);
            QJsonObject tcJson;
            tcJson.insert(QStringLiteral("id"), callId);
            tcJson.insert(QStringLiteral("type"), QStringLiteral("function"));
            tcJson.insert(QStringLiteral("function"), fnObj);
            toolCallsJson.append(tcJson);

            emit toolEventReceived(AiToolEvent{callId, tc.name, tc.argsJson.simplified().left(80),
                                               {}, false, true});

            const QJsonObject argsObj = QJsonDocument::fromJson(tc.argsJson.toUtf8()).object();
            QVector<AiFileAction> proposed;
            const QString result = m_toolExecutor(tc.name, argsObj, &proposed);
            for (const AiFileAction& act : proposed) {
                emit actionProposed(act);
            }
            emit toolEventReceived(AiToolEvent{callId, tc.name, result.simplified().left(80),
                                               result.left(600), true, true});

            QJsonObject toolMsg;
            toolMsg.insert(QStringLiteral("role"), QStringLiteral("tool"));
            toolMsg.insert(QStringLiteral("tool_call_id"), callId);
            toolMsg.insert(QStringLiteral("content"), result);
            toolResultMessages.append(toolMsg);
        }

        QJsonObject assistantMsg;
        assistantMsg.insert(QStringLiteral("role"), QStringLiteral("assistant"));
        assistantMsg.insert(QStringLiteral("content"), m_turnText);
        assistantMsg.insert(QStringLiteral("tool_calls"), toolCallsJson);
        m_loopMessages.append(assistantMsg);
        for (const QJsonValue& trv : toolResultMessages) {
            m_loopMessages.append(trv);
        }
        ++m_toolLoopStep;
        sendLoopRequest();
        return;
    }

    if (m_accumulatedText.isEmpty()) {
        emit statusChanged(QStringLiteral("请求失败"));
        emit errorOccurred(QStringLiteral("接口返回了空响应，请检查模型名称或服务端日志。"));
        return;
    }
    emit statusChanged(QStringLiteral("完成"));
    emit finished(m_accumulatedText);
}

} // namespace miniobsidian
