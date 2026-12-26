#include "bit_editor.h"
#include "calculator_style.h"
#include "programmer_engine.h"
#include "record_text.h"

#include <QAbstractButton>
#include <QGridLayout>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace {
class BitButton final : public QAbstractButton
{
public:
    BitButton(int index, bool sign, QWidget *parent)
        : QAbstractButton(parent), m_index(index), m_sign(sign)
    {
        const auto name = sign ? QStringLiteral("第 %1 位，符号位").arg(index) : QStringLiteral("第 %1 位").arg(index);
        setObjectName(QStringLiteral("bit%1").arg(index));
        setAccessibleName(name);
        setToolTip(name + QStringLiteral(" · 0x") + QString::number(quint64(1) << index, 16).toUpper());
        setCursor(Qt::PointingHandCursor);
        setCheckable(true);
        setFocusPolicy(index == 0 ? Qt::StrongFocus : Qt::ClickFocus);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
    QSize sizeHint() const override
    {
        const auto fm = fontMetrics();
        return QSize(qMax(30, fm.horizontalAdvance(QStringLiteral("00")) + 8), qMax(54, 2 * fm.height() + 14));
    }
protected:
    void paintEvent(QPaintEvent *) override
    {
        using CalculatorStyle::blend;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const auto surface = CalculatorStyle::surfacePalette(this);
        const auto base = surface.color(QPalette::Base);
        const auto text = surface.color(QPalette::Text);
        const bool dark = base.lightness() < 128;
        const auto color = m_sign ? QColor(dark ? "#ffc677" : "#ab570d") : surface.color(QPalette::Highlight);
        const auto fill = dark ? blend(color, Qt::white, 28) : color.darker(120);
        const auto area = rect().adjusted(1, fontMetrics().height() + 2, -1, -1);
        p.setBrush(isChecked() ? fill : blend(base, text, underMouse() ? 13 : 6));
        p.setPen(QPen(hasFocus() ? text : (underMouse() || m_sign) ? fill : blend(base, text, 14), hasFocus() ? 2 : 1));
        p.drawRoundedRect(area, 6, 6);
        QFont big(font());
        big.setBold(true);
        big.setPixelSize(qMax(15, fontMetrics().height()));
        p.setFont(big);
        p.setPen(isChecked() ? (fill.lightness() >= 145 ? QColor("#101b2a") : Qt::white)
                             : blend(base, text, 70));
        p.drawText(area, Qt::AlignCenter, isChecked() ? QStringLiteral("1") : QStringLiteral("0"));
        QFont small(font());
        small.setPixelSize(qMax(10, fontMetrics().height() * 2 / 3));
        p.setFont(small);
        p.setPen(m_sign ? color : blend(base, text, 66));
        p.drawText(QRect(0, 0, width(), area.y() - 2), Qt::AlignCenter, QString::number(m_index));
    }
private:
    int m_index;
    bool m_sign;
};
}

BitEditor::BitEditor(ProgrammerConfig config, const ProgrammerValue &answer, const QString &input, QWidget *parent)
    : ToolDialog(CalculatorTool::Bits, QStringLiteral("%1 位 · %2   高位在前，最低位为 0。方向键选择，空格切换。")
        .arg(config.bitWidth).arg(config.isSigned ? QStringLiteral("有符号") : QStringLiteral("无符号")), parent),
      m_config(config), m_answer(answer)
{
    setObjectName(QStringLiteral("bitEditorDialog"));
    auto *source = new QHBoxLayout;
    m_input = new QLineEdit(this);
    m_input->setObjectName(QStringLiteral("bitExpression"));
    m_input->setAccessibleName(QStringLiteral("载入整数或表达式"));
    m_input->setPlaceholderText(QStringLiteral("整数或表达式，例如 0xFF & 0xA5"));
    m_input->setMaxLength(qMax(4097, input.size()));
    m_input->setText(input);
    m_input->installEventFilter(this);
    source->addWidget(m_input, 1);
    auto *load = button(QStringLiteral("载入"), QStringLiteral("loadBits"), this);
    load->setToolTip(QStringLiteral("按当前位宽和类型读取上方表达式，使用原整数 ans，不新增记录"));
    connect(load, &QPushButton::clicked, this, &BitEditor::loadInput);
    connect(m_input, &QLineEdit::returnPressed, this, &BitEditor::loadInput);
    source->addWidget(load);
    m_content->addLayout(source);

    auto *pattern = new QFrame(this);
    pattern->setObjectName(QStringLiteral("toolCard"));
    auto *layout = new QVBoxLayout(pattern);
    layout->setContentsMargins(14, 12, 14, 12);
    layout->setSpacing(8);
    m_count = label(QString(), QStringLiteral("bitSummary"), pattern);
    layout->addWidget(m_count);
    m_grid = new QGridLayout;
    m_grid->setHorizontalSpacing(4);
    m_grid->setVerticalSpacing(3);
    layout->addLayout(m_grid);
    for (int i = 0; i < config.bitWidth; ++i)
    {
        auto *bit = new BitButton(i, i == config.bitWidth - 1 && config.isSigned, pattern);
        m_bits.append(bit);
        bit->installEventFilter(this);
        connect(bit, &QAbstractButton::clicked, this, [this, i]() { editBits(m_value.bits() ^ (quint64(1) << i)); });
        if (i % 4 == 0)
        {
            auto *nibble = label(QString(), QStringLiteral("nibbleHex"), pattern);
            nibble->setAlignment(Qt::AlignCenter);
            m_nibbles.append(nibble);
        }
    }
    arrange();

    auto *controls = new ButtonFlowLayout;
    controls->setSpacing(6);
    layout->addSpacing(3);
    layout->addLayout(controls);
    const auto action = [this, pattern, controls](const QString &name, const QString &title, auto apply) {
        auto *item = button(title, name, pattern);
        item->setProperty("compact", true);
        controls->addWidget(item);
        connect(item, &QPushButton::clicked, this, apply);
    };
    action(QStringLiteral("bitsFromAnswer"), QStringLiteral("取 ans"), [this]() { loadAnswer(); });
    action(QStringLiteral("bitsClear"), QStringLiteral("全 0"), [this]() { editBits(0); });
    action(QStringLiteral("bitsFill"), QStringLiteral("全 1"), [this]() {
        editBits(~quint64(0) >> (64 - m_config.bitWidth));
    });
    action(QStringLiteral("bitsNot"), QStringLiteral("取反"), [this]() {
        editBits(~m_value.bits() & (~quint64(0) >> (64 - m_config.bitWidth)));
    });
    action(QStringLiteral("bitsLeft"), QStringLiteral("左移"), [this]() { shift(IntegerBinary::LeftShift); });
    action(QStringLiteral("bitsRight"), QStringLiteral("右移"), [this]() { shift(IntegerBinary::RightShift); });
    if (config.isSigned)
        action(QStringLiteral("bitsLogicalRight"), QStringLiteral("逻辑右移"), [this]() { shift(IntegerBinary::LogicalRightShift); });
    m_content->addWidget(pattern);

    auto *readouts = new QFrame(this);
    readouts->setObjectName(QStringLiteral("toolCard"));
    auto *rows = new QGridLayout(readouts);
    rows->setContentsMargins(14, 10, 14, 10);
    rows->setHorizontalSpacing(12);
    rows->setVerticalSpacing(4);
    rows->setColumnStretch(1, 1);
    for (const QString &name : QStringList{"DEC", "HEX", "OCT", "BIN"})
    {
        const int i = m_readouts.size();
        auto *output = new RecordText(QString(), readouts);
        output->setObjectName(QStringLiteral("bit") + name);
        output->setAccessibleName(name);
        output->setProperty("readout", true);
        output->setWordWrapMode(QTextOption::WrapAnywhere);
        m_readouts.append(output);
        rows->addWidget(label(name, QStringLiteral("radixLabel"), readouts), i, 0);
        rows->addWidget(output, i, 1);
        auto *copy = button(QStringLiteral("复制"), QStringLiteral("copyBits") + name, readouts);
        copy->setAccessibleName(QStringLiteral("复制 ") + name);
        copy->setProperty("compact", true);
        copy->setProperty("role", QStringLiteral("quiet"));
        connect(copy, &QPushButton::clicked, this, [this, output, name]() {
            copyText(output->toPlainText().remove(QLatin1Char(' ')), QStringLiteral("已复制 ") + name);
        });
        rows->addWidget(copy, i, 2);
    }
    m_content->addWidget(readouts);
    m_content->addStretch();
    m_insert->setText(QStringLiteral("插入 HEX"));
    m_insert->setToolTip(QStringLiteral("插入当前位模式，不附带回绕来源，不提交计算"));
    connect(m_insert, &QPushButton::clicked, this, [this]() { finishEdit(m_value.hexText()); });
    m_actions->addWidget(m_insert);
    editBits(0);
    loadAnswer();
    m_input->setFocus();
    m_input->selectAll();
}

void BitEditor::resizeEvent(QResizeEvent *event)
{
    ToolDialog::resizeEvent(event);
    if (m_grid) arrange();
}

void BitEditor::arrange()
{
    const int cell = m_bits.first()->sizeHint().width() + 7;
    int columns = 16;
    while (columns > 4 && (width() - 90 < cell * columns || m_config.bitWidth < columns)) columns /= 2;
    if (columns == m_columns) return;
    m_columns = columns;
    while (m_grid->count()) delete m_grid->takeAt(0);
    for (int i = 0; i < m_bits.size(); ++i)
    {
        const int row = 2 * (i / columns);
        const int col = i % columns + (i % columns) / 4;
        m_grid->addWidget(m_bits.at(m_bits.size() - i - 1), row, col);
        if (i % 4 == 0)
        {
            m_grid->addWidget(m_nibbles.at(m_nibbles.size() - i / 4 - 1), row + 1, col, 1, 4);
            if (col) m_grid->addItem(new QSpacerItem(5, 0), row, col - 1);
        }
    }
}

bool BitEditor::eventFilter(QObject *object, QEvent *event)
{
    if (object == m_input && event->type() == QEvent::InputMethod)
        m_composing = !static_cast<QInputMethodEvent *>(event)->preeditString().isEmpty();
    if (object != m_input && event->type() == QEvent::KeyPress)
    {
        const int i = m_bits.indexOf(qobject_cast<QAbstractButton *>(object));
        if (i < 0) return false;
        const int key = static_cast<QKeyEvent *>(event)->key();
        int next = i;
        if (key == Qt::Key_Left) ++next;
        else if (key == Qt::Key_Right) --next;
        else if (key == Qt::Key_Up) next += m_columns;
        else if (key == Qt::Key_Down) next -= m_columns;
        else if (key == Qt::Key_Home) next = m_bits.size() - 1;
        else if (key == Qt::Key_End) next = 0;
        else return false;
        if (next >= 0 && next < m_bits.size())
        {
            m_bits.at(next)->setFocus(Qt::OtherFocusReason);
            m_scroll->ensureWidgetVisible(m_bits.at(next));
        }
        return true;
    }
    return ToolDialog::eventFilter(object, event);
}

void BitEditor::loadAnswer()
{
    if (m_answer.converted(m_config, m_value) != ProgrammerError::None)
    {
        showFeedback(QStringLiteral("整数 ans 超出当前范围，位模式保持不变"), true);
        return;
    }
    refresh();
    showFeedback(QStringLiteral("已取整数 ans。可修改各位，或载入输入框中的算式。"));
}

void BitEditor::loadInput()
{
    if (m_composing) return;
    const auto result = ProgrammerEngine::evaluate(m_input->text(), m_config, m_answer);
    if (!result.ok)
    {
        showFeedback(result.text.left(120) + QStringLiteral("，位模式保持不变"), true);
        m_input->setFocus();
        m_input->setSelection(result.errorPosition, result.errorLength);
        return;
    }
    m_value = result.value;
    refresh();
    showFeedback(QStringLiteral("已载入算式结果，未写入历史"));
}

void BitEditor::editBits(quint64 bits)
{
    ProgrammerValue::fromBits(bits, m_config, m_value);
    showFeedback(QString());
    refresh();
}

void BitEditor::shift(IntegerBinary operation)
{
    ProgrammerValue one;
    ProgrammerValue::fromBits(1, m_config, one);
    ProgrammerValue::operate(operation, m_value, one, m_value);
    showFeedback(QString());
    refresh();
}

void BitEditor::refresh()
{
    int ones = 0;
    for (int i = 0; i < m_bits.size(); ++i)
    {
        const bool on = (m_value.bits() >> i) & 1;
        m_bits.at(i)->setChecked(on);
        if (on) ++ones;
        if (i % 4 == 0)
            m_nibbles.at(i / 4)->setText(QString::number((m_value.bits() >> i) & 15, 16).toUpper());
    }
    QString summary = QStringLiteral("置位 %1 / %2  ·  零位 %3").arg(ones).arg(m_config.bitWidth).arg(m_config.bitWidth - ones);
    if (m_value.sources()) summary += QStringLiteral("  ·  ") + m_value.sourceText();
    m_count->setText(summary);
    m_readouts.at(0)->setPlainText(m_value.text());
    m_readouts.at(1)->setPlainText(m_value.hexText());
    m_readouts.at(2)->setPlainText(m_value.octalText());
    m_readouts.at(3)->setPlainText(QStringLiteral("0b") + m_value.binaryText());
}
