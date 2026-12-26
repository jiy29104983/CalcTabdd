#include "number_series.h"

namespace {
QString describe(NumericStatus status)
{
    switch (status.error)
    {
    case NumericError::None: return {};
    case NumericError::PrecisionLimit: return QStringLiteral("超过 50 位有效数字");
    case NumericError::Overflow: return QStringLiteral("数值上溢");
    case NumericError::Underflow: return QStringLiteral("数值下溢");
    case NumericError::ResourceLimit: return QStringLiteral("数字过长");
    default: return QStringLiteral("请输入数字，可带正负号、小数点或科学计数法指数");
    }
}

bool comma(QChar ch)
{
    return ch == QLatin1Char(',') || ch == QChar(0xff0c);
}
}

NumberSeries::InputError NumberSeries::parse(const QString &text, bool onePerLine, QVector<NumericValue> &output)
{
    if (text.size() > maximumLength)
        return {QStringLiteral("输入过长，最多 %1 个字符").arg(maximumLength), maximumLength, 1};

    QVector<NumericValue> values;
    int pendingComma = -1;
    int line = 1;
    bool hasValue = false;
    for (int i = 0; i < text.size();)
    {
        if (text.at(i).isSpace())
        {
            if (text.at(i) == QLatin1Char('\n')) { ++line; hasValue = false; }
            ++i;
            continue;
        }
        if (!onePerLine && comma(text.at(i)))
        {
            if (values.isEmpty() || pendingComma >= 0)
                return {QStringLiteral("第 %1 行缺少数字").arg(line), i, 1};
            pendingComma = i++;
            continue;
        }
        const int start = i;
        while (i < text.size() && !text.at(i).isSpace() && (onePerLine || !comma(text.at(i)))) ++i;
        if (values.size() == maximumCount)
            return {QStringLiteral("一次最多处理 %1 个数字").arg(maximumCount), start, i - start};
        if (onePerLine && hasValue)
            return {QStringLiteral("第 %1 行有多个值，请每行填写一个数字").arg(line), start, i - start};
        NumericValue value;
        const auto status = NumericValue::parse(text.mid(start, i - start), value);
        if (!status.ok())
            return {QStringLiteral("第 %1 行：%2").arg(line).arg(describe(status)), start, i - start};
        values.append(value);
        hasValue = true;
        pendingComma = -1;
    }
    if (pendingComma >= 0) return {QStringLiteral("末尾逗号后缺少数字"), pendingComma, 1};
    if (values.isEmpty()) return {QStringLiteral("请先填写一组数字")};
    output = std::move(values);
    return {};
}

QString NumberSeries::generate(const QString &first, const QString &step, int count, QString &output)
{
    if (count < 1 || count > maximumCount) return QStringLiteral("数量须在 1 至 %1 之间").arg(maximumCount);
    NumericValue current, increment;
    auto status = NumericValue::parse(first.trimmed(), current);
    if (!status.ok()) return QStringLiteral("起点：") + describe(status);
    status = NumericValue::parse(step.trimmed(), increment);
    if (!status.ok()) return QStringLiteral("步长：") + describe(status);
    QStringList lines;
    lines.append(current.text());
    for (int i = 1; i < count; ++i)
    {
        status = NumericValue::operate('+', current, increment, current);
        if (!status.ok()) return QStringLiteral("第 %1 项：%2").arg(i + 1).arg(describe(status));
        lines.append(current.text());
    }
    output = lines.join(QLatin1Char('\n'));
    return {};
}

QVector<NumberSeries::Statistic> NumberSeries::summarize(const QVector<NumericValue> &values)
{
    if (values.isEmpty() || values.size() > maximumCount) return {};
    QStringList literals;
    for (const auto &value : values) literals.append(value.text());
    const QString arguments = literals.join(QLatin1Char(','));
    QVector<Statistic> metrics;
    const auto add = [&](const QString &name, const QString &label) {
        Statistic item;
        item.label = label;
        if (values.size() < NumericValue::minimumArgumentCount(name))
        {
            // min/max 至少需要两项。单样本直接插入带括号的字面量，保留负数优先级。
            item.value = values.first();
            item.expression = QLatin1Char('(') + arguments + QLatin1Char(')');
        }
        else
        {
            item.expression = name + QLatin1Char('(') + arguments + QLatin1Char(')');
            item.error = describe(NumericValue::function(name, values, item.value));
        }
        metrics.append(item);
    };
    add(QStringLiteral("sum"), QStringLiteral("合计"));
    add(QStringLiteral("avg"), QStringLiteral("平均值"));
    add(QStringLiteral("median"), QStringLiteral("中位数"));
    add(QStringLiteral("min"), QStringLiteral("最小值"));
    add(QStringLiteral("max"), QStringLiteral("最大值"));
    const auto &low = metrics.at(3);
    const auto &high = metrics.at(4);
    Statistic range;
    range.label = QStringLiteral("极差");
    range.expression = QStringLiteral("(%1-%2)").arg(high.expression, low.expression);
    range.error = describe(NumericValue::operate('-', high.value, low.value, range.value));
    metrics.append(range);
    return metrics;
}

QString NumberSeries::Trial::prepare(const CustomFormula &formula, const QString &parameters,
                                     const QString &variable, const NumericValue &answer)
{
    m_position = -1;
    if (parameters.size() > maximumLength) return QStringLiteral("参数区过长，批量代入最多支持 %1 个字符").arg(maximumLength);
    int position = -1, length = 0;
    const auto error = formula.parameterRange(parameters, variable, position, length);
    if (!error.isEmpty()) return error;
    // 只检查固定参数和最短展开长度。0 不参与实际求值，定义域错误仍逐行报告。
    QString unused;
    const auto invalid = formula.substitute(QString(parameters).replace(position, length, QStringLiteral("0")), unused);
    if (!invalid.isEmpty()) return invalid;
    m_formula = formula;
    m_parameters = parameters;
    m_answer = answer;
    m_position = position;
    m_length = length;
    return {};
}

CalculationResult NumberSeries::Trial::evaluate(const NumericValue &value) const
{
    QString expression;
    const QString error = m_position < 0 ? QStringLiteral("请先选择参数")
        : m_formula.substitute(QString(m_parameters).replace(m_position, m_length, value.text()), expression);
    if (!error.isEmpty())
    {
        CalculationResult result;
        result.text = error;
        result.error = CalculationError::Limit;
        return result;
    }
    return ExpressionEngine::evaluate(expression, m_answer);
}
