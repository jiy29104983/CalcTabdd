#include "series_dialog.h"
#include "calculation_history.h"
#include "calculator_style.h"
#include "record_text.h"
#include "series_chart.h"

#include <QAbstractButton>
#include <QBoxLayout>
#include <QComboBox>
#include <QElapsedTimer>
#include <QGridLayout>
#include <QHeaderView>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>

class StatisticButton final : public QAbstractButton
{
public:
    explicit StatisticButton(QWidget *parent) : QAbstractButton(parent)
    {
        setCursor(Qt::PointingHandCursor);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setFocusPolicy(Qt::StrongFocus);
    }
    QSize sizeHint() const override { return QSize(90, qMax(64, fontMetrics().height() * 2 + 22)); }
    void setStatistic(const NumberSeries::Statistic &item)
    {
        m_label = item.label;
        m_value = item.error.isEmpty() ? item.value.text() : item.error;
        m_error = !item.error.isEmpty();
        m_rounded = !m_error && item.value.sources();
        setAccessibleName(m_label + QStringLiteral("  ") + m_value);
        setToolTip(accessibleName() + (m_rounded ? QLatin1Char('\n') + item.value.sourceText() : QString()));
        update();
    }
    void setSelected(bool selected)
    {
        m_selected = selected;
        setAccessibleDescription(selected ? QStringLiteral("当前选择") : QString());
        update();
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
        const auto accent = surface.color(QPalette::Highlight);
        const bool dark = base.lightness() < 128;
        const auto active = dark ? blend(accent, Qt::white, 42) : accent.darker(133);
        const QColor error(dark ? "#ffafa3" : "#af3c30");
        const bool hovered = underMouse() || hasFocus();
        p.setBrush(m_selected || hovered ? blend(base, accent, m_selected ? (dark ? 22 : 10) : 6)
                                         : blend(base, text, dark ? 6 : 3));
        p.setPen(QPen(hasFocus() ? active : m_selected ? accent : blend(base, text, 12), hasFocus() ? 2 : 1));
        p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 9, 9);
        const auto color = m_error ? error : m_selected ? active : text;
        p.setPen(m_selected ? color : blend(base, text, 72));
        p.drawText(QRect(11, 6, width() - 18, height() / 2 - 6), Qt::AlignVCenter, m_label);
        if (m_selected)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            p.drawEllipse(QPointF(width() - 14, 15), 3.5, 3.5);
        }
        QFont valueFont = font();
        valueFont.setBold(!m_error);
        valueFont.setPixelSize(qMax(13, fontMetrics().height() + (m_error ? -5 : 0)));
        p.setFont(valueFont);
        p.setPen(color);
        const int available = width() - 20;
        const QString display = (m_rounded ? QStringLiteral("≈ ") : QString()) + m_value;
        p.drawText(QRect(11, height() / 2 - 3, available, height() / 2 - 3), Qt::AlignVCenter,
                   p.fontMetrics().elidedText(display, m_value.contains(QLatin1Char('e')) ? Qt::ElideMiddle
                                                                                          : Qt::ElideRight, available));
    }
private:
    QString m_label, m_value;
    bool m_selected = false;
    bool m_error = false;
    bool m_rounded = false;
};

SeriesDialog::SeriesDialog(const CalculationHistory &history, const CustomFormula &formula, const QString &parameters,
                           const SeriesDraft &draft, QWidget *parent)
    : ToolDialog(formula.name().isEmpty() ? CalculatorTool::Statistics : CalculatorTool::Trial,
                 formula.name().isEmpty() ? QStringLiteral("查看数据走势，选一个统计量带回算式。")
                                          : QStringLiteral("只改变一个参数，每组都使用同一个 ans。"),
                 parent),
      m_formula(formula), m_parameters(parameters), m_answer(history.answer())
{
    setObjectName(batch() ? QStringLiteral("trialDialog") : QStringLiteral("statisticsDialog"));
    m_runner = new QTimer(this);
    m_runner->setInterval(1);
    connect(m_runner, &QTimer::timeout, this, &SeriesDialog::runNextRows);
    connect(this, &QDialog::finished, m_runner, &QTimer::stop);
    m_columns = new QBoxLayout(QBoxLayout::LeftToRight);
    m_columns->setSpacing(14);
    m_content->addLayout(m_columns, 1);
    createInput(history, draft);
    createResults();

    m_copyTable = button(QStringLiteral("复制表格"), QStringLiteral("copySeriesTable"), this);
    m_copyTable->setToolTip(QStringLiteral("复制制表符分隔的文本，可粘贴到电子表格"));
    connect(m_copyTable, &QPushButton::clicked, this, &SeriesDialog::copyTable);
    m_actions->addWidget(m_copyTable);
    m_copy = button(QStringLiteral("复制数值"), QStringLiteral("copySeriesValue"), this);
    connect(m_copy, &QPushButton::clicked, this, [this]() {
        if (m_selected < 0) return;
        copyText(batch() ? m_rows.at(m_selected).text : m_stats.at(m_selected).value.text(),
                 QStringLiteral("已复制数值，重新输入时不保留计算来源"));
    });
    m_actions->addWidget(m_copy);
    m_insert->setText(batch() ? QStringLiteral("带回参数") : QStringLiteral("插入公式"));
    connect(m_insert, &QPushButton::clicked, this, &SeriesDialog::insert);
    m_actions->addWidget(m_insert);
    connect(m_editor, &QPlainTextEdit::textChanged, this, &SeriesDialog::invalidate);
    if (m_variable)
        connect(m_variable, &QComboBox::currentTextChanged, this, &SeriesDialog::invalidate);
    invalidate();
    m_editor->setFocus();
}

void SeriesDialog::createInput(const CalculationHistory &history, const SeriesDraft &draft)
{
    auto *input = new QFrame(this);
    input->setObjectName(QStringLiteral("toolCard"));
    auto *column = new QVBoxLayout(input);
    column->setContentsMargins(14, 14, 14, 14);
    column->setSpacing(10);
    m_columns->addWidget(input, 4);
    if (batch())
    {
        auto *formula = new RecordText(m_formula.definition(), input, 3);
        formula->setObjectName(QStringLiteral("trialFormula"));
        column->addWidget(formula);
        auto *row = new QHBoxLayout;
        row->addWidget(label(QStringLiteral("变化参数"), QStringLiteral("toolSection"), input));
        m_variable = new QComboBox(input);
        m_variable->setObjectName(QStringLiteral("trialVariable"));
        m_variable->setAccessibleName(QStringLiteral("变化参数"));
        m_variable->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        m_variable->setMinimumContentsLength(2);
        m_variable->addItems(m_formula.parameters());
        row->addWidget(m_variable, 1);
        column->addLayout(row);
        auto *fixed = new RecordText({}, input, 3);
        fixed->setObjectName(QStringLiteral("trialFixed"));
        fixed->setAccessibleName(QStringLiteral("固定参数"));
        column->addWidget(fixed);
        const auto updateFixed = [this, fixed]() {
            QStringList lines;
            if (m_parameters.size() <= NumberSeries::maximumLength)
            {
                for (const auto &line : m_formula.parameterTemplate(m_parameters).split(QLatin1Char('\n')))
                    if (line.section(QLatin1Char('='), 0, 0) != m_variable->currentText()) lines.append(line);
            }
            fixed->setPlainText(QStringLiteral("固定  ·  ") + lines.join(QStringLiteral("   ")));
            fixed->setVisible(!lines.isEmpty());
        };
        connect(m_variable, &QComboBox::currentTextChanged, this, updateFixed);
        updateFixed();
    }
    else column->addWidget(label(QStringLiteral("输入数据"), QStringLiteral("toolSection"), input));

    auto *sources = new ButtonFlowLayout;
    sources->setSpacing(5);
    column->addLayout(sources);
    const auto source = [this, input, sources](const QString &text, const QString &id) {
        auto *item = button(text, id, input);
        item->setProperty("compact", true);
        sources->addWidget(item);
        return item;
    };
    auto *example = source(QStringLiteral("示例"), QStringLiteral("fillSeriesExample"));
    connect(example, &QPushButton::clicked, this, [this]() {
        fill(batch() ? QStringLiteral("-4\n-3\n-2\n-1\n0\n1\n2\n3\n4")
                     : QStringLiteral("18.5\n24\n21\n32.5\n29\n27\n35\n42\n38\n43.5\n39\n48.5"));
    });
    if (!batch())
    {
        QStringList recent;
        const auto &records = history.records();
        for (int i = records.size() - 1; i >= 0 && recent.size() < NumberSeries::maximumCount; --i)
            if (!records.at(i).programmer && records.at(i).result.ok) recent.prepend(records.at(i).valueText());
        auto *useHistory = source(QStringLiteral("历史结果"), QStringLiteral("fillSeriesHistory"));
        useHistory->setEnabled(!recent.isEmpty());
        useHistory->setToolTip(QStringLiteral("按原顺序填入最近 256 个成功的普通／自定义结果，按新十进制数字处理"));
        connect(useHistory, &QPushButton::clicked, this, [this, recent]() {
            fill(recent.join(QLatin1Char('\n')));
            showFeedback(QStringLiteral("已按时间顺序填入最近 %1 个数学结果的数字文本，不保留原计算来源").arg(recent.size()));
        });
    }
    auto *progression = source(QStringLiteral("等差数列"), QStringLiteral("showSeriesGenerator"));
    progression->setCheckable(true);
    auto *generator = new QWidget(input);
    auto *form = new QGridLayout(generator);
    form->setContentsMargins(0, 0, 0, 0);
    form->setSpacing(6);
    const auto field = [this, form, generator](int col, const QString &name, const QString &title, const QString &value) {
        auto *edit = new QLineEdit(value, generator);
        edit->setObjectName(name);
        edit->setAccessibleName(title);
        edit->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        edit->setMaxLength(DecimalValue::maximumLiteralLength);
        form->addWidget(label(title, QStringLiteral("toolHint"), generator), 0, col);
        form->addWidget(edit, 1, col);
        form->setColumnStretch(col, 1);
        return edit;
    };
    auto *start = field(0, QStringLiteral("seriesStart"), QStringLiteral("起点"), QStringLiteral("0"));
    auto *step = field(1, QStringLiteral("seriesStep"), QStringLiteral("步长"), QStringLiteral("1"));
    auto *count = new QSpinBox(generator);
    count->setObjectName(QStringLiteral("seriesCount"));
    count->setAccessibleName(QStringLiteral("数量"));
    count->setRange(1, NumberSeries::maximumCount);
    count->setValue(11);
    form->addWidget(label(QStringLiteral("数量"), QStringLiteral("toolHint"), generator), 0, 2);
    form->addWidget(count, 1, 2);
    auto *apply = button(QStringLiteral("填入数列"), QStringLiteral("generateSeries"), generator);
    form->addWidget(apply, 2, 0, 1, 3);
    connect(apply, &QPushButton::clicked, this, [this, start, step, count]() {
        QString text;
        const auto error = NumberSeries::generate(start->text(), step->text(), count->value(), text);
        if (!error.isEmpty()) showFeedback(error, true);
        else fill(text);
    });
    generator->hide();
    column->addWidget(generator);
    connect(progression, &QPushButton::toggled, generator, &QWidget::setVisible);

    m_editor = new QPlainTextEdit(input);
    m_editor->setObjectName(QStringLiteral("seriesInput"));
    m_editor->setAccessibleName(batch() ? QStringLiteral("参数取值列表") : QStringLiteral("统计数字列表"));
    m_editor->setPlaceholderText(batch() ? QStringLiteral("每行填一个值\n例如\n1\n2\n3")
                                         : QStringLiteral("在这里粘贴一列数字\n例如 1.5, 2, 3.5"));
    m_editor->setTabChangesFocus(true);
    m_editor->setMinimumHeight(qMax(118, fontMetrics().height() * 6));
    m_editor->installEventFilter(this);
    if (!batch() || draft.definition == m_formula.definition())
    {
        m_editor->setPlainText(draft.text);
        if (m_variable) m_variable->setCurrentText(draft.variable);
    }
    column->addWidget(m_editor, 1);
    auto *hint = label(batch() ? QStringLiteral("每行一个值，最多 256 行。其余参数沿用当前输入。")
                               : QStringLiteral("用空白或逗号分隔，最多 256 项。请去掉千位分隔符。"),
                       QStringLiteral("toolHint"), input);
    column->addWidget(hint);
    m_run = button(batch() ? QStringLiteral("批量计算") : QStringLiteral("开始分析"), QStringLiteral("runSeries"), input);
    m_run->setProperty("role", QStringLiteral("primary"));
    m_run->setToolTip(QStringLiteral("Ctrl+Enter 运行，不改动历史和 ans"));
    column->addWidget(m_run);
    connect(m_run, &QPushButton::clicked, this, &SeriesDialog::run);
}

void SeriesDialog::createResults()
{
    auto *panel = new QFrame(this);
    panel->setObjectName(QStringLiteral("toolCard"));
    m_columns->addWidget(panel, 7);
    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(14, 14, 14, 14);
    m_empty = new QWidget(panel);
    auto *intro = new QVBoxLayout(m_empty);
    intro->setSpacing(10);
    intro->addStretch();
    auto *art = new ToolIllustration(m_empty);
    art->setTool(batch() ? CalculatorTool::Trial : CalculatorTool::Statistics);
    intro->addWidget(art);
    auto *hint = label(batch() ? QStringLiteral("选择参数，填入一列数值，按 Ctrl+Enter 比较结果。")
                               : QStringLiteral("填入数字，按 Ctrl+Enter 查看走势和统计结果。"),
                       QStringLiteral("toolHint"), m_empty);
    hint->setAlignment(Qt::AlignCenter);
    intro->addWidget(hint);
    intro->addStretch();
    layout->addWidget(m_empty, 1);

    m_results = new QWidget(panel);
    auto *results = new QVBoxLayout(m_results);
    results->setSpacing(9);
    results->setContentsMargins(0, 0, 0, 0);
    m_count = label(QString(), QStringLiteral("seriesSummary"), m_results);
    results->addWidget(m_count);
    m_chart = new SeriesChart(m_results);
    results->addWidget(m_chart, 2);
    connect(m_chart, &SeriesChart::selected, this, &SeriesDialog::selectDatum);
    m_point = new RecordText(QString(), m_results, 4);
    m_point->setObjectName(QStringLiteral("seriesPoint"));
    m_point->setAccessibleName(QStringLiteral("已选数据点"));
    results->addWidget(m_point);

    if (batch())
    {
        m_table = new QTableWidget(0, 3, m_results);
        m_table->setObjectName(QStringLiteral("trialResults"));
        m_table->setAccessibleName(QStringLiteral("各组参数与试算结果"));
        m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_table->setSelectionMode(QAbstractItemView::SingleSelection);
        m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        m_table->setShowGrid(false);
        m_table->setAlternatingRowColors(true);
        m_table->setWordWrap(false);
        m_table->setTextElideMode(Qt::ElideMiddle);
        m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        m_table->verticalHeader()->setDefaultSectionSize(fontMetrics().height() + 12);
        m_table->setMinimumHeight(qMax(160, fontMetrics().height() * 8));
        results->addWidget(m_table, 3);
        connect(m_table, &QTableWidget::currentCellChanged, this, [this](int row) {
            if (row >= 0) selectDatum(row);
        });
    }
    else
    {
        auto *grid = new QGridLayout;
        grid->setSpacing(7);
        for (int i = 0; i < 6; ++i)
        {
            auto *metric = new StatisticButton(m_results);
            metric->setObjectName(QStringLiteral("statistic%1").arg(i));
            grid->addWidget(metric, i / 3, i % 3);
            m_metrics.append(metric);
            connect(metric, &QAbstractButton::clicked, this, [this, i]() { selectStatistic(i); });
        }
        results->addLayout(grid);
    }
    m_detail = new RecordText(QString(), m_results, 5);
    m_detail->setObjectName(QStringLiteral("seriesDetail"));
    m_detail->setAccessibleName(QStringLiteral("所选结果全文"));
    results->addWidget(m_detail);
    layout->addWidget(m_results, 1);
}

SeriesDraft SeriesDialog::draft() const
{
    if (m_editor->document()->characterCount() > NumberSeries::maximumLength + 1) return {};
    return {m_editor->toPlainText(), batch() ? m_formula.definition() : QString(),
            m_variable ? m_variable->currentText() : QString()};
}

void SeriesDialog::resizeEvent(QResizeEvent *event)
{
    ToolDialog::resizeEvent(event);
    if (!m_columns) return;
    const bool narrow = width() < qMax(720, fontMetrics().height() * 36);
    m_columns->setDirection(narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
}

bool SeriesDialog::eventFilter(QObject *object, QEvent *event)
{
    if (object == m_editor && event->type() == QEvent::InputMethod)
    {
        m_composing = !static_cast<QInputMethodEvent *>(event)->preeditString().isEmpty();
        m_run->setEnabled(!m_composing);
        if (m_composing) invalidate();
    }
    if (object == m_editor && (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress))
    {
        const auto *key = static_cast<QKeyEvent *>(event);
        if (!m_composing && (key->modifiers() & ~Qt::KeypadModifier) == Qt::ControlModifier
            && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter))
        {
            event->accept();
            if (event->type() == QEvent::KeyPress && !key->isAutoRepeat()) run();
            return true;
        }
    }
    return ToolDialog::eventFilter(object, event);
}

void SeriesDialog::fill(const QString &text)
{
    if (m_composing) return;
    auto cursor = m_editor->textCursor();
    cursor.select(QTextCursor::Document);
    cursor.insertText(text);
    m_editor->moveCursor(QTextCursor::Start);
    m_editor->setFocus();
}

void SeriesDialog::invalidate()
{
    m_runner->stop();
    m_run->setEnabled(!m_composing);
    m_selected = -1;
    m_stats.clear();
    m_rows.clear();
    m_values.clear();
    m_copy->setEnabled(false);
    m_copyTable->setEnabled(false);
    m_insert->setEnabled(false);
    m_results->hide();
    m_empty->show();
    showFeedback(QString());
}

void SeriesDialog::run()
{
    if (m_composing || m_runner->isActive()) return;
    invalidate();
    if (m_editor->document()->characterCount() > NumberSeries::maximumLength + 1)
    {
        showFeedback(QStringLiteral("输入过长，最多 %1 个字符").arg(NumberSeries::maximumLength), true);
        return;
    }
    const auto error = NumberSeries::parse(m_editor->toPlainText(), batch(), m_values);
    if (!error.message.isEmpty())
    {
        showFeedback(error.message, true);
        auto cursor = m_editor->textCursor();
        cursor.setPosition(error.position);
        cursor.setPosition(error.position + error.length, QTextCursor::KeepAnchor);
        m_editor->setTextCursor(cursor);
        m_editor->setFocus();
        return;
    }
    if (!batch())
    {
        m_stats = NumberSeries::summarize(m_values);
        display();
        return;
    }
    const auto invalid = m_trial.prepare(m_formula, m_parameters, m_variable->currentText(), m_answer);
    if (!invalid.isEmpty())
    {
        showFeedback(QStringLiteral("请先回到参数区修改：") + invalid.left(120), true);
        return;
    }
    m_run->setEnabled(false);
    m_runner->start();
    runNextRows();
}

void SeriesDialog::runNextRows()
{
    // 分时运行，编辑、切换参数或关闭窗口都能在下一批前停止，无后台任务持有宿主对象。
    QElapsedTimer time;
    time.start();
    while (m_rows.size() < m_values.size())
    {
        m_rows.append(m_trial.evaluate(m_values.at(m_rows.size())));
        if (time.elapsed() >= 8 && m_rows.size() != m_values.size())
        {
            showFeedback(QStringLiteral("已计算 %1 / %2 组").arg(m_rows.size()).arg(m_values.size()));
            return;
        }
    }
    m_runner->stop();
    m_run->setEnabled(true);
    showFeedback(QString());
    display();
}

void SeriesDialog::display()
{
    QStringList points;
    if (batch())
    {
        QSignalBlocker blocked(m_table);
        m_table->setRowCount(m_rows.size());
        m_table->setHorizontalHeaderLabels({m_variable->currentText(), m_formula.name(), QStringLiteral("来源或错误")});
        int failed = 0;
        bool hasNotes = false;
        for (int i = 0; i < m_rows.size(); ++i)
        {
            const auto &r = m_rows.at(i);
            if (!r.ok) ++failed;
            hasNotes |= !r.ok || r.value.sources() != 0;
            points.append(r.ok ? r.text : QString());
            const QStringList line = {m_values.at(i).text(), r.ok ? r.text : QStringLiteral("无法计算"),
                                      r.ok ? r.value.sourceText() : r.text};
            for (int j = 0; j < line.size(); ++j)
            {
                auto *item = new QTableWidgetItem(line.at(j));
                item->setToolTip(line.at(j));
                item->setTextAlignment(Qt::AlignVCenter | (j == 2 ? Qt::AlignLeft : Qt::AlignRight));
                m_table->setItem(i, j, item);
            }
        }
        m_table->setColumnHidden(2, !hasNotes);
        m_count->setText(failed ? QStringLiteral("试算走势  ·  %1 组成功，%2 组失败").arg(m_rows.size() - failed).arg(failed)
                                : QStringLiteral("试算走势  ·  %1 组").arg(m_rows.size()));
    }
    else
    {
        for (const auto &value : m_values) points.append(value.text());
        for (int i = 0; i < m_metrics.size(); ++i) m_metrics.at(i)->setStatistic(m_stats.at(i));
        m_count->setText(QStringLiteral("数据走势  ·  %1 项").arg(m_values.size()));
        selectStatistic(0);
    }
    m_chart->setValues(points);
    selectDatum(0);
    m_copyTable->setEnabled(true);
    m_empty->hide();
    m_results->show();
    QTimer::singleShot(0, this, [this]() {
        if (!m_results->isVisible()) return;
        if (m_columns->direction() == QBoxLayout::TopToBottom)
        {
            // 窄屏结果在编辑器下方，定位到曲线开头，避免只露出结果标题。
            m_scroll->widget()->layout()->activate();
            const int top = m_results->mapTo(m_scroll->widget(), QPoint()).y();
            m_scroll->verticalScrollBar()->setValue(qMax(0, top - 18));
        }
        else m_scroll->ensureWidgetVisible(m_count, 0, 12);
    });
}

void SeriesDialog::selectDatum(int index)
{
    if (index < 0 || index >= m_values.size()) return;
    const QString input = m_values.at(index).text();
    m_chart->setIndex(index);
    if (!batch())
    {
        m_point->setPlainText(QStringLiteral("第 %1 项  ·  %2").arg(index + 1).arg(input));
        return;
    }
    if (index >= m_rows.size()) return;
    QSignalBlocker blocked(m_table);
    if (m_table->currentRow() != index) m_table->setCurrentCell(index, 0);
    m_table->scrollToItem(m_table->item(index, 0));
    const auto &r = m_rows.at(index);
    m_selected = index;
    m_point->setPlainText(QStringLiteral("第 %1 组  ·  %2 = %3").arg(index + 1).arg(m_variable->currentText(), input));
    m_detail->setPlainText(r.ok ? m_formula.name() + QStringLiteral(" = ") + r.text
        + (r.value.sources() ? QStringLiteral("  ·  ") + r.value.sourceText() : QString())
        : QStringLiteral("无法计算：") + r.text);
    m_insert->setEnabled(r.ok);
    m_copy->setEnabled(r.ok);
}

void SeriesDialog::selectStatistic(int index)
{
    if (index < 0 || index >= m_stats.size()) return;
    m_selected = index;
    for (int i = 0; i < m_metrics.size(); ++i) m_metrics.at(i)->setSelected(i == index);
    const auto &item = m_stats.at(index);
    const bool valid = item.error.isEmpty();
    const bool fits = item.expression.size() <= 4096;
    QString detail = valid ? item.value.text() : item.error;
    if (valid && item.value.sources()) detail += QStringLiteral("  ·  ") + item.value.sourceText();
    if (valid && !fits) detail += QStringLiteral("  ·  公式超过 4096 个字符，请复制数值");
    m_detail->setPlainText(item.label + QStringLiteral("  ·  ") + detail);
    m_insert->setEnabled(valid && fits);
    m_copy->setEnabled(valid);
}

void SeriesDialog::copyTable()
{
    QStringList lines;
    if (batch())
    {
        lines.append(m_variable->currentText() + QLatin1Char('\t') + m_formula.name() + QStringLiteral("\t来源或错误"));
        for (int i = 0; i < m_rows.size(); ++i)
        {
            const auto &r = m_rows.at(i);
            lines.append(m_values.at(i).text() + QLatin1Char('\t') + (r.ok ? r.text : QString())
                         + QLatin1Char('\t') + (r.ok ? r.value.sourceText() : r.text));
        }
    }
    else
    {
        lines.append(QStringLiteral("统计量\t数值\t来源或错误"));
        lines.append(QStringLiteral("数量\t%1\t").arg(m_values.size()));
        for (const auto &item : m_stats)
            lines.append(item.label + QLatin1Char('\t') + (item.error.isEmpty() ? item.value.text() : QString())
                         + QLatin1Char('\t') + (item.error.isEmpty() ? item.value.sourceText() : item.error));
    }
    copyText(lines.join(QLatin1Char('\n')), QStringLiteral("已复制表格，可直接粘贴到电子表格"));
}

void SeriesDialog::insert()
{
    if (m_selected < 0 || m_composing) return;
    if (batch()) finishEdit(m_values.at(m_selected).text(), m_trial.position(), m_trial.length());
    else finishEdit(m_stats.at(m_selected).expression);
}
