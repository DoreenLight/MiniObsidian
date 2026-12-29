#pragma once

#include "contracts/IAiBackend.h"

#include <QProcess>
#include <QStringList>

namespace miniobsidian {

// Local CLI backend invoking coding agents (e.g., claude, codex) in non-interactive mode
// with the vault root as workingDirectory.
class LocalCliAiBackend final : public IAiBackend {
    Q_OBJECT
public:
    struct CliLaunchSpec {
        QString program;
        QStringList arguments;
        bool useStdin = false;
    };

    explicit LocalCliAiBackend(QObject* parent = nullptr);
    ~LocalCliAiBackend() override;

    AiBackendType backendType() const override;
    void sendRequest(const AiRequest& request, const AiConfig& config) override;
    void cancel() override;

    static CliLaunchSpec buildLaunchSpec(const AiConfig& config, const QString& prompt);
    static QString buildVaultAwarePrompt(const AiRequest& request);

private slots:
    void onReadyReadStdout();
    void onReadyReadStderr();
    void onProcessError(QProcess::ProcessError error);
    void onProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);

private:
    QProcess m_process;
    QString m_accumulatedText;
    QString m_stderrText;
    bool m_cancelled = false;
};

} // namespace miniobsidian
