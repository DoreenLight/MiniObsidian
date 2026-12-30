#include "ui/JournalCalendarWidget.h"

#include "ui/Icons.h"

#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QToolButton>
#include <QVBoxLayout>

namespace miniobsidian {

namespace {

QString chineseMonthName(int month)
{
    static const QStringList kMonths = {
        QStringLiteral("一月"), QStringLiteral("二月"), QStringLiteral("三月"),
        QStringLiteral("四月"), QStringLiteral("五月"), QStringLiteral("六月"),
        QStringLiteral("七月"), QStringLiteral("八月"), QStringLiteral("九月"),
        QStringLiteral("十月"), QStringLiteral("十一月"), QStringLiteral("十二月")
    };
    return (month >= 1 && month <= 12) ? kMonths.at(month - 1) : QString::number(month);
}

} // namespace

class JournalCalendarWidget::DayCell final : public QToolButton {
public:
    explicit DayCell(QWidget* parent = nullptr)
        : QToolButton(parent)
    {
        setCursor(Qt::PointingHandCursor);
        setFixedHeight(31);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    void setCellState(const QDate& date,
                      bool inCurrentMonth,
                      bool isSelected,
                      bool isToday,
                      bool hasJournal,
                      const ThemeColors& colors)
    {
        m_date = date;
        m_inCurrentMonth = inCurrentMonth;
        m_isSelected = isSelected;
        m_isToday = isToday;
        m_hasJournal = hasJournal;
        m_colors = colors;
        setText(QString::number(date.day()));
        static const QStringList kWeekdays = {
            QStringLiteral("周一"), QStringLiteral("周二"), QStringLiteral("周三"),
            QStringLiteral("周四"), QStringLiteral("周五"), QStringLiteral("周六"),
            QStringLiteral("周日")
        };
        const int dow = date.dayOfWeek();
        const QString weekday = (dow >= 1 && dow <= 7) ? kWeekdays.at(dow - 1) : QString();
        setToolTip(QStringLiteral("%1（%2）%3 · %4")
                       .arg(date.toString(QStringLiteral("yyyy-MM-dd")),
                            weekday,
                            isToday ? QStringLiteral(" 今天") : QString(),
                            hasJournal ? QStringLiteral("已有日记，点击打开")
                                       : QStringLiteral("点击创建日记")));
        update();
    }

    QDate date() const { return m_date; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const QRectF r = rect().adjusted(2, 1, -2, -1);
        const QColor accentColor = m_colors.accent.isValid()
            ? m_colors.accent
            : QColor(0x8b, 0x73, 0xe8);

        if (m_isSelected) {
            const QColor tileColor = accentColor.lighter(m_colors.dark ? 115 : 122);
            p.setPen(Qt::NoPen);
            p.setBrush(tileColor);
            p.drawRoundedRect(r, 5.0, 5.0);
        } else if (underMouse()) {
            QColor hoverColor = m_colors.text;
            hoverColor.setAlpha(m_colors.dark ? 22 : 16);
            p.setPen(Qt::NoPen);
            p.setBrush(hoverColor);
            p.drawRoundedRect(r, 5.0, 5.0);
        }

        QColor textColor;
        if (m_isSelected) {
            textColor = Qt::white;
        } else if (m_isToday) {
            textColor = accentColor;
        } else if (m_inCurrentMonth) {
            textColor = m_colors.text;
        } else {
            textColor = m_colors.muted;
            textColor.setAlpha(140);
        }

        QFont f = font();
        f.setPointSizeF(10.0);
        f.setBold(m_isSelected || m_isToday);
        p.setFont(f);
        p.setPen(textColor);

        const QRectF textRect = m_hasJournal ? r.adjusted(0, 0, 0, -5) : r;
        p.drawText(textRect, Qt::AlignCenter, QString::number(m_date.day()));

        if (m_hasJournal) {
            const QColor dotColor = m_isSelected ? QColor(255, 255, 255, 230) : accentColor;
            p.setPen(Qt::NoPen);
            p.setBrush(dotColor);
            const qreal radius = 2.2;
            p.drawEllipse(QPointF(r.center().x(), r.bottom() - 4.2), radius, radius);
        }
    }

private:
    QDate m_date;
    bool m_inCurrentMonth = true;
    bool m_isSelected = false;
    bool m_isToday = false;
    bool m_hasJournal = false;
    ThemeColors m_colors = ThemeColors::lightTheme();
};

JournalCalendarWidget::JournalCalendarWidget(QWidget* parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("JournalCalendarWidget"));
    const QDate today = QDate::currentDate();
    m_displayMonth = QDate(today.year(), today.month(), 1);
    buildUi();
    refreshHeader();
    rebuildGrid();
    refreshIcons();
}

void JournalCalendarWidget::buildUi()
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 4, 6, 4);
    root->setSpacing(6);

    // Top row: [All journals]   [Locate]   [Today]
    auto* topRow = new QHBoxLayout();
    topRow->setContentsMargins(0, 0, 0, 0);
    topRow->setSpacing(4);

    m_allJournalsBtn = new QToolButton(this);
    m_allJournalsBtn->setObjectName(QStringLiteral("CalPillButton"));
    m_allJournalsBtn->setText(QStringLiteral("All journals"));
    m_allJournalsBtn->setCursor(Qt::PointingHandCursor);
    m_allJournalsBtn->setToolTip(QStringLiteral("在文件树中查看日记文件夹"));
    connect(m_allJournalsBtn, &QToolButton::clicked, this, &JournalCalendarWidget::allJournalsRequested);

    m_locateBtn = new QToolButton(this);
    m_locateBtn->setObjectName(QStringLiteral("IconButton"));
    m_locateBtn->setFixedSize(24, 24);
    m_locateBtn->setIconSize(QSize(15, 15));
    m_locateBtn->setCursor(Qt::PointingHandCursor);
    m_locateBtn->setToolTip(QStringLiteral("定位到选中日期"));
    connect(m_locateBtn, &QToolButton::clicked, this, [this]() {
        const QDate target = m_selectedDate.isValid() ? m_selectedDate : QDate::currentDate();
        setDisplayMonth(target.year(), target.month());
    });

    m_todayBtn = new QToolButton(this);
    m_todayBtn->setObjectName(QStringLiteral("CalPillButton"));
    m_todayBtn->setText(QStringLiteral("Today"));
    m_todayBtn->setCursor(Qt::PointingHandCursor);
    m_todayBtn->setToolTip(QStringLiteral("跳转到今日日记"));
    connect(m_todayBtn, &QToolButton::clicked, this, [this]() {
        const QDate today = QDate::currentDate();
        setSelectedDate(today);
        emit dateActivated(today);
    });

    topRow->addWidget(m_allJournalsBtn);
    topRow->addStretch(1);
    topRow->addWidget(m_locateBtn);
    topRow->addStretch(1);
    topRow->addWidget(m_todayBtn);
    root->addLayout(topRow);

    // Month & year stepper row: <<  <  十二月 2026  >  >>
    auto* navRow = new QHBoxLayout();
    navRow->setContentsMargins(2, 0, 2, 0);
    navRow->setSpacing(2);

    auto makeNavBtn = [this](const QString& text, const QString& tip) {
        auto* btn = new QToolButton(this);
        btn->setObjectName(QStringLiteral("CalNavButton"));
        btn->setText(text);
        btn->setToolTip(tip);
        btn->setFixedSize(22, 22);
        btn->setCursor(Qt::PointingHandCursor);
        return btn;
    };

    m_prevYearBtn = makeNavBtn(QStringLiteral("«"), QStringLiteral("上一年"));
    m_prevMonthBtn = makeNavBtn(QStringLiteral("‹"), QStringLiteral("上一月"));
    m_monthLabel = new QLabel(this);
    m_monthLabel->setObjectName(QStringLiteral("CalMonthLabel"));
    m_monthLabel->setAlignment(Qt::AlignCenter);
    m_nextMonthBtn = makeNavBtn(QStringLiteral("›"), QStringLiteral("下一月"));
    m_nextYearBtn = makeNavBtn(QStringLiteral("»"), QStringLiteral("下一年"));

    connect(m_prevYearBtn, &QToolButton::clicked, this, [this]() {
        const QDate d = m_displayMonth.addYears(-1);
        setDisplayMonth(d.year(), d.month());
    });
    connect(m_prevMonthBtn, &QToolButton::clicked, this, [this]() {
        const QDate d = m_displayMonth.addMonths(-1);
        setDisplayMonth(d.year(), d.month());
    });
    connect(m_nextMonthBtn, &QToolButton::clicked, this, [this]() {
        const QDate d = m_displayMonth.addMonths(1);
        setDisplayMonth(d.year(), d.month());
    });
    connect(m_nextYearBtn, &QToolButton::clicked, this, [this]() {
        const QDate d = m_displayMonth.addYears(1);
        setDisplayMonth(d.year(), d.month());
    });

    navRow->addWidget(m_prevYearBtn);
    navRow->addWidget(m_prevMonthBtn);
    navRow->addWidget(m_monthLabel, 1);
    navRow->addWidget(m_nextMonthBtn);
    navRow->addWidget(m_nextYearBtn);
    root->addLayout(navRow);

    // 8-column calendar grid (Week# + Mon..Sun)
    m_gridLayout = new QGridLayout();
    m_gridLayout->setContentsMargins(0, 2, 0, 2);
    m_gridLayout->setHorizontalSpacing(2);
    m_gridLayout->setVerticalSpacing(2);
    root->addLayout(m_gridLayout);

    m_bottomRule = new QFrame(this);
    m_bottomRule->setObjectName(QStringLiteral("CalBottomRule"));
    m_bottomRule->setFixedHeight(2);
    root->addWidget(m_bottomRule);

    root->addStretch(1);
}

void JournalCalendarWidget::setJournalDates(const QSet<QDate>& dates)
{
    m_journalDates = dates;
    rebuildGrid();
}

void JournalCalendarWidget::setSelectedDate(const QDate& date)
{
    m_selectedDate = date;
    if (date.isValid()) {
        m_displayMonth = QDate(date.year(), date.month(), 1);
    }
    refreshHeader();
    rebuildGrid();
}

void JournalCalendarWidget::setDisplayMonth(int year, int month)
{
    const QDate next(year, month, 1);
    if (!next.isValid()) {
        return;
    }
    m_displayMonth = next;
    refreshHeader();
    rebuildGrid();
}

void JournalCalendarWidget::setTheme(const ThemeColors& colors)
{
    m_colors = colors;
    refreshIcons();
    if (m_bottomRule) {
        const QColor ruleColor = colors.accent.isValid() ? colors.accent : QColor(0x8b, 0x73, 0xe8);
        m_bottomRule->setStyleSheet(QStringLiteral("background-color: %1; border: none;").arg(ruleColor.name()));
    }
    rebuildGrid();
}

void JournalCalendarWidget::refreshHeader()
{
    if (!m_monthLabel || !m_displayMonth.isValid()) {
        return;
    }
    m_monthLabel->setText(
        QStringLiteral("%1 %2").arg(chineseMonthName(m_displayMonth.month())).arg(m_displayMonth.year()));
}

void JournalCalendarWidget::refreshIcons()
{
    const QColor iconColor = m_colors.dark ? QColor(0x9a, 0x9a, 0x9f) : QColor(0x5f, 0x5f, 0x66);
    if (m_locateBtn) {
        m_locateBtn->setIcon(makeIcon(UiIcon::Locate, iconColor));
    }
}

void JournalCalendarWidget::rebuildGrid()
{
    if (!m_gridLayout || !m_displayMonth.isValid()) {
        return;
    }

    for (QWidget* w : m_dynamicWidgets) {
        m_gridLayout->removeWidget(w);
        w->deleteLater();
    }
    m_dynamicWidgets.clear();

    const QStringList weekdays = {
        QStringLiteral("周一"), QStringLiteral("周二"), QStringLiteral("周三"),
        QStringLiteral("周四"), QStringLiteral("周五"), QStringLiteral("周六"),
        QStringLiteral("周日")
    };
    for (int c = 0; c < 7; ++c) {
        auto* hdr = new QLabel(weekdays.at(c), this);
        hdr->setObjectName(QStringLiteral("CalWeekdayLabel"));
        hdr->setAlignment(Qt::AlignCenter);
        m_gridLayout->addWidget(hdr, 0, c + 1);
        m_dynamicWidgets.push_back(hdr);
    }

    const QDate firstOfMonth(m_displayMonth.year(), m_displayMonth.month(), 1);
    const QDate lastOfMonth = firstOfMonth.addMonths(1).addDays(-1);
    const QDate gridStart = firstOfMonth.addDays(-(firstOfMonth.dayOfWeek() - 1));
    const QDate gridEnd = lastOfMonth.addDays(7 - lastOfMonth.dayOfWeek());
    const QDate today = QDate::currentDate();

    int row = 1;
    for (QDate weekStart = gridStart; weekStart <= gridEnd; weekStart = weekStart.addDays(7)) {
        int isoYear = weekStart.year();
        const int isoWeek = weekStart.weekNumber(&isoYear);

        auto* weekBtn = new QToolButton(this);
        weekBtn->setObjectName(QStringLiteral("CalWeekButton"));
        weekBtn->setText(QStringLiteral("W%1").arg(isoWeek, 2, 10, QLatin1Char('0')));
        weekBtn->setCursor(Qt::PointingHandCursor);
        weekBtn->setFixedHeight(28);
        weekBtn->setToolTip(QStringLiteral("打开 %1-W%2 周记")
                                .arg(isoYear)
                                .arg(isoWeek, 2, 10, QLatin1Char('0')));
        connect(weekBtn, &QToolButton::clicked, this, [this, isoYear, isoWeek]() {
            emit weekActivated(isoYear, isoWeek);
        });
        m_gridLayout->addWidget(weekBtn, row, 0);
        m_dynamicWidgets.push_back(weekBtn);

        for (int c = 0; c < 7; ++c) {
            const QDate cellDate = weekStart.addDays(c);
            auto* cell = new DayCell(this);
            const bool inMonth = (cellDate.month() == m_displayMonth.month()
                                  && cellDate.year() == m_displayMonth.year());
            const bool isSelected = (m_selectedDate.isValid() && cellDate == m_selectedDate);
            const bool isToday = (cellDate == today);
            const bool hasJournal = m_journalDates.contains(cellDate);
            cell->setCellState(cellDate, inMonth, isSelected, isToday, hasJournal, m_colors);
            connect(cell, &QToolButton::clicked, this, [this, cellDate]() {
                setSelectedDate(cellDate);
                emit dateActivated(cellDate);
            });
            m_gridLayout->addWidget(cell, row, c + 1);
            m_dynamicWidgets.push_back(cell);
        }
        ++row;
    }

    m_gridLayout->setColumnStretch(0, 0);
    for (int c = 1; c <= 7; ++c) {
        m_gridLayout->setColumnStretch(c, 1);
    }
}

} // namespace miniobsidian
