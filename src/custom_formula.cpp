#include "custom_formula.h"

#include <QMap>
#include <QRegularExpression>

namespace {
struct Assignment
{
    QString name;
    QString value;
    int linePosition;
    int lineLength;
    int valuePosition;
    int valueLength;
};
QVector<Assignment> assignments(const QString &input, QString &error, int &errorPos, int &errorLen)
{
    static const QRegularExpression assignment(QStringLiteral("\\A([A-Za-z_][A-Za-z0-9_]*)[ \\t]*=[ \\t]*([^=]*)\\z"));
    QVector<Assignment> values;
    int offset = 0;
    const QStringList lines = input.split(QLatin1Char('\n'));
    for (int index = 0; index < lines.size(); ++index)
    {
        const QString &rawLine = lines.at(index);
        const int lineStart = offset;
        offset += rawLine.size() + 1;
        int lead = 0;
        while (lead < rawLine.size() && rawLine.at(lead).isSpace()) ++lead;
        int tail = rawLine.size();
        while (tail > lead && rawLine.at(tail - 1).isSpace()) --tail;
        if (lead == tail) continue;
        const QString line = rawLine.mid(lead, tail - lead);
        const auto match = assignment.match(line);
        if (!match.hasMatch())
        {
            if (error.isEmpty())
            {
                error = QStringLiteral("第 %1 行：每行只能填写一个参数，格式为 名称=数字").arg(index + 1);
                errorPos = lineStart + lead;
                errorLen = tail - lead;
            }
            continue;
        }
        const int valueStart = lineStart + lead + match.capturedStart(2);
        const QString rawValue = match.captured(2);
        int valueLead = 0;
        while (valueLead < rawValue.size() && rawValue.at(valueLead).isSpace()) ++valueLead;
        const QString trimmedValue = rawValue.trimmed();
        values.append({match.captured(1), trimmedValue, lineStart + lead, tail - lead,
                       trimmedValue.isEmpty() ? valueStart : valueStart + valueLead, trimmedValue.size()});
    }
    return values;
}
}

QString CustomFormula::parse(const QString &definition, CustomFormula &formula)
{
    const int equals = definition.indexOf(QLatin1Char('='));
    if (equals < 0) return QStringLiteral("请使用 名称=表达式，例如 A=x+y");
    CustomFormula parsed;
    parsed.m_name = definition.left(equals).trimmed();
    parsed.m_expression = definition.mid(equals + 1).trimmed();
    static const QRegularExpression identifier(QStringLiteral("\\A[A-Za-z_][A-Za-z0-9_]*\\z"));
    if (!identifier.match(parsed.m_name).hasMatch() || ExpressionEngine::isReservedName(parsed.m_name))
        return QStringLiteral("公式名称须以英文字母或下划线开头，仅含英文字母、数字、下划线，且不能使用内置名称");
    if (definition.size() > 4096) return QStringLiteral("公式定义过长（最多 4096 个 UTF-16 代码单元）");
    const auto checked = ExpressionEngine::inspect(parsed.m_expression, parsed.m_tokens);
    if (!checked.ok) return QStringLiteral("定义无效：%1（表达式第 %2 个字符）").arg(checked.text).arg(checked.errorPosition + 1);
    for (const auto &token : parsed.m_tokens)
    {
        if (token.name == parsed.m_name) return QStringLiteral("公式不能引用自身名称：%1").arg(token.name);
        if (!parsed.m_parameters.contains(token.name)) parsed.m_parameters.append(token.name);
    }
    formula = parsed;
    return {};
}

QString CustomFormula::parameterTemplate(const QString &previousInput) const
{
    QString ignored;
    int ignoredPos = -1, ignoredLen = 0;
    QMap<QString, QString> previous;
    for (const auto &item : assignments(previousInput, ignored, ignoredPos, ignoredLen))
        if (!previous.contains(item.name)) previous.insert(item.name, item.value);
    QStringList lines;
    for (const auto &name : m_parameters) lines.append(name + QLatin1Char('=') + previous.value(name));
    return lines.join(QLatin1Char('\n'));
}

QString CustomFormula::parameterRange(const QString &input, const QString &name, int &position, int &length) const
{
    QString error;
    int errorPos = -1, errorLen = 0;
    const auto items = assignments(input, error, errorPos, errorLen);
    if (!error.isEmpty()) return error;
    if (!m_parameters.contains(name)) return QStringLiteral("未知参数：%1").arg(name);
    const Assignment *found = nullptr;
    for (const auto &item : items)
    {
        if (item.name != name) continue;
        if (found) return QStringLiteral("参数重复：%1").arg(name);
        found = &item;
    }
    if (!found) return QStringLiteral("请在参数区保留 %1= 这一行").arg(name);
    position = found->valuePosition;
    length = found->valueLength;
    return {};
}

QString CustomFormula::substitute(const QString &input, QString &expression,
                                  int *errorPosition, int *errorLength) const
{
    const auto reportError = [errorPosition, errorLength](const QString &message, int pos, int len) {
        if (errorPosition) *errorPosition = pos;
        if (errorLength) *errorLength = len;
        return message;
    };
    if (errorPosition) *errorPosition = -1;
    if (errorLength) *errorLength = 0;
    QString error;
    int parseErrorPos = -1, parseErrorLen = 0;
    const auto items = assignments(input, error, parseErrorPos, parseErrorLen);
    if (!error.isEmpty()) return reportError(error, parseErrorPos, parseErrorLen);
    static const QRegularExpression numeric(QStringLiteral("\\A[+-]?(?:[0-9]+(?:\\.[0-9]*)?|\\.[0-9]+)(?:[eE][+-]?[0-9]+)?\\z"));
    QMap<QString, QString> values;
    for (const auto &item : items)
    {
        if (!m_parameters.contains(item.name))
            return reportError(QStringLiteral("未知参数：%1（名称区分大小写）").arg(item.name), item.linePosition, item.lineLength);
        if (values.contains(item.name))
            return reportError(QStringLiteral("参数重复：%1").arg(item.name), item.linePosition, item.lineLength);
        if (!numeric.match(item.value).hasMatch())
            return reportError(QStringLiteral("请填写 %1 的数字值（支持正负号、小数和科学计数法）").arg(item.name),
                               item.valuePosition, item.valueLength);
        const auto checked = ExpressionEngine::evaluate(item.value);
        if (!checked.ok)
            return reportError(QStringLiteral("参数 %1：%2").arg(item.name, checked.text),
                               item.valuePosition, item.valueLength);
        values.insert(item.name, item.value);
    }
    for (const auto &name : m_parameters)
        if (!values.contains(name)) return QStringLiteral("缺少参数：%1，请单独一行填写 %1=数字").arg(name);
    // 先计算最终长度，再分配代入式；重复参数不能通过展开消耗无界内存。
    qint64 expandedLength = m_expression.size();
    for (const auto &token : m_tokens)
    {
        const QString &value = values[token.name];
        const int parentheses = value.startsWith(QLatin1Char('-')) || value.startsWith(QLatin1Char('+')) ? 2 : 0;
        expandedLength += value.size() + parentheses - token.length;
    }
    if (expandedLength > 4096)
        return QStringLiteral("代入后的公式过长（最多 4096 个 UTF-16 代码单元），请缩短公式或参数值");
    QString substituted = m_expression;
    for (int i = m_tokens.size() - 1; i >= 0; --i)
    {
        const auto &token = m_tokens.at(i);
        QString value = values.value(token.name);
        if (value.startsWith(QLatin1Char('-')) || value.startsWith(QLatin1Char('+')))
            value = QLatin1Char('(') + value + QLatin1Char(')');
        substituted.replace(token.position, token.length, value);
    }
    expression = substituted;
    return {};
}
