#pragma once

#include "contracts/INoteRepository.h"
#include "contracts/VaultModels.h"

#include <QString>

namespace miniobsidian {

class BaseQueryEngine {
public:
    static BaseTableResult evaluateFile(const INoteRepository& repo,
                                        const QString& baseRelPath,
                                        const QString& viewName = {},
                                        const QString& contextNoteRelPath = {});

    static BaseTableResult evaluateYaml(const INoteRepository& repo,
                                        const QString& yamlText,
                                        const QString& baseRelPath,
                                        const QString& viewName = {},
                                        const QString& contextNoteRelPath = {});

    static QString toMarkdownTable(const BaseTableResult& result, int maxRows = 100);
};

} // namespace miniobsidian
