#include "ui/BaseViewWidget.h"
#include "ui/Icons.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QClipboard>
#include <QColor>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

namespace miniobsidian {

namespace {

QHash<QString, QPixmap>& remotePixmapCache()
{
    static QHash<QString, QPixmap> cache;
    return cache;
}

QString cleanDisplayText(QString text)
{
    text = text.trimmed();
    static const QRegularExpression wikiRe(QStringLiteral(R"(\[\[([^\]]+)\]\])"));
    auto it = wikiRe.globalMatch(text);
    if (!it.hasNext()) {
        return text;
    }
    QString out;
    int pos = 0;
    while (it.hasNext()) {
        const auto m = it.next();
        out += QStringView(text).mid(pos, m.capturedStart() - pos);
        const QString inner = m.captured(1);
        const int pipe = inner.indexOf(u'|');
        if (pipe >= 0) {
            out += inner.mid(pipe + 1).trimmed();
        } else {
            const QString target = inner.section(u'#', 0, 0).trimmed();
            out += QFileInfo(target).completeBaseName().isEmpty()
                ? target
                : QFileInfo(target).completeBaseName();
        }
        pos = m.capturedEnd();
    }
    out += QStringView(text).mid(pos);
    return out;
}

QString extractImageToken(QString raw)
{
    raw = raw.trimmed();
    if (raw.isEmpty()) {
        return {};
    }
    if (raw.startsWith(QStringLiteral("{{")) && raw.endsWith(QStringLiteral("}}"))) {
        return {};
    }
    if (raw.startsWith(QStringLiteral("![[")) && raw.endsWith(QStringLiteral("]]"))) {
        raw = raw.mid(3, raw.size() - 5).trimmed();
    } else if (raw.startsWith(QStringLiteral("[[")) && raw.endsWith(QStringLiteral("]]"))) {
        raw = raw.mid(2, raw.size() - 4).trimmed();
    }
    const int pipe = raw.indexOf(u'|');
    if (pipe >= 0) {
        raw = raw.left(pipe).trimmed();
    }
    return raw;
}

QPixmap makeRoundedBannerPixmap(const QPixmap& src,
                                int targetW,
                                int targetH,
                                const QString& fitMode,
                                const QColor& bgColor)
{
    if (src.isNull() || targetW <= 0 || targetH <= 0) {
        return {};
    }
    QPixmap scaled;
    if (fitMode == QLatin1String("contain")) {
        scaled = src.scaled(targetW, targetH, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    } else {
        const QPixmap expanded =
            src.scaled(targetW, targetH, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        const int sx = qMax(0, (expanded.width() - targetW) / 2);
        const int sy = qMax(0, (expanded.height() - targetH) / 2);
        scaled = expanded.copy(sx, sy, qMin(targetW, expanded.width()), qMin(targetH, expanded.height()));
    }

    QPixmap canvas(targetW, targetH);
    canvas.fill(bgColor);
    {
        QPainter painter(&canvas);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        const int dx = (targetW - scaled.width()) / 2;
        const int dy = (targetH - scaled.height()) / 2;
        painter.drawPixmap(dx, dy, scaled);
    }
    return canvas;
}

class BaseCardFrame final : public QFrame {
public:
    explicit BaseCardFrame(const QString& relPath,
                           std::function<void(const QString&)> onClick,
                           QWidget* parent = nullptr)
        : QFrame(parent)
        , m_relPath(relPath)
        , m_onClick(std::move(onClick))
    {
        setObjectName(QStringLiteral("BaseCardFrame"));
        setCursor(Qt::PointingHandCursor);
    }

protected:
    void mousePressEvent(QMouseEvent* event) override
    {
        m_pressPos = event->pos();
        QFrame::mousePressEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        QFrame::mouseReleaseEvent(event);
        if (event->button() == Qt::LeftButton
            && (event->pos() - m_pressPos).manhattanLength() <= 6
            && !m_relPath.isEmpty() && m_onClick) {
            m_onClick(m_relPath);
        }
    }

private:
    QString m_relPath;
    std::function<void(const QString&)> m_onClick;
    QPoint m_pressPos;
};

} // namespace

BaseViewWidget::BaseViewWidget(QWidget* parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("BaseTableTab"));
    setupUi();
    applyTheme();
}

void BaseViewWidget::setupUi()
{
    auto* vbox = new QVBoxLayout(this);
    vbox->setContentsMargins(14, 10, 14, 12);
    vbox->setSpacing(10);

    auto* header = new QHBoxLayout();
    header->setSpacing(8);

    m_titleLabel = new QLabel(QStringLiteral("数据库"), this);
    m_titleLabel->setStyleSheet(QStringLiteral("font-size:15px; font-weight:600;"));
    header->addWidget(m_titleLabel);

    m_viewCombo = new QComboBox(this);
    m_viewCombo->setObjectName(QStringLiteral("BaseViewCombo"));
    m_viewCombo->setMinimumWidth(130);
    connect(m_viewCombo, &QComboBox::currentTextChanged, this, [this](const QString& text) {
        if (!text.isEmpty() && !m_result.basePath.isEmpty()) {
            emit viewRequested(m_result.basePath, text);
        }
    });
    header->addWidget(m_viewCombo);

    m_filterEdit = new QLineEdit(this);
    m_filterEdit->setObjectName(QStringLiteral("BaseFilterEdit"));
    m_filterEdit->setPlaceholderText(QStringLiteral("筛选记录…"));
    m_filterEdit->setClearButtonEnabled(true);
    m_filterEdit->setMaximumWidth(220);
    connect(m_filterEdit, &QLineEdit::textChanged, this, [this](const QString&) {
        rebuildFilteredViews();
    });
    header->addWidget(m_filterEdit);

    m_colFilterCombo = new QComboBox(this);
    m_colFilterCombo->setObjectName(QStringLiteral("BaseColumnFilterCombo"));
    m_colFilterCombo->setMinimumWidth(88);
    m_colFilterCombo->setMaximumWidth(140);
    m_colFilterCombo->setToolTip(QStringLiteral("限定关键词筛选的作用列"));
    m_colFilterCombo->addItem(QStringLiteral("全部列"), -1);
    connect(m_colFilterCombo, &QComboBox::currentIndexChanged, this, [this](int) {
        rebuildFilteredViews();
    });
    header->addWidget(m_colFilterCombo);

    header->addStretch(1);

    m_tableModeBtn = new QToolButton(this);
    m_tableModeBtn->setObjectName(QStringLiteral("BaseTableModeBtn"));
    m_tableModeBtn->setText(QStringLiteral("表格"));
    m_tableModeBtn->setCheckable(true);
    m_tableModeBtn->setCursor(Qt::PointingHandCursor);
    connect(m_tableModeBtn, &QToolButton::clicked, this, [this]() { setCardsMode(false); });
    header->addWidget(m_tableModeBtn);

    m_cardsModeBtn = new QToolButton(this);
    m_cardsModeBtn->setObjectName(QStringLiteral("BaseCardsModeBtn"));
    m_cardsModeBtn->setText(QStringLiteral("卡片"));
    m_cardsModeBtn->setCheckable(true);
    m_cardsModeBtn->setCursor(Qt::PointingHandCursor);
    connect(m_cardsModeBtn, &QToolButton::clicked, this, [this]() { setCardsMode(true); });
    header->addWidget(m_cardsModeBtn);

    m_refreshBtn = new QToolButton(this);
    m_refreshBtn->setObjectName(QStringLiteral("BaseRefreshBtn"));
    m_refreshBtn->setIcon(makeIcon(UiIcon::Reload, m_colors.muted));
    m_refreshBtn->setIconSize(QSize(14, 14));
    m_refreshBtn->setFixedSize(26, 26);
    m_refreshBtn->setToolTip(QStringLiteral("重新查询当前视图"));
    m_refreshBtn->setCursor(Qt::PointingHandCursor);
    connect(m_refreshBtn, &QToolButton::clicked, this, [this]() {
        if (!m_result.basePath.isEmpty()) {
            const QString viewName = m_viewCombo && !m_viewCombo->currentText().isEmpty()
                ? m_viewCombo->currentText()
                : m_result.viewName;
            emit viewRequested(m_result.basePath, viewName);
        }
    });
    header->addWidget(m_refreshBtn);

    m_copyMdBtn = new QToolButton(this);
    m_copyMdBtn->setObjectName(QStringLiteral("BaseCopyMdBtn"));
    m_copyMdBtn->setText(QStringLiteral("复制MD"));
    m_copyMdBtn->setToolTip(QStringLiteral("复制当前筛选结果为 Markdown 表格"));
    m_copyMdBtn->setCursor(Qt::PointingHandCursor);
    connect(m_copyMdBtn, &QToolButton::clicked, this, [this]() {
        const QString md = filteredMarkdownTable();
        if (QClipboard* cb = QApplication::clipboard()) {
            cb->setText(md);
        }
        if (m_copyMdBtn) {
            m_copyMdBtn->setText(QStringLiteral("已复制"));
            QPointer<QToolButton> btn(m_copyMdBtn);
            QTimer::singleShot(1200, this, [btn]() {
                if (btn) {
                    btn->setText(QStringLiteral("复制MD"));
                }
            });
        }
    });
    header->addWidget(m_copyMdBtn);

    m_countLabel = new QLabel(this);
    m_countLabel->setObjectName(QStringLiteral("BaseCountLabel"));
    header->addWidget(m_countLabel);

    vbox->addLayout(header);

    m_stack = new QStackedWidget(this);

    m_table = new QTableWidget(m_stack);
    m_table->setObjectName(QStringLiteral("BaseTableWidget"));
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setAlternatingRowColors(true);
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->setSortingEnabled(true);
    connect(m_table, &QTableWidget::cellActivated, this, [this](int row, int) {
        if (QTableWidgetItem* first = m_table->item(row, 0)) {
            const QString relPath = first->data(Qt::UserRole).toString();
            if (!relPath.isEmpty()) {
                emit noteSelected(relPath);
            }
        }
    });
    connect(m_table, &QTableWidget::cellClicked, this, [this](int row, int) {
        if (QTableWidgetItem* first = m_table->item(row, 0)) {
            const QString relPath = first->data(Qt::UserRole).toString();
            if (!relPath.isEmpty()) {
                emit noteSelected(relPath);
            }
        }
    });
    m_stack->addWidget(m_table);

    m_cardsScroll = new QScrollArea(m_stack);
    m_cardsScroll->setObjectName(QStringLiteral("BaseCardsScroll"));
    m_cardsScroll->setWidgetResizable(true);
    m_cardsScroll->setFrameShape(QFrame::NoFrame);
    m_cardsScroll->viewport()->installEventFilter(this);

    m_cardsContent = new QWidget(m_cardsScroll);
    m_cardsGrid = new QGridLayout(m_cardsContent);
    m_cardsGrid->setContentsMargins(2, 4, 6, 12);
    m_cardsGrid->setSpacing(12);
    m_cardsScroll->setWidget(m_cardsContent);
    m_stack->addWidget(m_cardsScroll);

    vbox->addWidget(m_stack, 1);
    setCardsMode(false);
}

void BaseViewWidget::setVaultRoot(const QString& vaultRoot)
{
    if (m_vaultRoot == vaultRoot) {
        return;
    }
    m_vaultRoot = vaultRoot;
    m_indexedVaultRoot.clear();
    m_vaultFileIndex.clear();
    if (!m_result.basePath.isEmpty() && m_cardsMode) {
        rebuildFilteredViews();
    }
}

void BaseViewWidget::setTheme(const ThemeColors& colors)
{
    m_colors = colors;
    applyTheme();
    if (!m_result.basePath.isEmpty() && m_cardsMode) {
        rebuildFilteredViews();
    }
}

void BaseViewWidget::applyTheme()
{
    const QString accentHex = m_colors.accent.name();
    const QString surfaceHex = m_colors.surface.name();
    const QString borderHex = m_colors.border.name();
    const QString textHex = m_colors.text.name();
    const QString mutedHex = m_colors.muted.name();
    const QString editorHex = m_colors.editorBg.name();

    setStyleSheet(QStringLiteral(
                      "QWidget#BaseTableTab { background: %1; color: %2; }"
                      "QLineEdit#BaseFilterEdit, QComboBox#BaseColumnFilterCombo { background: %3; color: %2; border: 1px solid %4; "
                      "border-radius: 5px; padding: 3px 8px; }"
                      "QLineEdit#BaseFilterEdit:focus, QComboBox#BaseColumnFilterCombo:focus { border-color: %5; }"
                      "QToolButton#BaseTableModeBtn, QToolButton#BaseCardsModeBtn, QToolButton#BaseRefreshBtn, QToolButton#BaseCopyMdBtn { "
                      "background: %3; color: %6; border: 1px solid %4; border-radius: 5px; "
                      "padding: 3px 10px; font-size: 12px; }"
                      "QToolButton#BaseRefreshBtn { padding: 3px; }"
                      "QToolButton#BaseRefreshBtn:hover, QToolButton#BaseCopyMdBtn:hover { border-color: %5; color: %2; }"
                      "QToolButton#BaseTableModeBtn:checked, QToolButton#BaseCardsModeBtn:checked { "
                      "background: %5; color: #ffffff; border-color: %5; font-weight: 600; }"
                      "QLabel#BaseCountLabel { color: %6; font-size: 12px; }"
                      "QFrame#BaseCardFrame { background: %3; border: 1px solid %4; border-radius: 8px; }"
                      "QFrame#BaseCardFrame:hover { border-color: %5; }"
                      "QScrollArea#BaseCardsScroll { background: transparent; }")
                      .arg(editorHex, textHex, surfaceHex, borderHex, accentHex, mutedHex));
    if (m_refreshBtn) {
        m_refreshBtn->setIcon(makeIcon(UiIcon::Reload, m_colors.muted));
    }
}

void BaseViewWidget::setCardsMode(bool cards)
{
    m_cardsMode = cards;
    if (m_tableModeBtn) {
        m_tableModeBtn->setChecked(!cards);
    }
    if (m_cardsModeBtn) {
        m_cardsModeBtn->setChecked(cards);
    }
    if (m_stack) {
        m_stack->setCurrentIndex(cards ? 1 : 0);
    }
    if (cards && !m_result.basePath.isEmpty()) {
        relayoutCardsGrid(true);
    }
}

void BaseViewWidget::setBaseResult(const BaseTableResult& result)
{
    const bool sameView = (!m_result.basePath.isEmpty() && m_result.basePath == result.basePath
                           && m_result.viewName == result.viewName);
    m_result = result;
    if (m_titleLabel) {
        m_titleLabel->setText(QFileInfo(result.basePath).completeBaseName());
    }
    if (m_viewCombo) {
        const QSignalBlocker blocker(m_viewCombo);
        m_viewCombo->clear();
        if (!result.availableViews.isEmpty()) {
            m_viewCombo->addItems(result.availableViews);
            const int idx = m_viewCombo->findText(result.viewName);
            if (idx >= 0) {
                m_viewCombo->setCurrentIndex(idx);
            }
            m_viewCombo->setVisible(true);
        } else {
            m_viewCombo->setVisible(false);
        }
    }

    if (m_colFilterCombo) {
        const QString prevColText = m_colFilterCombo->currentIndex() > 0
            ? m_colFilterCombo->currentText()
            : QString();
        const QSignalBlocker blocker(m_colFilterCombo);
        m_colFilterCombo->clear();
        m_colFilterCombo->addItem(QStringLiteral("全部列"), -1);
        for (int c = 0; c < result.columns.size(); ++c) {
            m_colFilterCombo->addItem(result.columns.at(c), c);
        }
        if (!prevColText.isEmpty()) {
            const int prevIdx = m_colFilterCombo->findText(prevColText);
            if (prevIdx > 0) {
                m_colFilterCombo->setCurrentIndex(prevIdx);
            }
        }
    }

    if (!sameView) {
        const bool defaultCards =
            (result.viewType.compare(QStringLiteral("cards"), Qt::CaseInsensitive) == 0);
        setCardsMode(defaultCards);
    }
    rebuildFilteredViews();
}

QString BaseViewWidget::filteredMarkdownTable() const
{
    if (m_result.columns.isEmpty()) {
        return QString();
    }
    auto escapeCell = [](QString cell) {
        cell = cleanDisplayText(cell);
        cell.replace(QStringLiteral("|"), QStringLiteral("\\|"));
        cell.replace(QStringLiteral("\r"), QString());
        cell.replace(QStringLiteral("\n"), QStringLiteral(" "));
        return cell.trimmed();
    };

    QStringList lines;
    QStringList headers;
    QStringList seps;
    for (const QString& col : m_result.columns) {
        headers << escapeCell(col);
        seps << QStringLiteral("---");
    }
    lines << QStringLiteral("| ") + headers.join(QStringLiteral(" | ")) + QStringLiteral(" |");
    lines << QStringLiteral("| ") + seps.join(QStringLiteral(" | ")) + QStringLiteral(" |");

    for (int srcRow : m_lastMatchedIndices) {
        if (srcRow < 0 || srcRow >= m_result.rows.size()) {
            continue;
        }
        const QStringList& rowData = m_result.rows.at(srcRow);
        QStringList cells;
        cells.reserve(m_result.columns.size());
        for (int c = 0; c < m_result.columns.size(); ++c) {
            cells << escapeCell(rowData.value(c));
        }
        lines << QStringLiteral("| ") + cells.join(QStringLiteral(" | ")) + QStringLiteral(" |");
    }
    return lines.join(u'\n');
}

void BaseViewWidget::rebuildFilteredViews()
{
    const QString needle = m_filterEdit ? m_filterEdit->text().trimmed() : QString();
    const int filterCol = m_colFilterCombo ? m_colFilterCombo->currentData().toInt() : -1;
    QVector<int> matchedIndices;
    matchedIndices.reserve(m_result.rows.size());
    for (int r = 0; r < m_result.rows.size(); ++r) {
        if (needle.isEmpty()) {
            matchedIndices.append(r);
            continue;
        }
        bool hit = false;
        const QStringList& row = m_result.rows.at(r);
        if (filterCol >= 0 && filterCol < m_result.columns.size()) {
            hit = row.value(filterCol).contains(needle, Qt::CaseInsensitive);
        } else {
            for (const QString& cell : row) {
                if (cell.contains(needle, Qt::CaseInsensitive)) {
                    hit = true;
                    break;
                }
            }
            if (!hit && r < m_result.rowPaths.size()
                && m_result.rowPaths.at(r).contains(needle, Qt::CaseInsensitive)) {
                hit = true;
            }
        }
        if (hit) {
            matchedIndices.append(r);
        }
    }

    if (m_countLabel) {
        if (needle.isEmpty()) {
            m_countLabel->setText(QStringLiteral("%1 条记录").arg(m_result.rows.size()));
        } else {
            m_countLabel->setText(QStringLiteral("%1 / %2 条记录")
                                      .arg(matchedIndices.size())
                                      .arg(m_result.rows.size()));
        }
    }

    m_lastMatchedIndices = matchedIndices;
    populateTable(matchedIndices);
    rebuildCards(matchedIndices);
}

void BaseViewWidget::populateTable(const QVector<int>& rowIndices)
{
    if (!m_table) {
        return;
    }
    m_table->setSortingEnabled(false);
    m_table->clear();
    m_table->setColumnCount(m_result.columns.size());
    m_table->setHorizontalHeaderLabels(m_result.columns);

    const QString rh = m_result.rowHeight.trimmed().toLower();
    int targetRowHeight = 0;
    if (rh == QLatin1String("tall")) {
        targetRowHeight = 56;
    } else if (rh == QLatin1String("medium")) {
        targetRowHeight = 38;
    } else if (rh == QLatin1String("short")) {
        targetRowHeight = 28;
    }
    m_table->setWordWrap(targetRowHeight > 0);
    m_table->verticalHeader()->setDefaultSectionSize(targetRowHeight > 0 ? targetRowHeight : 30);

    m_table->setRowCount(rowIndices.size());

    for (int outRow = 0; outRow < rowIndices.size(); ++outRow) {
        const int srcRow = rowIndices.at(outRow);
        const QStringList& rowData = m_result.rows.at(srcRow);
        const QString rowPath =
            srcRow < m_result.rowPaths.size() ? m_result.rowPaths.at(srcRow) : QString();
        for (int c = 0; c < m_result.columns.size(); ++c) {
            const QString raw = c < rowData.size() ? rowData.at(c) : QString();
            auto* item = new QTableWidgetItem(cleanDisplayText(raw));
            if (c == 0) {
                item->setData(Qt::UserRole, rowPath);
            }
            m_table->setItem(outRow, c, item);
        }
        if (targetRowHeight > 0) {
            m_table->setRowHeight(outRow, targetRowHeight);
        }
    }
    m_table->resizeColumnsToContents();
    for (int c = 0; c < m_result.columns.size() && c < m_result.columnWidths.size(); ++c) {
        const int hintWidth = m_result.columnWidths.at(c);
        if (hintWidth > 0) {
            m_table->setColumnWidth(c, qBound(48, hintWidth, 640));
        }
    }
    m_table->setSortingEnabled(true);
}

void BaseViewWidget::rebuildCards(const QVector<int>& rowIndices)
{
    if (!m_cardsGrid || !m_cardsContent) {
        return;
    }
    while (QLayoutItem* item = m_cardsGrid->takeAt(0)) {
        delete item;
    }
    for (QFrame* frame : m_cardFrames) {
        if (frame) {
            frame->setParent(nullptr);
            frame->deleteLater();
        }
    }
    m_cardFrames.clear();
    m_lastGridCols = 0;

    const int cardW = qBound(140, m_result.cardSize, 320);
    const int bannerH = qBound(52, qRound(cardW * m_result.imageAspectRatio), 260);
    const bool hasImageColumn = !m_result.imageProperty.isEmpty();

    for (int srcRow : rowIndices) {
        const QStringList& rowData = m_result.rows.at(srcRow);
        const QString rowPath =
            srcRow < m_result.rowPaths.size() ? m_result.rowPaths.at(srcRow) : QString();
        const QString rawImg =
            srcRow < m_result.rowImages.size() ? m_result.rowImages.at(srcRow).trimmed() : QString();

        auto* card = new BaseCardFrame(
            rowPath,
            [this](const QString& path) { emit noteSelected(path); },
            m_cardsContent);
        card->setFixedWidth(cardW);

        auto* cardVbox = new QVBoxLayout(card);
        cardVbox->setContentsMargins(0, 0, 0, 10);
        cardVbox->setSpacing(6);

        const QString imgToken = extractImageToken(rawImg);
        if (hasImageColumn || !imgToken.isEmpty()) {
            auto* banner = new QLabel(card);
            banner->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            banner->setFixedSize(cardW - 2, bannerH);
            banner->setAlignment(Qt::AlignCenter);

            const QColor parsedColor(imgToken);
            if (!imgToken.isEmpty() && parsedColor.isValid()) {
                const int lum =
                    (parsedColor.red() * 299 + parsedColor.green() * 587 + parsedColor.blue() * 114) / 1000;
                const QString fg = (lum > 150) ? QStringLiteral("#1f2328") : QStringLiteral("#ffffff");
                banner->setStyleSheet(
                    QStringLiteral("background-color: %1; color: %2; font-size: 18px; font-weight: 700; "
                                   "border-top-left-radius: 7px; border-top-right-radius: 7px;")
                        .arg(parsedColor.name(), fg));
                const QString titleStr = cleanDisplayText(rowData.value(0));
                if (!titleStr.isEmpty()) {
                    banner->setText(titleStr.left(1));
                }
            } else if (imgToken.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
                       || imgToken.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)) {
                banner->setStyleSheet(
                    QStringLiteral("background-color: %1; color: %2; font-size: 12px; "
                                   "border-top-left-radius: 7px; border-top-right-radius: 7px;")
                        .arg(m_colors.panelBg.name(), m_colors.muted.name()));
                banner->setText(QStringLiteral("封面"));
                requestRemoteBanner(imgToken, banner, cardW - 2, bannerH, m_result.imageFit);
            } else {
                const QString localPath = resolveLocalImage(imgToken, rowPath);
                QPixmap pm;
                if (!localPath.isEmpty()) {
                    pm.load(localPath);
                }
                if (!pm.isNull()) {
                    applyBannerPixmap(banner, pm, cardW - 2, bannerH, m_result.imageFit);
                } else {
                    banner->setStyleSheet(
                        QStringLiteral("background-color: %1; color: %2; font-size: 18px; font-weight: 600; "
                                       "border-top-left-radius: 7px; border-top-right-radius: 7px;")
                            .arg(m_colors.panelBg.name(), m_colors.muted.name()));
                    const QString titleStr = cleanDisplayText(rowData.value(0));
                    banner->setText(titleStr.isEmpty() ? QStringLiteral("📄") : titleStr.left(1));
                }
            }
            cardVbox->addWidget(banner);
        }

        auto* bodyLayout = new QVBoxLayout();
        bodyLayout->setContentsMargins(10, hasImageColumn ? 2 : 10, 10, 0);
        bodyLayout->setSpacing(4);

        const QString titleText = cleanDisplayText(rowData.value(0));
        auto* titleLbl = new QLabel(titleText.isEmpty() ? rowPath : titleText, card);
        titleLbl->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        titleLbl->setWordWrap(true);
        titleLbl->setStyleSheet(
            QStringLiteral("font-size: 13px; font-weight: 600; color: %1; background: transparent;")
                .arg(m_colors.titleColor().name()));
        bodyLayout->addWidget(titleLbl);

        int shownProps = 0;
        for (int c = 1; c < m_result.columns.size() && c < rowData.size() && shownProps < 5; ++c) {
            const QString val = cleanDisplayText(rowData.at(c));
            if (val.isEmpty()) {
                continue;
            }
            auto* propLbl = new QLabel(
                QStringLiteral("<span style='color:%1;'>%2:</span> %3")
                    .arg(m_colors.muted.name(),
                         m_result.columns.at(c).toHtmlEscaped(),
                         val.toHtmlEscaped()),
                card);
            propLbl->setWordWrap(true);
            propLbl->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            propLbl->setTextFormat(Qt::RichText);
            propLbl->setStyleSheet(
                QStringLiteral("font-size: 11px; color: %1; background: transparent;")
                    .arg(m_colors.text.name()));
            bodyLayout->addWidget(propLbl);
            ++shownProps;
        }
        cardVbox->addLayout(bodyLayout);
        cardVbox->addStretch(1);

        m_cardFrames.append(card);
    }

    relayoutCardsGrid(true);
}

void BaseViewWidget::relayoutCardsGrid(bool force)
{
    if (!m_cardsGrid || !m_cardsScroll || !m_cardsContent) {
        return;
    }
    const int cardW = qBound(140, m_result.cardSize, 320);
    const int spacing = m_cardsGrid->spacing();
    const int availW = qMax(cardW, m_cardsScroll->viewport()->width() - 16);
    const int cols = qMax(1, (availW + spacing) / (cardW + spacing));
    if (!force && cols == m_lastGridCols) {
        return;
    }
    m_lastGridCols = cols;

    while (QLayoutItem* item = m_cardsGrid->takeAt(0)) {
        delete item;
    }
    for (int i = 0; i < m_cardFrames.size(); ++i) {
        if (QFrame* card = m_cardFrames.at(i)) {
            m_cardsGrid->addWidget(card, i / cols, i % cols, Qt::AlignTop | Qt::AlignLeft);
        }
    }
    const int totalRows = m_cardFrames.isEmpty() ? 0 : ((m_cardFrames.size() + cols - 1) / cols);
    m_cardsGrid->setRowStretch(totalRows, 1);
    m_cardsGrid->setColumnStretch(cols, 1);
}

void BaseViewWidget::applyBannerPixmap(QLabel* label,
                                       const QPixmap& pixmap,
                                       int width,
                                       int height,
                                       const QString& fitMode) const
{
    if (!label || pixmap.isNull()) {
        return;
    }
    const QPixmap rounded = makeRoundedBannerPixmap(pixmap, width, height, fitMode, m_colors.panelBg);
    if (!rounded.isNull()) {
        label->setText(QString());
        label->setStyleSheet(QStringLiteral("background: transparent;"));
        label->setPixmap(rounded);
    }
}

void BaseViewWidget::requestRemoteBanner(const QString& url,
                                         const QPointer<QLabel>& label,
                                         int width,
                                         int height,
                                         const QString& fitMode)
{
    if (url.isEmpty() || !label) {
        return;
    }
    if (remotePixmapCache().contains(url)) {
        applyBannerPixmap(label.data(), remotePixmapCache().value(url), width, height, fitMode);
        return;
    }
    if (QStandardPaths::isTestModeEnabled()
        || QCoreApplication::applicationName().startsWith(QLatin1String("test_"))) {
        return;
    }
    if (!m_network) {
        m_network = new QNetworkAccessManager(this);
    }
    QNetworkRequest req{QUrl(url)};
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply* reply = m_network->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, url, label, width, height, fitMode]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            return;
        }
        QPixmap pm;
        if (!pm.loadFromData(reply->readAll()) || pm.isNull()) {
            return;
        }
        remotePixmapCache().insert(url, pm);
        if (label) {
            applyBannerPixmap(label.data(), pm, width, height, fitMode);
        }
    });
}

QString BaseViewWidget::resolveLocalImage(const QString& rawToken, const QString& rowPath) const
{
    if (rawToken.isEmpty() || m_vaultRoot.trimmed().isEmpty()) {
        return {};
    }
    const QDir rootDir(m_vaultRoot);
    const QDir noteDir = rowPath.isEmpty() ? rootDir : QFileInfo(rootDir.filePath(rowPath)).dir();
    QString rel = rawToken;
    rel.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (rel.startsWith(QStringLiteral("./"))) {
        rel.remove(0, 2);
    }

    QStringList candidates;
    candidates << noteDir.filePath(rel);
    candidates << QDir(noteDir.filePath(QStringLiteral("assets"))).filePath(rel);

    QFile appJson(rootDir.filePath(QStringLiteral(".obsidian/app.json")));
    if (appJson.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(appJson.readAll());
        if (doc.isObject()) {
            QString attach = doc.object().value(QStringLiteral("attachmentFolderPath")).toString().trimmed();
            attach.replace(QLatin1Char('\\'), QLatin1Char('/'));
            if (!attach.isEmpty()) {
                if (attach.startsWith(QStringLiteral("./"))) {
                    candidates << QDir(noteDir.filePath(attach.mid(2))).filePath(rel);
                }
                candidates << QDir(rootDir.filePath(attach)).filePath(rel);
            }
        }
    }
    candidates << rootDir.filePath(rel);
    candidates << QDir(rootDir.filePath(QStringLiteral("assets"))).filePath(rel);

    for (const QString& c : candidates) {
        if (QFileInfo::exists(c) && QFileInfo(c).isFile()) {
            return c;
        }
    }

    const QString fileNameLower = QFileInfo(rel).fileName().toLower();
    if (fileNameLower.isEmpty()) {
        return {};
    }
    if (m_indexedVaultRoot != m_vaultRoot) {
        m_vaultFileIndex.clear();
        m_indexedVaultRoot = m_vaultRoot;
        QDirIterator it(m_vaultRoot, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString next = it.next();
            if (next.contains(QStringLiteral("/.git/")) || next.contains(QStringLiteral("/.obsidian/"))
                || next.contains(QStringLiteral("/.miniobsidian/"))
                || next.contains(QStringLiteral("\\.git\\"))
                || next.contains(QStringLiteral("\\.obsidian\\"))
                || next.contains(QStringLiteral("\\.miniobsidian\\"))) {
                continue;
            }
            const QString key = QFileInfo(next).fileName().toLower();
            if (!m_vaultFileIndex.contains(key)) {
                m_vaultFileIndex.insert(key, next);
            }
        }
    }
    return m_vaultFileIndex.value(fileNameLower);
}

void BaseViewWidget::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (m_cardsMode) {
        relayoutCardsGrid(false);
    }
}

bool BaseViewWidget::eventFilter(QObject* watched, QEvent* event)
{
    if (m_cardsScroll && watched == m_cardsScroll->viewport() && event->type() == QEvent::Resize) {
        if (m_cardsMode) {
            relayoutCardsGrid(false);
        }
    }
    return QWidget::eventFilter(watched, event);
}

} // namespace miniobsidian
