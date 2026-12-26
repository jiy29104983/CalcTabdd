#pragma once

#include <QIcon>
#include <QWidget>

enum class CalculatorTool { Statistics, Trial, Bits, History };

namespace CalculatorArt {
enum class Command { Export, Session, Clear, Help };
QString title(CalculatorTool tool);
QIcon icon(CalculatorTool tool, const QPalette &palette);
QIcon commandIcon(Command command, const QPalette &palette);
void drawMark(QPainter &painter, QRectF area, const QPalette &palette);
}

// 空白页的矢量插画，按可用区域和窗口配色绘制。
class ToolIllustration final : public QWidget
{
public:
    explicit ToolIllustration(QWidget *parent);
    void setTool(CalculatorTool tool);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    CalculatorTool m_tool = CalculatorTool::Statistics;
};
