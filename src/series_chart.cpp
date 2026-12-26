#include "series_chart.h"
#include "calculator_style.h"
#include "decimal_value.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <cmath>

namespace {
int order(const DecimalValue &value)
{
    return value.isZero() ? DecimalValue::minimumAdjustedExponent - 1
                          : value.exponent() + value.coefficient().size() - 1;
}

// 只把相对高度转给绘图器。按同一数量级平移指数，避免 1e999 溢出或 1e-999 下溢。
// 数值很接近时先做十进制减法，否则相邻的长整数会在转换为像素前重合。
DecimalValue scaled(const DecimalValue &value, int exponent)
{
    if (value.isZero() || order(value) - exponent < -60) return {};
    const QString text = QString::fromLatin1(value.coefficient()) + QLatin1Char('e')
        + QString::number(value.exponent() - exponent);
    DecimalValue result;
    DecimalValue::parse(text, result);
    return value.isNegative() ? result.negated() : result;
}

double magnitude(const DecimalValue &value)
{
    const auto digits = value.coefficient().left(15);
    const double scale = std::pow(10.0, value.exponent() + value.coefficient().size() - digits.size());
    return (value.isNegative() ? -1 : 1) * digits.toDouble() * scale;
}

double difference(const DecimalValue &a, const DecimalValue &b)
{
    DecimalValue delta;
    if (DecimalValue::subtract(a, b, delta) == DecimalError::None) return magnitude(delta);
    return magnitude(a) - magnitude(b);
}
}

SeriesChart::SeriesChart(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("seriesChart"));
    setAccessibleName(QStringLiteral("按输入顺序显示走势，左右键选择数据点"));
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMinimumHeight(qMax(148, fontMetrics().height() * 7));
    setCursor(Qt::CrossCursor);
}

void SeriesChart::setValues(const QStringList &values)
{
    m_values = values;
    m_index = -1;
    m_minimum.clear();
    m_maximum.clear();
    m_heights.fill(-1, values.size());
    QVector<DecimalValue> samples(values.size());
    int low = -1, high = -1;
    for (int i = 0; i < values.size(); ++i)
    {
        if (DecimalValue::parse(values.at(i), samples[i]) != DecimalError::None) continue;
        if (low < 0 || DecimalValue::compare(samples.at(i), samples.at(low)) < 0) low = i;
        if (high < 0 || DecimalValue::compare(samples.at(i), samples.at(high)) > 0) high = i;
        m_heights[i] = 0.5;
    }
    if (low >= 0)
    {
        m_minimum = values.at(low);
        m_maximum = values.at(high);
        const int exponent = qMax(order(samples.at(low)), order(samples.at(high)));
        const auto bottom = scaled(samples.at(low), exponent);
        const double span = difference(scaled(samples.at(high), exponent), bottom);
        if (span > 0)
            for (int i = 0; i < samples.size(); ++i)
                if (m_heights.at(i) >= 0)
                    m_heights[i] = qBound(0.0, difference(scaled(samples.at(i), exponent), bottom) / span, 1.0);
    }
    setIndex(values.isEmpty() ? -1 : 0);
    update();
}

void SeriesChart::setIndex(int index)
{
    m_index = index >= 0 && index < m_values.size() ? index : -1;
    setAccessibleDescription(m_index < 0 ? QString() : QStringLiteral("第 %1 项，%2")
        .arg(m_index + 1).arg(m_values.at(m_index).isEmpty() ? QStringLiteral("无法计算") : m_values.at(m_index)));
    update();
}

QRectF SeriesChart::plotArea() const
{
    const int vertical = fontMetrics().height() + 8;
    return QRectF(rect()).adjusted(15, vertical, -15, -vertical);
}

void SeriesChart::selectAt(int x)
{
    const auto area = plotArea();
    if (m_values.isEmpty() || area.width() <= 0) return;
    const int last = m_values.size() - 1;
    const int nearest = qBound(0, qRound((x - area.left()) * last / area.width()), last);
    setIndex(nearest);
    emit selected(nearest);
}

void SeriesChart::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) selectAt(event->pos().x());
    else QWidget::mousePressEvent(event);
}

void SeriesChart::mouseMoveEvent(QMouseEvent *event)
{
    if (event->buttons() & Qt::LeftButton) selectAt(event->pos().x());
}

void SeriesChart::keyPressEvent(QKeyEvent *event)
{
    if (m_index >= 0)
    {
        int target = m_index;
        if (event->key() == Qt::Key_Left) --target;
        else if (event->key() == Qt::Key_Right) ++target;
        else if (event->key() == Qt::Key_Home) target = 0;
        else if (event->key() == Qt::Key_End) target = m_values.size() - 1;
        else return QWidget::keyPressEvent(event);
        setIndex(qBound(0, target, m_values.size() - 1));
        emit selected(m_index);
        return;
    }
    QWidget::keyPressEvent(event);
}

void SeriesChart::paintEvent(QPaintEvent *)
{
    using CalculatorStyle::blend;
    const auto surface = CalculatorStyle::surfacePalette(this);
    const auto base = surface.color(QPalette::Base);
    const auto ink = surface.color(QPalette::Text);
    const auto accent = surface.color(QPalette::Highlight);
    const bool dark = base.lightness() < 128;
    const auto teal = QColor(dark ? "#5fe2c6" : "#008675");
    const auto blue = dark ? blend(accent, Qt::white, 32) : accent.darker(115);
    const auto red = QColor(dark ? "#ff9d96" : "#bd413f");
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const auto area = plotArea();
    if (!area.isValid()) return;
    p.setPen(hasFocus() ? blue : blend(base, ink, 10));
    p.setBrush(blend(base, accent, dark ? 9 : 3));
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);
    p.setPen(QPen(blend(base, ink, 15), 1, Qt::DashLine));
    for (int i = 0; i <= 4; ++i)
    {
        const qreal y = area.top() + area.height() * i / 4;
        p.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
    }
    if (m_values.isEmpty()) return;
    QLinearGradient line(area.topLeft(), area.topRight());
    line.setColorAt(0, blue);
    line.setColorAt(1, teal);
    QLinearGradient fill(area.topLeft(), area.bottomLeft());
    QColor top = accent, bottom = accent;
    top.setAlpha(dark ? 112 : 62);
    bottom.setAlpha(3);
    fill.setColorAt(0, top);
    fill.setColorAt(1, bottom);
    const int count = m_values.size();
    const auto point = [&](int i) {
        const qreal x = count == 1 ? area.center().x() : area.left() + area.width() * i / (count - 1);
        return QPointF(x, area.bottom() - area.height() * m_heights.at(i));
    };
    for (int i = 0; i < count;)
    {
        if (m_heights.at(i) < 0)
        {
            const qreal x = point(i++).x();
            const qreal y = area.center().y();
            p.setPen(QPen(red, 2, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(x - 3, y - 3), QPointF(x + 3, y + 3));
            p.drawLine(QPointF(x - 3, y + 3), QPointF(x + 3, y - 3));
            continue;
        }
        const int start = i;
        QPainterPath path(point(i++));
        while (i < count && m_heights.at(i) >= 0) path.lineTo(point(i++));
        QPainterPath shade(path);
        shade.lineTo(point(i - 1).x(), area.bottom());
        shade.lineTo(point(start).x(), area.bottom());
        p.fillPath(shade, fill);
        p.strokePath(path, QPen(QBrush(line), 2.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        if (count <= 32 || i - start == 1)
        {
            p.setBrush(base);
            p.setPen(QPen(QBrush(line), 2));
            for (int j = start; j < i; ++j) p.drawEllipse(point(j), 3, 3);
        }
    }
    if (m_index >= 0)
    {
        QPointF at = point(m_index);
        const bool failed = m_heights.at(m_index) < 0;
        if (failed) at.setY(area.center().y());
        const auto color = failed ? red : blue;
        p.setPen(QPen(color, 1, Qt::DashLine));
        p.drawLine(QPointF(at.x(), area.top()), QPointF(at.x(), area.bottom()));
        p.setPen(QPen(base, 2));
        p.setBrush(color);
        p.drawEllipse(at, 6, 6);
    }
    p.setPen(blend(base, ink, 75));
    const auto drawGuide = [&](const QString &text, int y, Qt::Alignment alignment) {
        const QRect row(12, y, width() - 24, fontMetrics().height() + 2);
        p.drawText(row, alignment | Qt::AlignVCenter, fontMetrics().elidedText(text, Qt::ElideMiddle, row.width()));
    };
    const bool flat = !m_minimum.isEmpty() && m_minimum == m_maximum;
    if (!m_maximum.isEmpty()) drawGuide(flat ? m_maximum : QStringLiteral("最高  ") + m_maximum, 2, Qt::AlignLeft);
    if (!m_minimum.isEmpty() && !flat)
        drawGuide(QStringLiteral("最低  ") + m_minimum, height() - fontMetrics().height() - 4, Qt::AlignLeft);
}
