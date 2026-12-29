#pragma once

#include "contracts/IAiBackend.h"

#include <QProcess>
#include <QSet>
#include <QStringList>
#include <QVector>

namespace miniobsidian {

// Local CLI backend invoking coding agents (e.g., claude, codex) in non-interactive mode
// with the vault root as workingDirectory, streaming ANSI stripping, stream-json event
// extraction, bounded history continuity, and Claude CLI session-id / resume support.
class LocalCliAiBackend final : public IAiBackend {
    Q_OBJECT
public:
    struct CliLaunchSpec {
        QString program;
        QStringList arguments;
        bool useStdin = false;
        bool streamJson = false;
    };

    struct StreamJsonDelta {
        QString textDelta;
        QString thinkingDelta;
        QVector<AiToolEvent> toolEvents;
        QString finalResultText;
    };

    explicit LocalCliAiBackend(QObject* parent = nullptr);
    ~LocalCliAiBackend() override;

    AiBackendType backendType() const override;
    void sendRequest(const AiRequest& request, const AiConfig& config) override;
    void cancel() override;

    void setConversationSession(const QString& sessionId);
    void invalidateSession(const QString& sessionId);

    static CliLaunchSpec buildLaunchSpec(const AiConfig& config,
                                         const QString& prompt,
                                         const QString& sessionId = QString(),
                                         bool resumeSession = false,
                                         bool enableStreamJson = false);
    static StreamJsonDelta parseStreamJsonLine(const QByteArray& rawLine);
    static QString buildVaultAwarePrompt(const AiRequest& request, bool includeHistory = true);
    static QString stripAnsi(const QString& text);
    static QString stripAnsiStreaming(const QString& chunk, QString& carry);

signals:
    void thinkingChunkReceived(const QString& delta);

private slots:
    void onReadyReadStdout();
    void onReadyReadStderr();
    void onProcessError(QProcess::ProcessError error);
    void onProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);

private:
    void startProcess(bool allowSessionFlags, bool allowStreamJson = true);
    void consumeStreamJsonLines(bool flushRemainder);

    QProcess m_process;
    QString m_accumulatedText;
    QString m_streamJsonFinalResult;
    QByteArray m_jsonLineBuffer;
    QString m_stderrText;
    QString m_ansiCarry;
    bool m_cancelled = false;

    QString m_conversationSessionId;
    QSet<QString> m_establishedSessions;
    bool m_sessionFlagsUnsupported = false;
    bool m_streamJsonUnsupported = false;
    bool m_activeUsedSessionFlag = false;
    bool m_activeStreamJson = false;
    bool m_retriedWithoutSession = false;
    bool m_retriedWithoutStreamJson = false;
    QString m_activeSessionKey;
    AiRequest m_activeRequest;
    AiConfig m_activeConfig;
};

} // namespace miniobsidian
