#include "app/LocalCliAiBackend.h"

#include <QDir>
#include <QFileInfo>
#include <QProcessEnvironment>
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

LocalCliAiBackend::CliLaunchSpec LocalCliAiBackend::buildLaunchSpec(const AiConfig& config,
                                                                    const QString& prompt)
{
    QString exe = config.cliExecutable.trimmed();
    if (exe.isEmpty()) {
        exe = QStringLiteral("claude");
    }

    QString argsTemplate = config.cliArgsTemplate.trimmed();
    const bool isCodex = exe.contains(QStringLiteral("codex"), Qt::CaseInsensitive);
    if (argsTemplate.isEmpty()) {
        argsTemplate = isCodex
            ? QStringLiteral("exec --skip-git-repo-check -")
            : QStringLiteral("-p {prompt}");
    }

    QStringList args;
    bool replacedPrompt = false;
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

QString LocalCliAiBackend::buildVaultAwarePrompt(const AiRequest& request)
{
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

    if (contextLines.isEmpty()) {
        return request.userPrompt;
    }

    return contextLines.join(QLatin1Char('\n')) + QStringLiteral("\n\n用户请求:\n") + request.userPrompt;
}

void LocalCliAiBackend::sendRequest(const AiRequest& request, const AiConfig& config)
{
    if (m_process.state() != QProcess::NotRunning) {
        m_cancelled = true;
        m_process.kill();
        m_process.waitForFinished(1500);
    }

    m_cancelled = false;
    m_accumulatedText.clear();
    m_stderrText.clear();

    const QString fullPrompt = buildVaultAwarePrompt(request);
    const CliLaunchSpec spec = buildLaunchSpec(config, fullPrompt);
    if (spec.program.isEmpty()) {
        emit errorOccurred(QStringLiteral("未配置本地 CLI 可执行程序"));
        return;
    }

    if (!request.vaultRootPath.isEmpty() && QDir(request.vaultRootPath).exists()) {
        m_process.setWorkingDirectory(request.vaultRootPath);
    }

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("PYTHONUTF8"), QStringLiteral("1"));
    env.insert(QStringLiteral("PYTHONIOENCODING"), QStringLiteral("utf-8"));
    m_process.setProcessEnvironment(env);

    emit statusChanged(QStringLiteral("正在调用本地 CLI…"));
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
    const QString text = QString::fromUtf8(m_process.readAllStandardOutput());
    if (!text.isEmpty()) {
        m_accumulatedText.append(text);
        emit chunkReceived(text);
    }
}

void LocalCliAiBackend::onReadyReadStderr()
{
    const QString text = QString::fromUtf8(m_process.readAllStandardError());
    if (!text.isEmpty()) {
        m_stderrText.append(text);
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

    if (m_cancelled) {
        return;
    }

    if (exitStatus != QProcess::NormalExit || exitCode != 0) {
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

    emit statusChanged(QStringLiteral("完成"));
    emit finished(m_accumulatedText);
}

} // namespace miniobsidian
