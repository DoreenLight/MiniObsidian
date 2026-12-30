#pragma once

#include "contracts/VaultModels.h"
#include "ui/Theme.h"

#include <QHash>
#include <QPointer>
#include <QString>
#include <QVector>
#include <QWidget>

class QComboBox;
class QFrame;
class QGridLayout;
class QLabel;
class QLineEdit;
class QNetworkAccessManager;
class QScrollArea;
class QStackedWidget;
class QTableWidget;
class QToolButton;

namespace miniobsidian {

// Renders a .base database query result with switchable Table and Cards views,
// responsive card grid layout, local/color/remote cover art, inline filtering,
// and click-to-open note navigation.
class BaseViewWidget : public QWidget {
    Q_OBJECT
public:
    explicit BaseViewWidget(QWidget* parent = nullptr);
    ~BaseViewWidget() override = default;

    void setVaultRoot(const QString& vaultRoot);
    void setTheme(const ThemeColors& colors);
    void setBaseResult(const BaseTableResult& result);

    QString filteredMarkdownTable() const;
    QString basePath() const { return m_result.basePath; }
    QString viewName() const { return m_result.viewName; }
    bool isCardsMode() const { return m_cardsMode; }

signals:
    void noteSelected(const QString& relPath);
    void viewRequested(const QString& baseRelPath, const QString& viewName);

protected:
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void setupUi();
    void applyTheme();
    void setCardsMode(bool cards);
    void rebuildFilteredViews();
    void populateTable(const QVector<int>& rowIndices);
    void rebuildCards(const QVector<int>& rowIndices);
    void relayoutCardsGrid(bool force = false);
    QString resolveLocalImage(const QString& rawToken, const QString& rowPath) const;
    void applyBannerPixmap(QLabel* label,
                           const QPixmap& pixmap,
                           int width,
                           int height,
                           const QString& fitMode) const;
    void requestRemoteBanner(const QString& url,
                             const QPointer<QLabel>& label,
                             int width,
                             int height,
                             const QString& fitMode);

    QString m_vaultRoot;
    mutable QString m_indexedVaultRoot;
    mutable QHash<QString, QString> m_vaultFileIndex;
    ThemeColors m_colors = ThemeColors::lightTheme();
    BaseTableResult m_result;
    QVector<int> m_lastMatchedIndices;
    bool m_cardsMode = false;
    int m_lastGridCols = 0;

    QLabel* m_titleLabel = nullptr;
    QWidget* m_viewComboWrap = nullptr;
    QComboBox* m_viewCombo = nullptr;
    QLineEdit* m_filterEdit = nullptr;
    QComboBox* m_colFilterCombo = nullptr;
    QToolButton* m_tableModeBtn = nullptr;
    QToolButton* m_cardsModeBtn = nullptr;
    QToolButton* m_refreshBtn = nullptr;
    QToolButton* m_copyMdBtn = nullptr;
    QLabel* m_countLabel = nullptr;
    QStackedWidget* m_stack = nullptr;
    QTableWidget* m_table = nullptr;
    QScrollArea* m_cardsScroll = nullptr;
    QWidget* m_cardsContent = nullptr;
    QGridLayout* m_cardsGrid = nullptr;
    QVector<QFrame*> m_cardFrames;
    QNetworkAccessManager* m_network = nullptr;
};

} // namespace miniobsidian
