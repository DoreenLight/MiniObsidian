#pragma once

#include "ui/Theme.h"

#include <QDate>
#include <QSet>
#include <QVector>
#include <QWidget>

class QFrame;
class QGridLayout;
class QLabel;
class QToolButton;

namespace miniobsidian {

// Interactive monthly calendar matching Obsidian's Journals calendar panel:
// "All journals" / locate / "Today" utility bar, month/year stepper,
// clickable ISO week numbers (W49..W53), purple dot indicators for existing
// journal dates, and purple highlight tile for the active date.
class JournalCalendarWidget : public QWidget {
    Q_OBJECT
public:
    explicit JournalCalendarWidget(QWidget* parent = nullptr);
    ~JournalCalendarWidget() override = default;

    void setJournalDates(const QSet<QDate>& dates);
    void setSelectedDate(const QDate& date);
    void setDisplayMonth(int year, int month);
    void setTheme(const ThemeColors& colors);

    bool hasJournalDate(const QDate& date) const { return m_journalDates.contains(date); }
    QDate selectedDate() const { return m_selectedDate; }
    QDate displayedMonth() const { return m_displayMonth; }

signals:
    void dateActivated(const QDate& date);
    void weekActivated(int isoYear, int isoWeek);
    void allJournalsRequested();

private:
    class DayCell;

    void buildUi();
    void rebuildGrid();
    void refreshHeader();
    void refreshIcons();

    QToolButton* m_allJournalsBtn = nullptr;
    QToolButton* m_locateBtn = nullptr;
    QToolButton* m_todayBtn = nullptr;
    QToolButton* m_prevYearBtn = nullptr;
    QToolButton* m_prevMonthBtn = nullptr;
    QLabel* m_monthLabel = nullptr;
    QToolButton* m_nextMonthBtn = nullptr;
    QToolButton* m_nextYearBtn = nullptr;
    QGridLayout* m_gridLayout = nullptr;
    QFrame* m_bottomRule = nullptr;

    QVector<QWidget*> m_dynamicWidgets;
    QSet<QDate> m_journalDates;
    QDate m_selectedDate;
    QDate m_displayMonth;
    ThemeColors m_colors = ThemeColors::lightTheme();
};

} // namespace miniobsidian
