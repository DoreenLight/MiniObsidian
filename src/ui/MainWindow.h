#pragma once

#include "contracts/VaultModels.h"

#include <QHash>
#include <QMainWindow>
#include <QString>
#include <QVector>

class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSplitter;
class QStackedWidget;
class QTabWidget;
class QTextBrowser;
class QTreeWidget;

namespace miniobsidian {

// Owned by 王婷 (UI module).
// M0 shell: clean 4-region Obsidian-style dark skeleton with zero instructional labels.
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override = default;

public slots:
    void setVaultPath(const QString& vaultRootPath);
    void setNoteTree(const QVector<NoteMeta>& notes, const QHash<QString, int>& folderCounts);
    void openNoteTab(const NoteDocument& doc, const QString& previewMarkdown);
    void setBacklinks(const QString& relPath,
                      const QVector<NoteLink>& outgoing,
                      const QVector<NoteLink>& incoming);
    void setGraphData(const GraphData& graphData);
    void setSearchHits(const QVector<SearchHit>& hits);
    void setTagStats(const QVector<TagStat>& tags);
    void showExternalChangedBanner(const QString& relPath);
    void hideExternalChangedBanner(const QString& relPath);
    void appendAiChunk(const QString& delta);
    void setAiStatus(const QString& status);

signals:
    void openVaultRequested(const QString& vaultRootPath);
    void noteSelected(const QString& relPath);
    void noteSaveRequested(const QString& relPath, const QString& content);
    void createNoteRequested(const QString& relPath, const QString& templateRelPath);
    void deleteNoteRequested(const QString& relPath);
    void wikilinkClicked(const QString& targetTitle);
    void searchRequested(const QString& query, const QString& tagFilter);
    void refactorRequested(const QString& relPath,
                           int selStart,
                           int selLength,
                           const QString& newTitle);
    void reloadExternalRequested(const QString& relPath);
    void aiSendRequested(const QString& prompt, bool includeLinkedNotes);
    void aiActionApplyRequested(const miniobsidian::AiFileAction& action);

private:
    void setupUi();
    void applyObsidianDarkTheme();

    QSplitter* m_mainSplitter = nullptr;
    QTreeWidget* m_fileTree = nullptr;
    QTabWidget* m_centerTabs = nullptr;
    QPlainTextEdit* m_editorPlaceholder = nullptr;
    QTextBrowser* m_previewPlaceholder = nullptr;
    QListWidget* m_backlinksList = nullptr;
    QStackedWidget* m_leftSidebarStack = nullptr;
    QStackedWidget* m_rightPanelStack = nullptr;
    QLabel* m_vaultLabel = nullptr;
    QPushButton* m_openVaultBtn = nullptr;
};

} // namespace miniobsidian
