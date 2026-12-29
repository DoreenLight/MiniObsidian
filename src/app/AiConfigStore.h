#pragma once

#include "contracts/VaultModels.h"

class QSettings;

namespace miniobsidian {

// Local-only configuration store for Claudian AI backends.
// API keys are stored in user-local QSettings and never committed to Git.
class AiConfigStore {
public:
    static AiConfig defaultConfig();
    static AiConfig load();
    static void save(const AiConfig& config);

    static AiConfig load(QSettings& settings);
    static void save(QSettings& settings, const AiConfig& config);
};

} // namespace miniobsidian
