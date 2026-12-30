#include "ui/Icons.h"

#include <QGuiApplication>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

namespace miniobsidian {

namespace {

void paintGeometry(QPainter& painter, UiIcon icon)
{
    switch (icon) {
    case UiIcon::Files:
        painter.drawRoundedRect(QRectF(4.5, 3.5, 15, 17), 2, 2);
        painter.drawLine(QPointF(8, 8.5), QPointF(16, 8.5));
        painter.drawLine(QPointF(8, 12.5), QPointF(16, 12.5));
        painter.drawLine(QPointF(8, 16.5), QPointF(13, 16.5));
        break;
    case UiIcon::Search:
        painter.drawEllipse(QPointF(10.5, 10.5), 6.2, 6.2);
        painter.drawLine(QPointF(15.2, 15.2), QPointF(20, 20));
        break;
    case UiIcon::Tag: {
        QPainterPath path;
        path.moveTo(3, 10.5);
        path.lineTo(10.5, 3);
        path.lineTo(20.5, 3);
        path.lineTo(20.5, 13);
        path.lineTo(13, 20.5);
        path.closeSubpath();
        painter.drawPath(path);
        painter.drawEllipse(QPointF(16.5, 7), 1.5, 1.5);
        break;
    }
    case UiIcon::Graph:
        painter.drawEllipse(QPointF(6.5, 17.5), 3.0, 3.0);
        painter.drawEllipse(QPointF(17.5, 17.5), 3.0, 3.0);
        painter.drawEllipse(QPointF(12.0, 6.5), 3.0, 3.0);
        painter.drawLine(QPointF(8.8, 15.8), QPointF(10.7, 9.4));
        painter.drawLine(QPointF(15.2, 15.8), QPointF(13.3, 9.4));
        painter.drawLine(QPointF(9.6, 17.5), QPointF(14.4, 17.5));
        break;
    case UiIcon::Sparkle: {
        QPainterPath path;
        path.moveTo(12, 2.5);
        path.quadTo(12.7, 9.3, 21.5, 12);
        path.quadTo(12.7, 14.7, 12, 21.5);
        path.quadTo(11.3, 14.7, 2.5, 12);
        path.quadTo(11.3, 9.3, 12, 2.5);
        painter.drawPath(path);
        break;
    }
    case UiIcon::Book: {
        QPainterPath path;
        path.moveTo(12, 6.5);
        path.lineTo(4, 4.5);
        path.lineTo(4, 18);
        path.lineTo(12, 20);
        path.lineTo(20, 18);
        path.lineTo(20, 4.5);
        path.lineTo(12, 6.5);
        painter.drawPath(path);
        painter.drawLine(QPointF(12, 6.5), QPointF(12, 20));
        break;
    }
    case UiIcon::Pencil: {
        QPainterPath path;
        path.moveTo(4, 20);
        path.lineTo(5.8, 14.2);
        path.lineTo(14.8, 5.2);
        path.lineTo(18.8, 9.2);
        path.lineTo(9.8, 18.2);
        path.closeSubpath();
        painter.drawPath(path);
        painter.drawLine(QPointF(5.8, 14.2), QPointF(9.8, 18.2));
        break;
    }
    case UiIcon::Split:
        painter.drawRoundedRect(QRectF(3.5, 4.5, 17, 15), 2, 2);
        painter.drawLine(QPointF(12, 4.5), QPointF(12, 19.5));
        break;
    case UiIcon::Folder: {
        QPainterPath path;
        path.moveTo(3, 6.5);
        path.lineTo(9.5, 6.5);
        path.lineTo(11.5, 9);
        path.lineTo(21, 9);
        path.lineTo(21, 18.5);
        path.lineTo(3, 18.5);
        path.closeSubpath();
        painter.drawPath(path);
        break;
    }
    case UiIcon::Reload:
        painter.drawArc(QRectF(4.5, 4.5, 15, 15), 50 * 16, 285 * 16);
        painter.drawLine(QPointF(17.9, 4.2), QPointF(18.2, 9.3));
        painter.drawLine(QPointF(18.2, 9.3), QPointF(13.3, 8.1));
        break;
    case UiIcon::Plus:
        painter.drawLine(QPointF(12, 5.5), QPointF(12, 18.5));
        painter.drawLine(QPointF(5.5, 12), QPointF(18.5, 12));
        break;
    case UiIcon::Trash:
        painter.drawLine(QPointF(4, 7), QPointF(20, 7));
        painter.drawLine(QPointF(9.5, 7), QPointF(9.5, 4.5));
        painter.drawLine(QPointF(9.5, 4.5), QPointF(14.5, 4.5));
        painter.drawLine(QPointF(14.5, 4.5), QPointF(14.5, 7));
        painter.drawLine(QPointF(6.5, 7), QPointF(7.5, 20));
        painter.drawLine(QPointF(7.5, 20), QPointF(16.5, 20));
        painter.drawLine(QPointF(16.5, 20), QPointF(17.5, 7));
        painter.drawLine(QPointF(10.5, 10.5), QPointF(10.8, 17));
        painter.drawLine(QPointF(13.5, 10.5), QPointF(13.2, 17));
        break;
    case UiIcon::Close:
        painter.drawLine(QPointF(7, 7), QPointF(17, 17));
        painter.drawLine(QPointF(17, 7), QPointF(7, 17));
        break;
    case UiIcon::Daily:
        painter.drawRoundedRect(QRectF(3.5, 5.5, 17, 15), 2, 2);
        painter.drawLine(QPointF(3.5, 9.5), QPointF(20.5, 9.5));
        painter.drawLine(QPointF(8, 3.5), QPointF(8, 7));
        painter.drawLine(QPointF(16, 3.5), QPointF(16, 7));
        painter.drawEllipse(QPointF(12, 15), 2.2, 2.2);
        break;
    case UiIcon::Bookmark: {
        QPainterPath path;
        path.moveTo(6.5, 4.5);
        path.lineTo(17.5, 4.5);
        path.lineTo(17.5, 20.0);
        path.lineTo(12.0, 15.8);
        path.lineTo(6.5, 20.0);
        path.closeSubpath();
        painter.drawPath(path);
        break;
    }
    case UiIcon::Sun:
        painter.drawEllipse(QPointF(12, 12), 4.4, 4.4);
        painter.drawLine(QPointF(12, 2.5), QPointF(12, 5));
        painter.drawLine(QPointF(12, 19), QPointF(12, 21.5));
        painter.drawLine(QPointF(2.5, 12), QPointF(5, 12));
        painter.drawLine(QPointF(19, 12), QPointF(21.5, 12));
        painter.drawLine(QPointF(5.2, 5.2), QPointF(7, 7));
        painter.drawLine(QPointF(17, 17), QPointF(18.8, 18.8));
        painter.drawLine(QPointF(18.8, 5.2), QPointF(17, 7));
        painter.drawLine(QPointF(7, 17), QPointF(5.2, 18.8));
        break;
    case UiIcon::Moon: {
        QPainterPath path;
        path.moveTo(15.8, 4.2);
        path.arcTo(QRectF(4.5, 4.5, 15, 15), 40, 250);
        path.arcTo(QRectF(9.5, 1.2, 14, 14), 290, -160);
        painter.drawPath(path);
        break;
    }
    case UiIcon::More:
        painter.drawEllipse(QPointF(6.5, 12), 1.4, 1.4);
        painter.drawEllipse(QPointF(12, 12), 1.4, 1.4);
        painter.drawEllipse(QPointF(17.5, 12), 1.4, 1.4);
        break;
    case UiIcon::Collapse:
        painter.drawLine(QPointF(7, 10), QPointF(12, 5.5));
        painter.drawLine(QPointF(12, 5.5), QPointF(17, 10));
        painter.drawLine(QPointF(7, 17), QPointF(12, 12.5));
        painter.drawLine(QPointF(12, 12.5), QPointF(17, 17));
        break;
    case UiIcon::Settings:
        painter.drawEllipse(QPointF(12, 12), 3.2, 3.2);
        painter.drawEllipse(QPointF(12, 12), 6.4, 6.4);
        painter.drawLine(QPointF(12, 2.6), QPointF(12, 5.4));
        painter.drawLine(QPointF(12, 18.6), QPointF(12, 21.4));
        painter.drawLine(QPointF(2.6, 12), QPointF(5.4, 12));
        painter.drawLine(QPointF(18.6, 12), QPointF(21.4, 12));
        painter.drawLine(QPointF(5.4, 5.4), QPointF(7.4, 7.4));
        painter.drawLine(QPointF(16.6, 16.6), QPointF(18.6, 18.6));
        painter.drawLine(QPointF(18.6, 5.4), QPointF(16.6, 7.4));
        painter.drawLine(QPointF(7.4, 16.6), QPointF(5.4, 18.6));
        break;
    case UiIcon::Undo:
        painter.drawArc(QRectF(5.0, 7.6, 14.0, 11.0), 0, 180 * 16);
        painter.drawLine(QPointF(5.0, 13.1), QPointF(8.2, 10.0));
        painter.drawLine(QPointF(5.0, 13.1), QPointF(8.2, 16.2));
        break;
    case UiIcon::Send: {
        QPainterPath path;
        path.moveTo(3.5, 11.6);
        path.lineTo(20.5, 3.8);
        path.lineTo(13.6, 20.4);
        path.lineTo(10.6, 13.0);
        path.closeSubpath();
        painter.drawPath(path);
        painter.drawLine(QPointF(10.6, 13.0), QPointF(20.5, 3.8));
        break;
    }
    case UiIcon::Stop:
        painter.drawRoundedRect(QRectF(8.0, 8.0, 8.0, 8.0), 2, 2);
        break;
    case UiIcon::ArrowLeft:
        painter.drawLine(QPointF(19.0, 12.0), QPointF(5.0, 12.0));
        painter.drawLine(QPointF(11.0, 6.0), QPointF(5.0, 12.0));
        painter.drawLine(QPointF(11.0, 18.0), QPointF(5.0, 12.0));
        break;
    case UiIcon::ArrowRight:
        painter.drawLine(QPointF(5.0, 12.0), QPointF(19.0, 12.0));
        painter.drawLine(QPointF(13.0, 6.0), QPointF(19.0, 12.0));
        painter.drawLine(QPointF(13.0, 18.0), QPointF(19.0, 12.0));
        break;
    case UiIcon::Sort:
        painter.drawLine(QPointF(8.5, 19.0), QPointF(8.5, 5.0));
        painter.drawLine(QPointF(5.5, 8.0), QPointF(8.5, 5.0));
        painter.drawLine(QPointF(11.5, 8.0), QPointF(8.5, 5.0));
        painter.drawLine(QPointF(15.5, 5.0), QPointF(15.5, 19.0));
        painter.drawLine(QPointF(12.5, 16.0), QPointF(15.5, 19.0));
        painter.drawLine(QPointF(18.5, 16.0), QPointF(15.5, 19.0));
        break;
    case UiIcon::Locate:
        painter.drawEllipse(QPointF(12.0, 12.0), 6.5, 6.5);
        painter.drawEllipse(QPointF(12.0, 12.0), 1.8, 1.8);
        painter.drawLine(QPointF(12.0, 3.0), QPointF(12.0, 5.5));
        painter.drawLine(QPointF(12.0, 18.5), QPointF(12.0, 21.0));
        painter.drawLine(QPointF(3.0, 12.0), QPointF(5.5, 12.0));
        painter.drawLine(QPointF(18.5, 12.0), QPointF(21.0, 12.0));
        break;
    case UiIcon::Outline:
        painter.drawLine(QPointF(4.5, 6.5), QPointF(19.5, 6.5));
        painter.drawLine(QPointF(8.0, 11.5), QPointF(19.5, 11.5));
        painter.drawLine(QPointF(8.0, 16.5), QPointF(16.5, 16.5));
        painter.drawEllipse(QPointF(4.8, 11.5), 0.9, 0.9);
        painter.drawEllipse(QPointF(4.8, 16.5), 0.9, 0.9);
        break;
    case UiIcon::Backlink:
        painter.drawRoundedRect(QRectF(4.0, 4.5, 11.0, 15.0), 2, 2);
        painter.drawLine(QPointF(20.5, 12.0), QPointF(10.5, 12.0));
        painter.drawLine(QPointF(13.8, 8.8), QPointF(10.5, 12.0));
        painter.drawLine(QPointF(13.8, 15.2), QPointF(10.5, 12.0));
        break;
    case UiIcon::OutgoingLink:
        painter.drawRoundedRect(QRectF(4.0, 4.5, 11.0, 15.0), 2, 2);
        painter.drawLine(QPointF(10.5, 12.0), QPointF(20.5, 12.0));
        painter.drawLine(QPointF(17.2, 8.8), QPointF(20.5, 12.0));
        painter.drawLine(QPointF(17.2, 15.2), QPointF(20.5, 12.0));
        break;
    case UiIcon::Calendar:
        painter.drawRoundedRect(QRectF(3.5, 5.0, 17.0, 15.5), 2.2, 2.2);
        painter.drawLine(QPointF(3.5, 9.5), QPointF(20.5, 9.5));
        painter.drawLine(QPointF(8.0, 3.2), QPointF(8.0, 6.6));
        painter.drawLine(QPointF(16.0, 3.2), QPointF(16.0, 6.6));
        painter.drawLine(QPointF(7.5, 13.5), QPointF(9.0, 13.5));
        painter.drawLine(QPointF(11.3, 13.5), QPointF(12.8, 13.5));
        painter.drawLine(QPointF(15.0, 13.5), QPointF(16.5, 13.5));
        painter.drawLine(QPointF(7.5, 17.0), QPointF(9.0, 17.0));
        painter.drawLine(QPointF(11.3, 17.0), QPointF(12.8, 17.0));
        break;
    case UiIcon::ExpandAll:
        painter.drawLine(QPointF(7.5, 9.5), QPointF(12.0, 5.0));
        painter.drawLine(QPointF(12.0, 5.0), QPointF(16.5, 9.5));
        painter.drawLine(QPointF(7.5, 14.5), QPointF(12.0, 19.0));
        painter.drawLine(QPointF(12.0, 19.0), QPointF(16.5, 14.5));
        break;
    case UiIcon::CollapseAll:
        painter.drawLine(QPointF(7.5, 5.5), QPointF(12.0, 10.0));
        painter.drawLine(QPointF(12.0, 10.0), QPointF(16.5, 5.5));
        painter.drawLine(QPointF(7.5, 18.5), QPointF(12.0, 14.0));
        painter.drawLine(QPointF(12.0, 14.0), QPointF(16.5, 18.5));
        break;
    case UiIcon::SidebarLeft:
        painter.drawRoundedRect(QRectF(3.5, 4.5, 17.0, 15.0), 2.2, 2.2);
        painter.drawLine(QPointF(9.2, 4.5), QPointF(9.2, 19.5));
        break;
    case UiIcon::SidebarRight:
        painter.drawRoundedRect(QRectF(3.5, 4.5, 17.0, 15.0), 2.2, 2.2);
        painter.drawLine(QPointF(14.8, 4.5), QPointF(14.8, 19.5));
        break;
    case UiIcon::Pin:
        painter.drawLine(QPointF(9.0, 5.0), QPointF(15.0, 5.0));
        painter.drawLine(QPointF(10.0, 5.0), QPointF(9.0, 12.0));
        painter.drawLine(QPointF(14.0, 5.0), QPointF(15.0, 12.0));
        painter.drawLine(QPointF(7.0, 12.0), QPointF(17.0, 12.0));
        painter.drawLine(QPointF(12.0, 12.0), QPointF(12.0, 20.0));
        break;
    case UiIcon::Help:
        painter.drawEllipse(QPointF(12.0, 12.0), 8.5, 8.5);
        painter.drawArc(QRectF(9.2, 7.4, 5.6, 4.8), 10 * 16, 195 * 16);
        painter.drawLine(QPointF(12.0, 12.2), QPointF(12.0, 14.0));
        painter.drawEllipse(QPointF(12.0, 16.7), 0.7, 0.7);
        break;
    case UiIcon::Command:
        painter.drawLine(QPointF(5.5, 7.5), QPointF(10.5, 12.0));
        painter.drawLine(QPointF(5.5, 16.5), QPointF(10.5, 12.0));
        painter.drawLine(QPointF(12.0, 16.5), QPointF(18.5, 16.5));
        break;
    case UiIcon::VaultSwitch:
        painter.drawLine(QPointF(8.5, 9.5), QPointF(12.0, 6.0));
        painter.drawLine(QPointF(12.0, 6.0), QPointF(15.5, 9.5));
        painter.drawLine(QPointF(8.5, 14.5), QPointF(12.0, 18.0));
        painter.drawLine(QPointF(12.0, 18.0), QPointF(15.5, 14.5));
        break;
    case UiIcon::WinMin:
        painter.drawLine(QPointF(5.5, 12.0), QPointF(18.5, 12.0));
        break;
    case UiIcon::WinMax:
        painter.drawRect(QRectF(6.0, 6.0, 12.0, 12.0));
        break;
    case UiIcon::WinRestore:
        painter.drawRect(QRectF(5.5, 8.5, 10.0, 10.0));
        painter.drawLine(QPointF(8.5, 8.5), QPointF(8.5, 5.5));
        painter.drawLine(QPointF(8.5, 5.5), QPointF(18.5, 5.5));
        painter.drawLine(QPointF(18.5, 5.5), QPointF(18.5, 15.5));
        painter.drawLine(QPointF(18.5, 15.5), QPointF(15.5, 15.5));
        break;
    }
}

class VectorIconEngine final : public QIconEngine {
public:
    VectorIconEngine(UiIcon icon, const QColor& baseColor)
        : m_icon(icon), m_base(baseColor)
    {
        const qreal lum = 0.299 * baseColor.redF() + 0.587 * baseColor.greenF() + 0.114 * baseColor.blueF();
        const bool lightBase = lum > 0.55;
        m_hover = lightBase ? QColor(0x1f, 0x1f, 0x24) : QColor(0xe6, 0xe6, 0xea);
        m_accent = lightBase ? QColor(0x6d, 0x28, 0xd9) : QColor(0xb7, 0xa6, 0xf5);
    }

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override
    {
        const int side = qMin(rect.width(), rect.height());
        if (side <= 0) { return; }
        QColor c = m_base;
        if (mode == QIcon::Disabled) { c.setAlpha(100); }
        else if (mode == QIcon::Selected && state == QIcon::On) { c = m_accent; }
        else if (mode == QIcon::Active || state == QIcon::On) { c = m_hover; }

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->translate(rect.left() + (rect.width() - side) * 0.5,
                           rect.top() + (rect.height() - side) * 0.5);
        painter->scale(side / 24.0, side / 24.0);
        QPen pen(c, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        painter->setPen(pen);
        painter->setBrush(Qt::NoBrush);
        paintGeometry(*painter, m_icon);
        painter->restore();
    }

    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override
    {
        const qreal dpr = qGuiApp ? qMax<qreal>(1.0, qGuiApp->devicePixelRatio()) : 2.0;
        QPixmap pm(qRound(size.width() * dpr), qRound(size.height() * dpr));
        pm.fill(Qt::transparent);
        pm.setDevicePixelRatio(dpr);
        QPainter p(&pm);
        paint(&p, QRect(QPoint(0, 0), size), mode, state);
        return pm;
    }

    QIconEngine* clone() const override { return new VectorIconEngine(*this); }

private:
    UiIcon m_icon;
    QColor m_base;
    QColor m_hover;
    QColor m_accent;
};

} // namespace

QIcon makeIcon(UiIcon icon, const QColor& color)
{
    return QIcon(new VectorIconEngine(icon, color));
}

} // namespace miniobsidian
