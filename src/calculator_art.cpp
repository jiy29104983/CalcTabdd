#include "calculator_art.h"
#include "calculator_style.h"

#include <QPainter>
#include <QPainterPath>

namespace {
QColor accent(const QPalette &pal)
{
    const auto color = pal.color(QPalette::Highlight);
    return pal.color(QPalette::Window).lightness() < 128
        ? CalculatorStyle::blend(color, Qt::white, 35) : color.darker(112);
}

void glyph(QPainter &p, CalculatorTool tool, const QColor &ink)
{
    p.setPen(QPen(ink, 1.85, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (tool == CalculatorTool::History)
    {
        p.drawEllipse(QRectF(3, 3, 13.5, 13.5));
        p.drawLine(15, 15, 21, 21);
    }
    else if (tool == CalculatorTool::Statistics)
    {
        p.drawLine(3, 20, 21, 20);
        p.drawLine(5, 15, 5, 11);
        p.drawLine(12, 15, 12, 4);
        p.drawLine(19, 15, 19, 8);
    }
    else if (tool == CalculatorTool::Trial)
    {
        p.drawLine(3, 5, 9, 5);
        p.drawLine(3, 12, 8, 12);
        p.drawLine(3, 19, 9, 19);
        p.drawLine(13, 12, 21, 12);
        p.drawLine(17, 8, 21, 12);
        p.drawLine(17, 16, 21, 12);
    }
    else
    {
        for (int x : {4, 13})
            for (int y : {4, 13})
            {
                p.setBrush(x == y ? QBrush(ink) : Qt::NoBrush);
                p.drawRoundedRect(QRectF(x, y, 6, 6), 1.25, 1.25);
            }
    }
}
}

QString CalculatorArt::title(CalculatorTool tool)
{
    switch (tool)
    {
    case CalculatorTool::Statistics: return QStringLiteral("数据分析");
    case CalculatorTool::Trial: return QStringLiteral("批量代入");
    case CalculatorTool::Bits: return QStringLiteral("位编辑器");
    case CalculatorTool::History: return QStringLiteral("查找记录");
    }
    return {};
}

QIcon CalculatorArt::icon(CalculatorTool tool, const QPalette &palette)
{
    QPixmap pixmap(72, 72);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(3, 3);
    glyph(p, tool, accent(palette));
    p.end();
    return QIcon(pixmap);
}

QIcon CalculatorArt::commandIcon(Command command, const QPalette &palette)
{
    QPixmap image(72, 72);
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(3, 3);
    const auto muted = CalculatorStyle::blend(palette.color(QPalette::Window), palette.color(QPalette::Text), 76);
    p.setPen(QPen(muted, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    switch (command)
    {
    case Command::Export:
        p.drawLine(12, 3, 12, 15);
        p.drawLine(7, 10, 12, 15);
        p.drawLine(17, 10, 12, 15);
        p.drawLine(4, 15, 4, 20);
        p.drawLine(20, 15, 20, 20);
        p.drawLine(4, 20, 20, 20);
        break;
    case Command::Session:
    {
        QPainterPath path;
        path.moveTo(3, 19);
        path.lineTo(3, 6);
        path.quadTo(3, 4, 5, 4);
        path.lineTo(10, 4);
        path.lineTo(12, 7);
        path.lineTo(19, 7);
        path.quadTo(21, 7, 21, 9);
        path.lineTo(21, 18);
        path.quadTo(21, 20, 19, 20);
        path.lineTo(4, 20);
        path.closeSubpath();
        p.drawPath(path);
        p.drawLine(4, 10, 20, 10);
        break;
    }
    case Command::Clear:
        p.drawLine(3, 6, 21, 6);
        p.drawLine(9, 3, 15, 3);
        p.drawLine(5, 6, 6, 20);
        p.drawLine(6, 20, 18, 20);
        p.drawLine(18, 20, 19, 6);
        p.drawLine(10, 10, 10, 16);
        p.drawLine(14, 10, 14, 16);
        break;
    case Command::Help:
    {
        p.drawEllipse(QRectF(2.5, 2.5, 19, 19));
        QPainterPath path;
        path.moveTo(9, 9);
        path.cubicTo(9, 5, 16, 5, 15, 10);
        path.cubicTo(15, 12, 12, 11.5, 12, 14);
        p.drawPath(path);
        p.drawPoint(12, 17);
        break;
    }
    }
    p.end();
    return QIcon(image);
}

void CalculatorArt::drawMark(QPainter &p, QRectF area, const QPalette &palette)
{
    p.save();
    p.translate(area.topLeft());
    p.scale(area.width() / 32, area.height() / 32);
    p.setRenderHint(QPainter::Antialiasing);
    QLinearGradient gradient(1, 1, 28, 32);
    gradient.setColorAt(0, CalculatorStyle::blend(palette.color(QPalette::Highlight), QColor("#14b8a6"), 60));
    gradient.setColorAt(1, palette.color(QPalette::Highlight).darker(122));
    p.setPen(Qt::NoPen);
    p.setBrush(gradient);
    p.drawRoundedRect(QRectF(0, 0, 32, 32), 9, 9);
    p.setPen(QPen(Qt::white, 2.4, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(8, 11, 15, 11);
    p.drawLine(QPointF(11.5, 7.5), QPointF(11.5, 14.5));
    p.drawLine(17, 18, 24, 18);
    p.drawLine(17, 23, 24, 23);
    p.restore();
}

ToolIllustration::ToolIllustration(QWidget *parent) : QWidget(parent)
{
    setMinimumHeight(100);
    setMaximumHeight(142);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
}

void ToolIllustration::setTool(CalculatorTool tool)
{
    m_tool = tool;
    update();
}

void ToolIllustration::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const auto pal = CalculatorStyle::surfacePalette(this);
    const bool dark = pal.color(QPalette::Window).lightness() < 128;
    const auto blue = accent(pal);
    const auto teal = QColor(dark ? "#5fe2c6" : "#009787");
    const auto paper = CalculatorStyle::blend(pal.color(QPalette::Window), Qt::white, dark ? 5 : 95);
    const auto scale = qMin(width() / 360.0, height() / 132.0);
    p.translate(width() * 0.5, height() * 0.5);
    p.scale(scale, scale);

    for (int x = -10; x <= 10; ++x)
        for (int y = -3; y <= 3; ++y)
        {
            auto ink = blue;
            ink.setAlpha(qMax(0, 72 - x * x / 2 - y * y * 5));
            p.setPen(QPen(ink, 2.4, Qt::SolidLine, Qt::RoundCap));
            p.drawPoint(x * 16, y * 16);
        }
    p.setPen(QPen(teal, 2.25, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(-121, 6, -111, 6);
    p.drawLine(-116, 1, -116, 11);
    p.drawEllipse(QPointF(104, -19), 4, 4);
    p.setPen(QPen(blue, 2.25, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(123, 18, 131, 18);
    p.drawLine(123, 23, 131, 23);
    p.drawEllipse(QPointF(-85, -40), 3, 3);

    const QRectF card(-74, -42, 148, 84);
    p.save();
    p.rotate(-9);
    auto tint = teal;
    tint.setAlpha(dark ? 60 : 44);
    p.setPen(Qt::NoPen);
    p.setBrush(tint);
    p.drawRoundedRect(card.adjusted(-4, 2, 0, 2), 14, 14);
    p.restore();
    p.setBrush(paper);
    p.setPen(QPen(CalculatorStyle::blend(paper, blue, 38), 1.5));
    p.drawRoundedRect(card, 13, 13);
    QLinearGradient gradient(-55, 0, 54, 0);
    gradient.setColorAt(0, blue);
    gradient.setColorAt(1, teal);
    if (m_tool == CalculatorTool::Bits)
    {
        p.setPen(Qt::NoPen);
        for (int row = 0; row < 2; ++row)
            for (int col = 0; col < 6; ++col)
            {
                const bool on = (0xa35 >> (row * 6 + col)) & 1;
                p.setBrush(on ? QBrush(gradient) : QBrush(CalculatorStyle::blend(paper, blue, 14)));
                p.drawRoundedRect(QRectF(-57 + col * 20, -20 + 23 * row, 15, 17), 4, 4);
            }
    }
    else
    {
        QPainterPath line;
        line.moveTo(-54, 16);
        if (m_tool == CalculatorTool::Statistics)
        {
            line.lineTo(-29, -8);
            line.lineTo(-3, 5);
            line.lineTo(27, -19);
            line.lineTo(54, -7);
        }
        else line.cubicTo(-10, 27, 4, -39, 54, -16);
        QPainterPath area(line);
        area.lineTo(54, 26);
        area.lineTo(-54, 26);
        QLinearGradient fade(0, -20, 0, 26);
        tint = blue;
        tint.setAlpha(75);
        fade.setColorAt(0, tint);
        tint.setAlpha(0);
        fade.setColorAt(1, tint);
        p.fillPath(area, fade);
        p.strokePath(line, QPen(QBrush(gradient), 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setPen(QPen(QBrush(gradient), 2.5));
        p.setBrush(paper);
        for (int i = 0; i < 5; ++i)
        {
            const QPointF at = m_tool == CalculatorTool::Statistics
                ? QPointF(line.elementAt(i)) : line.pointAtPercent(i / 4.0);
            p.drawEllipse(at, 3.5, 3.5);
        }
    }
    CalculatorArt::drawMark(p, QRectF(49, 9, 44, 44), pal);
}
