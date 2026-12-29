#include "app/LocalCliAiBackend.h"

#include <QDir>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>

namespace miniobsidian {

namespace {

QStringList splitTemplateTokens(const QString& tpl)
{
    QStringList tokens;
    QString current;
    bool inSingle = false;
    bool inDouble = false;
    bool hasToken = false;

    for (int i = 0; i < tpl.size(); ++i) {
        const QChar ch = tpl.at(i);
        if (ch == QLatin1Char('\'') && !inDouble) {
            inSingle = !inSingle;
            hasToken = true;
            continue;
        }
        if (ch == QLatin1Char('"') && !inSingle) {
            inDouble = !inDouble;
            hasToken = true;
            continue;
        }
        if (ch.isSpace() && !inSingle && !inDouble) {
            if (hasToken || !current.isEmpty()) {
                tokens.push_back(current);
                current.clear();
                hasToken = false;
            }
            continue;
        }
        current.append(ch);
        hasToken = true;
    }

    if (hasToken || !current.isEmpty()) {
        tokens.push_back(current);
    }
    return tokens;
}

QString resolveWindowsExecutable(const QString& rawExe)
{
    if (rawExe.isEmpty()) {
        return {};
    }
    if (rawExe.contains(QLatin1Char('/')) || rawExe.contains(QLatin1Char('\\'))) {
        return rawExe;
    }
    const QString found = QStandardPaths::findExecutable(rawExe);
    return found.isEmpty() ? rawExe : found;
}

QString cleanBareCarriageReturns(const QString& text)
{
    QString normalized = text;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    if (!normalized.contains(QLatin1Char('\r'))) {
        return normalized;
    }
    QString out;
    out.reserve(normalized.size());
    int lineStart = 0;
    for (int i = 0; i < normalized.size(); ++i) {
        const QChar c = normalized.at(i);
        if (c == QLatin1Char('\r')) {
            if (i + 1 < normalized.size() && normalized.at(i + 1) != QLatin1Char('\n')) {
                // Terminal spinner / progress overwrite: discard previous content on current line.
                out.truncate(lineStart);
            }
        } else {
            out.append(c);
            if (c == QLatin1Char('\n')) {
                lineStart = out.size();
            }
        }
    }
    return out;
}

} // namespace

LocalCliAiBackend::LocalCliAiBackend(QObject* parent)
    : IAiBackend(parent)
{
    connect(&m_process, &QProcess::readyReadStandardOutput,
            this, &LocalCliAiBackend::onReadyReadStdout);
    connect(&m_process, &QProcess::readyReadStandardError,
            this, &LocalCliAiBackend::onReadyReadStderr);
    connect(&m_process, &QProcess::errorOccurred,
            this, &LocalCliAiBackend::onProcessError);
    connect(&m_process,
            QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this,
            &LocalCliAiBackend::onProcessFinished);
}

LocalCliAiBackend::~LocalCliAiBackend()
{
    if (m_process.state() != QProcess::NotRunning) {
        m_cancelled = true;
        m_process.kill();
        m_process.waitForFinished(1500);
    }
}

AiBackendType LocalCliAiBackend::backendType() const
{
    return AiBackendType::LocalCli;
}

void LocalCliAiBackend::setConversationSession(const QString& sessionId)
{
    m_conversationSessionId = sessionId.trimmed();
}

void LocalCliAiBackend::invalidateSession(const QString& sessionId)
{
    const QString trimmed = sessionId.trimmed();
    if (trimmed.isEmpty()) {
        return;
    }
    const QString suffix = QLatin1Char('|') + trimmed;
    for (auto it = m_establishedSessions.begin(); it != m_establishedSessions.end();) {
        if (*it == trimmed || it->endsWith(suffix)) {
            it = m_establishedSessions.erase(it);
        } else {
            ++it;
        }
    }
}

QString LocalCliAiBackend::stripAnsi(const QString& text)
{
    if (text.isEmpty()) {
        return {};
    }
    QString out = text;
    static const QRegularExpression oscRe(
        QStringLiteral("\x1b\\][^\x07\x1b]*(?:\x07|\x1b\\\\)"));
    static const QRegularExpression csiRe(
        QStringLiteral("\x1b\\[[0-9;?]*[ -/]*[@-~]"));
    static const QRegularExpression twoByteRe(
        QStringLiteral("\x1b[@-Z\\\\-_]"));
    out.remove(oscRe);
    out.remove(csiRe);
    out.remove(twoByteRe);
    out.remove(QLatin1Char('\x1b'));
    return cleanBareCarriageReturns(out);
}

QString LocalCliAiBackend::stripAnsiStreaming(const QString& chunk, QString& carry)
{
    QString combined = carry + chunk;
    carry.clear();
    if (combined.isEmpty()) {
        return {};
    }

    const int lastEsc = combined.lastIndexOf(QLatin1Char('\x1b'));
    if (lastEsc >= 0) {
        const QString tail = combined.mid(lastEsc);
        bool incomplete = false;
        if (tail.size() == 1) {
            incomplete = true;
        } else if (tail.at(1) == QLatin1Char('[')) {
            // CSI finishes at [@-~] (ASCII 0x40..0x7E)
            static const QRegularExpression fullCsi(
                QStringLiteral("^\x1b\\[[0-9;?]*[ -/]*[@-~]"));
            if (!fullCsi.match(tail).hasMatch()) {
                incomplete = true;
            }
        } else if (tail.at(1) == QLatin1Char(']')) {
            if (!tail.contains(QLatin1Char('\x07')) && !tail.contains(QStringLiteral("\x1b\\"))) {
                incomplete = true;
            }
        }
        if (incomplete && tail.size() < 64) {
            carry = tail;
            combined.truncate(lastEsc);
        }
    }
    return stripAnsi(combined);
}

LocalCliAiBackend::CliLaunchSpec LocalCliAiBackend::buildLaunchSpec(const AiConfig& config,
                                                                    const QString& prompt,
                                                                    const QString& sessionId,
                                                                    bool resumeSession)
{
    QString exe = config.cliExecutable.trimmed();
    if (exe.isEmpty()) {
        exe = QStringLiteral("claude");
    }

    QString argsTemplate = config.cliArgsTemplate.trimmed();
    const bool isCodex = exe.contains(QStringLiteral("codex"), Qt::CaseInsensitive);
    const QString exeBase = QFileInfo(exe).completeBaseName();
    const bool isClaude = !isCodex && exeBase.contains(QStringLiteral("claude"), Qt::CaseInsensitive);
    if (argsTemplate.isEmpty()) {
        argsTemplate = isCodex
            ? QStringLiteral("exec --skip-git-repo-check -")
            : QStringLiteral("-p {prompt}");
    }

    QStringList args;
    bool replacedPrompt = false;
    bool replacedSession = false;
    bool useStdin = false;
    const QStringList rawTokens = splitTemplateTokens(argsTemplate);
    for (QString tok : rawTokens) {
        if (tok.contains(QStringLiteral("{stdin}"))) {
            useStdin = true;
            tok.remove(QStringLiteral("{stdin}"));
            if (tok.isEmpty()) {
                continue;
            }
        }
        if (tok.contains(QStringLiteral("{session}"))) {
            if (sessionId.isEmpty()) {
                tok.remove(QStringLiteral("{session}"));
                if (tok.isEmpty()) {
                    continue;
                }
            } else {
                tok.replace(QStringLiteral("{session}"), sessionId);
                replacedSession = true;
            }
        }
        if (tok.contains(QStringLiteral("{prompt}"))) {
            tok.replace(QStringLiteral("{prompt}"), prompt);
            replacedPrompt = true;
        }
        args.push_back(tok);
    }
    if (isCodex && !args.isEmpty()
        && args.first().compare(QStringLiteral("exec"), Qt::CaseInsensitive) == 0
        && !args.contains(QStringLiteral("--skip-git-repo-check"))) {
        args.insert(1, QStringLiteral("--skip-git-repo-check"));
    }
    if (isClaude && !sessionId.isEmpty() && !replacedSession
        && !args.contains(QStringLiteral("--resume"))
        && !args.contains(QStringLiteral("--session-id"))) {
        args.prepend(sessionId);
        args.prepend(resumeSession ? QStringLiteral("--resume") : QStringLiteral("--session-id"));
    }
    if (!replacedPrompt && !useStdin) {
        if (isCodex && !args.isEmpty() && args.last() == QLatin1String("-")) {
            useStdin = true;
        } else {
            args.push_back(prompt);
        }
    }

    const QString resolved = resolveWindowsExecutable(exe);
    const QString lower = resolved.toLower();

    auto flattenNewlinesForCmd = [&args]() {
        for (QString& arg : args) {
            arg.replace(QStringLiteral("\r\n"), QStringLiteral(" "));
            arg.replace(QLatin1Char('\n'), QLatin1Char(' '));
            arg.replace(QLatin1Char('\r'), QLatin1Char(' '));
        }
    };

    if (lower.endsWith(QStringLiteral(".ps1"))) {
        const QFileInfo fi(resolved);
        const QString siblingCmd = fi.dir().filePath(fi.completeBaseName() + QStringLiteral(".cmd"));
        if (QFileInfo::exists(siblingCmd)) {
            if (!useStdin) {
                flattenNewlinesForCmd();
            }
            QStringList wrapped{QStringLiteral("/c"), siblingCmd};
            wrapped.append(args);
            return CliLaunchSpec{QStringLiteral("cmd.exe"), wrapped, useStdin};
        }
        QStringList wrapped{
            QStringLiteral("-NoProfile"),
            QStringLiteral("-ExecutionPolicy"),
            QStringLiteral("Bypass"),
            QStringLiteral("-File"),
            resolved
        };
        wrapped.append(args);
        return CliLaunchSpec{QStringLiteral("powershell.exe"), wrapped, useStdin};
    }

    if (lower.endsWith(QStringLiteral(".cmd")) || lower.endsWith(QStringLiteral(".bat"))) {
        if (!useStdin) {
            flattenNewlinesForCmd();
        }
        QStringList wrapped{QStringLiteral("/c"), resolved};
        wrapped.append(args);
        return CliLaunchSpec{QStringLiteral("cmd.exe"), wrapped, useStdin};
    }

    return CliLaunchSpec{resolved, args, useStdin};
}

QString LocalCliAiBackend::buildVaultAwarePrompt(const AiRequest& request, bool includeHistory)
{
    QStringList sections;

    if (includeHistory && !request.history.isEmpty()) {
        QStringList historyLines;
        int totalChars = 0;
        const int startIdx = qMax(0, request.history.size() - 8);
        for (int i = request.history.size() - 1; i >= startIdx; --i) {
            const AiMessage& msg = request.history.at(i);
            const QString content = msg.content.trimmed();
            if (msg.role.isEmpty() || content.isEmpty()) {
                continue;
            }
            QString clipped = content;
            if (clipped.size() > 1500) {
                clipped = clipped.left(1500) + QStringLiteral("…");
            }
            const QString speaker = (msg.role == QLatin1String("user"))
                ? QStringLiteral("用户")
                : (msg.role == QLatin1String("assistant")
                       ? QStringLiteral("助手")
                       : msg.role);
            const QString line = QStringLiteral("%1: %2").arg(speaker, clipped);
            if (totalChars + line.size() > 8000 && !historyLines.isEmpty()) {
                break;
            }
            totalChars += line.size();
            historyLines.prepend(line);
        }
        if (!historyLines.isEmpty()) {
            sections << (QStringLiteral("[对话历史]\n") + historyLines.join(QLatin1Char('\n')));
        }
    }

    QStringList contextLines;
    if (!request.activeNote.meta.relPath.isEmpty()) {
        contextLines << QStringLiteral("当前打开笔记: %1").arg(request.activeNote.meta.relPath);
    }
    if (!request.linkedNotes.isEmpty()) {
        QStringList linkedPaths;
        for (const NoteDocument& doc : request.linkedNotes) {
            if (!doc.meta.relPath.isEmpty()) {
                linkedPaths << doc.meta.relPath;
            }
        }
        if (!linkedPaths.isEmpty()) {
            contextLines << QStringLiteral("当前关联笔记: %1").arg(linkedPaths.join(QStringLiteral(", ")));
        }
    }
    if (!contextLines.isEmpty()) {
        sections << contextLines.join(QLatin1Char('\n'));
    }

    if (sections.isEmpty()) {
        return request.userPrompt;
    }

    return sections.join(QStringLiteral("\n\n"))
        + QStringLiteral("\n\n用户请求:\n")
        + request.userPrompt;
}

void LocalCliAiBackend::sendRequest(const AiRequest& request, const AiConfig& config)
{
    if (m_process.state() != QProcess::NotRunning) {
        m_cancelled = true;
        m_process.kill();
        m_process.waitForFinished(1500);
    }

    m_cancelled = false;
    m_activeRequest = request;
    m_activeConfig = config;
    m_retriedWithoutSession = false;

    startProcess(true);
}

void LocalCliAiBackend::startProcess(bool allowSessionFlags)
{
    m_accumulatedText.clear();
    m_stderrText.clear();
    m_ansiCarry.clear();

    QString exe = m_activeConfig.cliExecutable.trimmed();
    if (exe.isEmpty()) {
        exe = QStringLiteral("claude");
    }
    const bool isCodex = exe.contains(QStringLiteral("codex"), Qt::CaseInsensitive);
    const QString exeBase = QFileInfo(exe).completeBaseName();
    const bool isClaude = !isCodex && exeBase.contains(QStringLiteral("claude"), Qt::CaseInsensitive);

    const bool useSessionFlags = allowSessionFlags
        && !m_sessionFlagsUnsupported
        && isClaude
        && !m_conversationSessionId.isEmpty()
        && !m_activeRequest.vaultRootPath.isEmpty();

    m_activeSessionKey = useSessionFlags
        ? (m_activeRequest.vaultRootPath + QLatin1Char('|') + m_conversationSessionId)
        : QString();
    const bool resumeSession = useSessionFlags && m_establishedSessions.contains(m_activeSessionKey);
    m_activeUsedSessionFlag = useSessionFlags;

    const QString fullPrompt = buildVaultAwarePrompt(m_activeRequest, !resumeSession);
    const CliLaunchSpec spec = buildLaunchSpec(
        m_activeConfig,
        fullPrompt,
        useSessionFlags ? m_conversationSessionId : QString(),
        resumeSession);
    if (spec.program.isEmpty()) {
        emit errorOccurred(QStringLiteral("未配置本地 CLI 可执行程序"));
        return;
    }

    if (!m_activeRequest.vaultRootPath.isEmpty() && QDir(m_activeRequest.vaultRootPath).exists()) {
        m_process.setWorkingDirectory(m_activeRequest.vaultRootPath);
    }

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("PYTHONUTF8"), QStringLiteral("1"));
    env.insert(QStringLiteral("PYTHONIOENCODING"), QStringLiteral("utf-8"));
    env.insert(QStringLiteral("NO_COLOR"), QStringLiteral("1"));
    env.insert(QStringLiteral("CLICOLOR"), QStringLiteral("0"));
    env.insert(QStringLiteral("FORCE_COLOR"), QStringLiteral("0"));
    env.insert(QStringLiteral("TERM"), QStringLiteral("dumb"));
    m_process.setProcessEnvironment(env);

    emit statusChanged(resumeSession
                           ? QStringLiteral("正在恢复本地 CLI 会话…")
                           : QStringLiteral("正在调用本地 CLI…"));
    m_process.start(spec.program, spec.arguments);
    if (spec.useStdin) {
        m_process.write(fullPrompt.toUtf8());
        m_process.write("\n");
    }
    // Always close write channel so non-interactive CLIs never block waiting for stdin EOF.
    m_process.closeWriteChannel();
}

void LocalCliAiBackend::cancel()
{
    if (m_process.state() == QProcess::NotRunning) {
        return;
    }
    m_cancelled = true;
    m_process.terminate();
    if (!m_process.waitForFinished(800)) {
        m_process.kill();
    }
    emit statusChanged(QStringLiteral("已停止"));
}

void LocalCliAiBackend::onReadyReadStdout()
{
    if (m_cancelled) {
        return;
    }
    const QString raw = QString::fromUtf8(m_process.readAllStandardOutput());
    if (raw.isEmpty()) {
        return;
    }
    const QString cleaned = stripAnsiStreaming(raw, m_ansiCarry);
    if (!cleaned.isEmpty()) {
        m_accumulatedText.append(cleaned);
        emit chunkReceived(cleaned);
    }
}

void LocalCliAiBackend::onReadyReadStderr()
{
    const QString raw = QString::fromUtf8(m_process.readAllStandardError());
    if (!raw.isEmpty()) {
        m_stderrText.append(stripAnsi(raw));
    }
}

void LocalCliAiBackend::onProcessError(QProcess::ProcessError error)
{
    if (m_cancelled) {
        return;
    }
    if (error == QProcess::FailedToStart) {
        emit statusChanged(QStringLiteral("CLI 启动失败"));
        emit errorOccurred(QStringLiteral("无法启动本地 CLI: ") + m_process.program());
    }
}

void LocalCliAiBackend::onProcessFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    onReadyReadStdout();
    onReadyReadStderr();
    m_ansiCarry.clear();

    if (m_cancelled) {
        return;
    }

    if (exitStatus != QProcess::NormalExit || exitCode != 0) {
        if (m_activeUsedSessionFlag && !m_retriedWithoutSession) {
            if (!m_activeSessionKey.isEmpty()) {
                m_establishedSessions.remove(m_activeSessionKey);
            }
            const QString lowerErr = m_stderrText.toLower();
            if (lowerErr.contains(QStringLiteral("unknown option"))
                || lowerErr.contains(QStringLiteral("unrecognized"))
                || lowerErr.contains(QStringLiteral("invalid option"))
                || lowerErr.contains(QStringLiteral("--session-id"))) {
                m_sessionFlagsUnsupported = true;
            }
            m_retriedWithoutSession = true;
            emit statusChanged(QStringLiteral("会话续聊不可用，正以历史上下文重试…"));
            startProcess(false);
            return;
        }

        QString detail = m_stderrText.trimmed();
        const QString out = m_accumulatedText.trimmed();
        if (detail.isEmpty()) {
            detail = out;
        } else if (!out.isEmpty() && !detail.contains(out.left(40))) {
            detail = detail + QStringLiteral("\n") + out;
        }
        if (detail.isEmpty()) {
            detail = QStringLiteral("CLI 退出码异常: %1").arg(exitCode);
        }
        detail = detail.left(500);
        emit statusChanged(QStringLiteral("CLI 执行失败"));
        emit errorOccurred(detail);
        return;
    }

    if (m_activeUsedSessionFlag && !m_activeSessionKey.isEmpty()) {
        m_establishedSessions.insert(m_activeSessionKey);
    }

    emit statusChanged(QStringLiteral("完成"));
    emit finished(m_accumulatedText);
}

} // namespace miniobsidian
