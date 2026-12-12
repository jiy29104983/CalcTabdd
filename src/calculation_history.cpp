#include "calculation_history.h"
#include "custom_formula.h"
#include "programmer_engine.h"

QString CalculationRecord::valueText() const
{
    if (!result.ok) return {};
    return programmer ? programmerValue.text() : result.value.text();
}

QString CalculationRecord::sourceText() const
{
    return result.ok ? (programmer ? programmerValue.sourceText() : result.value.sourceText()) : QString();
}

QString CalculationRecord::calculationText() const
{
    if (programmer)
    {
        QString text = QStringLiteral("程序员 · %1 位 · %2\n").arg(programmerConfig.bitWidth)
            .arg(programmerConfig.isSigned ? QStringLiteral("有符号") : QStringLiteral("无符号")) + expression;
        if (!result.ok) return text + QStringLiteral("\n无法计算：") + result.text;
        text += QStringLiteral("\nDEC  ") + valueText() + QStringLiteral("\nHEX  ") + programmerValue.hexText()
            + QStringLiteral("\nBIN  ") + programmerValue.binaryText() + QStringLiteral("\nOCT  ") + programmerValue.octalText();
        const QString sources = sourceText();
        if (!sources.isEmpty()) text += QLatin1Char('\n') + sources;
        return text;
    }
    if (!result.ok) return expression + QStringLiteral("\n无法计算：") + result.text;
    const QString sources = result.value.sourceText();
    return expression + QStringLiteral("\n= ") + valueText() + (sources.isEmpty() ? QString() : QLatin1Char('\n') + sources);
}

CalculationRecord CalculationHistory::calculateProgrammer(const QString &expression, ProgrammerConfig config)
{
    CalculationRecord record;
    record.id = quint64(m_records.size()) + 1;
    record.expression = expression;
    record.programmer = true;
    record.programmerConfig = config;
    record.answerBefore = m_answer;
    record.programmerAnswerBefore = m_programmerAnswer;
    const auto result = ProgrammerEngine::evaluate(expression, config, m_programmerAnswer);
    record.result.ok = result.ok;
    record.result.text = result.text;
    record.result.error = result.error;
    record.result.errorPosition = result.errorPosition;
    record.result.errorLength = result.errorLength;
    record.programmerValue = result.value;
    if (result.ok) m_programmerAnswer = result.value;
    append(record);
    return record;
}

void CalculationHistory::append(const CalculationRecord &record)
{
    // 副本第一次写入时分叉，另一边即使随后独占旧标记，也不会复用此分支的缓存。
    if (!m_sequence.unique()) m_sequence = std::make_shared<Sequence>();
    m_records.append(record);
}

QString CalculationRecord::insertionText(bool integerOnly) const
{
    const QString value = integerOnly && !programmer && result.ok ? result.value.integerText() : valueText();
    // 一元负号的优先级低于乘方；作为一个操作数插入时必须括起来。
    return value.startsWith(QLatin1Char('-')) ? QStringLiteral("(%1)").arg(value) : value;
}

CalculationRecord CalculationHistory::calculate(const QString &expression)
{
    CalculationRecord record;
    record.id = quint64(m_records.size()) + 1;
    record.expression = expression;
    record.answerBefore = m_answer;
    record.result = ExpressionEngine::evaluate(expression, record.answerBefore);
    append(record);
    if (record.result.ok) m_answer = record.result.value;
    return record;
}

CalculationRecord CalculationHistory::calculateCustom(const QString &definition, const QString &input, QString &error,
                                                      int *errorPosition, int *errorLength)
{
    if (errorPosition) *errorPosition = -1;
    if (errorLength) *errorLength = 0;
    CustomFormula formula;
    error = CustomFormula::parse(definition, formula);
    QString expression;
    if (error.isEmpty()) error = formula.substitute(input, expression, errorPosition, errorLength);
    if (!error.isEmpty()) return {};
    const QString parameterInput = input;
    calculate(expression);
    auto &entry = m_records.last();
    entry.customDefinition = formula.definition();
    entry.parameterInput = parameterInput;
    entry.expression.prepend(formula.name() + QLatin1Char('='));
    if (!entry.result.ok) entry.result.errorPosition += formula.name().size() + 1;
    return entry;
}

void CalculationHistory::clear()
{
    *this = CalculationHistory();
}

const CalculationRecord *CalculationHistory::record(quint64 id) const
{
    return id > 0 && id <= quint64(m_records.size()) ? &m_records.at(int(id - 1)) : nullptr;
}

namespace {
bool validateRecords(const QVector<CalculationRecord> &records, int first,
                     NumericValue &answer, ProgrammerValue &programmerAnswer)
{
    for (int i = first; i < records.size(); ++i)
    {
        const auto &entry = records.at(i);
        if (entry.programmer)
        {
            if (!entry.programmerConfig.isValid() || !entry.customDefinition.isEmpty()
                || !entry.parameterInput.isEmpty() || entry.programmerAnswerBefore != programmerAnswer
                || entry.result.value != NumericValue()
                || (entry.result.ok && entry.programmerValue.config() != entry.programmerConfig)
                || (!entry.result.ok && entry.programmerValue != ProgrammerValue())) return false;
        }
        else if (entry.programmerConfig != ProgrammerConfig() || entry.programmerValue != ProgrammerValue()
                 || entry.programmerAnswerBefore != ProgrammerValue()) return false;
        if (!entry.customDefinition.isEmpty())
        {
            CustomFormula formula;
            QString substituted;
            if (!CustomFormula::parse(entry.customDefinition, formula).isEmpty()
                || !formula.substitute(entry.parameterInput, substituted).isEmpty()
                || entry.expression != formula.name() + QLatin1Char('=') + substituted) return false;
        }
        else if (!entry.parameterInput.isEmpty()) return false;
        const auto &result = entry.result;
        if (entry.id != quint64(i) + 1 || entry.expression.isEmpty() || (!result.ok && result.text.isEmpty())
            || entry.answerBefore != answer)
            return false;
        if (result.ok)
        {
            if (result.error != CalculationError::None || result.errorPosition != -1 || result.errorLength != 0)
                return false;
            if (entry.programmer) programmerAnswer = entry.programmerValue;
            else answer = result.value;
        }
        else if (result.value != NumericValue() || result.error <= CalculationError::None || result.error > CalculationError::Limit
                 || result.errorPosition < 0 || result.errorPosition > entry.expression.size()
                 || result.errorLength < 0 || result.errorLength > entry.expression.size() - result.errorPosition)
            return false;
    }
    return true;
}
}

bool CalculationHistory::validateAppend(const Checkpoint &prefix) const
{
    NumericValue answer = prefix.answer;
    ProgrammerValue programmerAnswer = prefix.programmerAnswer;
    return validateRecords(m_records, prefix.count, answer, programmerAnswer)
        && answer == m_answer && programmerAnswer == m_programmerAnswer;
}

bool CalculationHistory::restoreRecords(const QVector<CalculationRecord> &records)
{
    NumericValue answer;
    ProgrammerValue programmerAnswer;
    if (!validateRecords(records, 0, answer, programmerAnswer)) return false;
    m_sequence = std::make_shared<Sequence>();
    m_records = records;
    for (auto &entry : m_records)
        if (entry.result.ok) entry.result.text = entry.valueText();
    m_answer = answer;
    m_programmerAnswer = programmerAnswer;
    return true;
}
