#include "app/AiConfigStore.h"

#include <QSettings>

namespace miniobsidian {

AiConfig AiConfigStore::defaultConfig()
{
    AiConfig cfg;
    cfg.backendType = AiBackendType::HttpApi;
    cfg.apiBaseUrl = QStringLiteral("https://api.openai.com/v1");
    cfg.apiModel = QStringLiteral("gpt-4o-mini");
    cfg.autoApply = false;
    return cfg;
}

AiConfig AiConfigStore::load()
{
    QSettings settings(QStringLiteral("MiniObsidianTeam"), QStringLiteral("MiniObsidian"));
    return load(settings);
}

void AiConfigStore::save(const AiConfig& config)
{
    QSettings settings(QStringLiteral("MiniObsidianTeam"), QStringLiteral("MiniObsidian"));
    save(settings, config);
}

AiConfig AiConfigStore::load(QSettings& settings)
{
    AiConfig cfg = defaultConfig();
    settings.beginGroup(QStringLiteral("Claudian"));
    cfg.backendType = AiBackendType::HttpApi;
    cfg.apiBaseUrl = settings.value(QStringLiteral("apiBaseUrl"), cfg.apiBaseUrl).toString();
    cfg.apiKey = settings.value(QStringLiteral("apiKey")).toString();
    cfg.apiModel = settings.value(QStringLiteral("apiModel"), cfg.apiModel).toString();
    cfg.autoApply = settings.value(QStringLiteral("autoApply"), cfg.autoApply).toBool();
    settings.endGroup();
    return cfg;
}

void AiConfigStore::save(QSettings& settings, const AiConfig& config)
{
    settings.beginGroup(QStringLiteral("Claudian"));
    settings.setValue(QStringLiteral("backendType"), QStringLiteral("http"));
    settings.setValue(QStringLiteral("apiBaseUrl"), config.apiBaseUrl);
    settings.setValue(QStringLiteral("apiKey"), config.apiKey);
    settings.setValue(QStringLiteral("apiModel"), config.apiModel);
    settings.setValue(QStringLiteral("autoApply"), config.autoApply);
    settings.endGroup();
    settings.sync();
}

} // namespace miniobsidian
