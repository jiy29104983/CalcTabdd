#include "numeric_test_helpers.h"
#include "number_series.h"
#include "expression_engine.h"
#include "programmer_engine.h"
#include "decimal_value.h"
#include "custom_formula.h"
#include "calculation_history.h"
#include "calculation_export.h"
#include "calculation_session.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QProcess>
#include <cstdio>
#include <QFile>
#include <QTemporaryDir>
#include <QDir>
#include "calculation_catalog.h"
#include <QSet>
#include <QtTest>
#include <cmath>
#include <cfenv>
#include <cerrno>
#include <QMap>
#include <cstring>
#include <limits>
#include <random>

namespace {
quint64 bits(double value)
{
    quint64 result;
    static_assert(sizeof(result) == sizeof(value), "Expected 64-bit double");
    std::memcpy(&result, &value, sizeof(value));
    return result;
}

quint64 bits(const NumericValue &value) { return bits(asDouble(value)); }

struct RestoreLocale
{
    QLocale previous;
    ~RestoreLocale() { QLocale::setDefault(previous); }
};

QByteArray savedSessionBytes(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) qFatal("Cannot read saved session");
    return file.readAll();
}
}

class EngineTests : public QObject
{
    Q_OBJECT
private slots:
    void expandedDecimalFunctions_data()
    {
        QTest::addColumn<QString>("formula");
        QTest::addColumn<QString>("expected");
        const QPair<const char *, const char *> cases[] = {
            {"round(1.005,2)", "1.01"}, {"round(-1.005,2)", "-1.01"},
            {"round(2.675,2)", "2.68"}, {"round(12.344,2)", "12.34"},
            {"round(1250,-2)", "1300"}, {"round(-1250,-2)", "-1300"},
            {"round(999.5,0)", "1000"}, {"round(-0.004,2)", "-0"},
            {"round(1e999,999)", "1e+999"}, {"round(1e-999,999)", "1e-999"},
            {"round(-1e-999,-999)", "-0"}, {"round(5e998,-999)", "1e+999"},
            {"trunc(-1.9)", "-1"}, {"trunc(1.9)", "1"}, {"trunc(-0.9)", "-0"},
            {"trunc(1e999)", "1e+999"}, {"trunc(-0)", "-0"},
            {"cbrt(-8)", "-2"}, {"cbrt(0.000001)", "0.01"},
            {"cbrt(1e999)", "1e+333"}, {"cbrt(-1e-999)", "-1e-333"},
            {"cbrt(8e-999)", "2e-333"}, {"cbrt(-0)", "-0"},
            {"sum(0.1,0.2,0.3)", "0.6"}, {"sum(-0)", "-0"},
            {"sum(9007199254740993,1,-1)", "9007199254740993"},
            {"avg(0.1,0.2,0.3)", "0.2"}, {"avg(7)", "7"},
            {"median(1,100,2,3)", "2.5"}, {"MEDIAN(1,-3,1,0,0)", "0"},
            {"median(-0)", "-0"}, {"median(0,-0,0)", "-0"},
            {"median(-3.5,-5,-2,-7)", "-4.25"},
            {"median(9007199254740994,9007199254740992,9007199254740993)", "9007199254740993"},
            {"median(1e999,-1e999,1e-999)", "1e-999"},
            {"min(4,3,-2,1)", "-2"}, {"max(4,3,-2,1)", "4"},
            {"min(-0,0,0)", "-0"}, {"max(0,-0,-0)", "0"},
            {"SuM(TrUnC(2.9),CbRt(-8),RoUnD(1.25,1))", "1.3"}
        };
        for (const auto &entry : cases)
            QTest::newRow(entry.first) << QString::fromLatin1(entry.first) << QString::fromLatin1(entry.second);
    }
    void expandedDecimalFunctions()
    {
        QFETCH(QString, formula);
        QFETCH(QString, expected);
        const auto result = ExpressionEngine::evaluate(formula);
        QVERIFY2(result.ok, qPrintable(result.text));
        QCOMPARE(result.value, decimalNumber(expected));
        QCOMPARE(result.text, expected);
    }
    void medianPreservesSourcesAndChecksAllArguments()
    {
        const auto mixed = ExpressionEngine::evaluate(QStringLiteral("median(1/3,sin(0),2,4,6)"));
        QVERIFY(mixed.ok && mixed.value.isBinary());
        QCOMPARE(asDouble(mixed.value), 2.0);
        QCOMPARE(mixed.value.sources(), unsigned(NumericValue::Rounded | NumericValue::Approximate | NumericValue::ConversionLoss));
        const auto even = ExpressionEngine::evaluate(QStringLiteral("median(9,1,sin(0),2)"));
        QCOMPARE(even.value, binaryNumber(1.5));
        const auto rounded = ExpressionEngine::evaluate(QStringLiteral("median(1/3,1,2)"));
        QCOMPARE(rounded.text, QStringLiteral("1"));
        QCOMPARE(rounded.value.sources(), unsigned(NumericValue::Rounded));
        const QString overflow = QStringLiteral("median(sin(0),1,1e999)");
        const auto failure = ExpressionEngine::evaluate(overflow);
        QCOMPARE(failure.error, CalculationError::Overflow);
        QCOMPARE(overflow.mid(failure.errorPosition, failure.errorLength), QStringLiteral("1e999"));
        QCOMPARE(ExpressionEngine::evaluate(QStringLiteral("median(9e999,9e999)")).error, CalculationError::Overflow);
        QVector<NumericValue> values = {decimalNumber("3"), decimalNumber("2"), decimalNumber("1")};
        QVERIFY(NumericValue::function(QStringLiteral("median"), values, values[0]).ok());
        QCOMPARE(values.first(), decimalNumber("2"));
        const auto sentinel = values.first();
        QVERIFY(!NumericValue::function(QStringLiteral("median"), {binaryNumber(0), decimalNumber("1e-999")}, values[0]).ok());
        QCOMPARE(values.first(), sentinel);
    }
    void seriesInputValidation()
    {
        QVector<NumericValue> values;
        QVERIFY(NumberSeries::parse(QStringLiteral(" .5\t-0, +2.1e2，\n -3.25 \n"), false, values).message.isEmpty());
        QCOMPARE(values.size(), 4);
        QCOMPARE(values.at(0), decimalNumber("0.5"));
        QCOMPARE(values.at(1), decimalNumber("-0"));
        QCOMPARE(values.at(2), decimalNumber("210"));
        QCOMPARE(values.at(3), decimalNumber("-3.25"));
        const auto before = values;
        const QStringList invalid = {" ", "1,,2", "1, ", ",1", "1, ,2", "2+3", "nan", "0xFF", "1e1000",
                                     "1e-1000", QString(51, '9'), QString(16385, '1'), QStringLiteral("1\n").repeated(257)};
        for (const auto &text : invalid)
        {
            const auto error = NumberSeries::parse(text, false, values);
            QVERIFY2(!error.message.isEmpty(), qPrintable(text));
            QVERIFY(error.position >= 0 && error.position + error.length <= text.size());
            QCOMPARE(values, before);
        }
        const auto error = NumberSeries::parse(QStringLiteral(" 1\n\n   2  3\n"), true, values);
        QVERIFY(error.message.contains(QStringLiteral("第 3 行")));
        QCOMPARE(error.position, 10);
        QCOMPARE(error.length, 1);
        QVERIFY(!NumberSeries::parse(QStringLiteral("1,2"), true, values).message.isEmpty());
        QVERIFY(NumberSeries::parse(QStringLiteral(".25 \r\n\n-3.0e-4 \n"), true, values).message.isEmpty());
        QCOMPARE(values.size(), 2);
        QCOMPARE(values.last(), decimalNumber("-0.0003"));
    }
    void seriesStepsAreExactAndAtomic()
    {
        QString generated;
        QVERIFY(NumberSeries::generate(QStringLiteral("0.3"), QStringLiteral("-.1"), 5, generated).isEmpty());
        QCOMPARE(generated, QStringLiteral("0.3\n0.2\n0.1\n0\n-0.1"));
        const auto before = generated;
        for (int count : {-1, 0, 257})
            QVERIFY(!NumberSeries::generate("1", "2", count, generated).isEmpty());
        QVERIFY(!NumberSeries::generate("9e999", "1e999", 2, generated).isEmpty());
        QVERIFY(!NumberSeries::generate("1e50", "1", 2, generated).isEmpty());
        QVERIFY(!NumberSeries::generate("x", "1", 2, generated).isEmpty());
        QVERIFY(!NumberSeries::generate("0", "ans", 2, generated).isEmpty());
        QCOMPARE(generated, before);
        QVERIFY(NumberSeries::generate("-5", "0.02", 256, generated).isEmpty());
        QVector<NumericValue> values;
        QVERIFY(NumberSeries::parse(generated, true, values).message.isEmpty());
        QCOMPARE(values.size(), 256);
        QCOMPARE(values.last(), decimalNumber("0.1"));
    }
    void seriesStatisticsRoundTrip_data()
    {
        QTest::addColumn<QString>("data");
        QTest::newRow("single") << QStringLiteral("-3");
        QTest::newRow("zeros") << QStringLiteral("-0 0 -0 0");
        QTest::newRow("decimals") << QStringLiteral("0.1,0.2,-0.3,0.01");
        QTest::newRow("division") << QStringLiteral("1 2 4");
        QTest::newRow("large") << QStringLiteral("9007199254740993 9007199254740995 9007199254740994");
        QTest::newRow("precision") << QStringLiteral("1e50 1 2");
        QTest::newRow("overflow") << QStringLiteral("9e999 9e999");
        QTest::newRow("range-overflow") << QStringLiteral("9e999 -9e999");
        QTest::newRow("maximum") << QStringLiteral("1 ").repeated(256);
    }
    void seriesStatisticsRoundTrip()
    {
        QFETCH(QString, data);
        QVector<NumericValue> values;
        QVERIFY(NumberSeries::parse(data, false, values).message.isEmpty());
        const auto stats = NumberSeries::summarize(values);
        QCOMPARE(stats.size(), 6);
        for (const auto &item : stats)
        {
            const auto replay = ExpressionEngine::evaluate(item.expression);
            QCOMPARE(replay.ok, item.error.isEmpty());
            if (replay.ok)
            {
                QCOMPARE(replay.value, item.value);
                const auto operand = ExpressionEngine::evaluate(item.expression + QStringLiteral("*1"));
                QVERIFY(operand.ok);
                QCOMPARE(operand.value, item.value);
            }
        }
        if (data == QStringLiteral("1e50 1 2"))
        {
            QVERIFY(!stats[0].error.isEmpty() && !stats[1].error.isEmpty());
            QCOMPARE(stats[2].value, decimalNumber("2"));
            QCOMPARE(stats[3].value, decimalNumber("1"));
        }
    }
    void parameterTrialKeepsInputAndAnswerFrozen()
    {
        CustomFormula formula;
        QVERIFY(CustomFormula::parse(QStringLiteral("P=ans+K/x^2"), formula).isEmpty());
        NumberSeries::Trial trial;
        const QString parameters = QStringLiteral("  x = -1.5  \n\n K= 8 ");
        const auto original = decimalNumber("2.5");
        QVERIFY(trial.prepare(formula, parameters, "x", original).isEmpty());
        QCOMPARE(parameters.mid(trial.position(), trial.length()), QStringLiteral("-1.5"));
        QCOMPARE(trial.evaluate(decimalNumber("-2")).value, decimalNumber("4.5"));
        QCOMPARE(trial.evaluate(decimalNumber("0")).error, CalculationError::DivisionByZero);
        QCOMPARE(trial.evaluate(decimalNumber("4")).value, decimalNumber("3"));
        QVERIFY(trial.prepare(formula, "K=8\nx=", "x", original).isEmpty());
        QCOMPARE(trial.position(), 6);
        QCOMPARE(trial.length(), 0);
        QCOMPARE(trial.evaluate(decimalNumber("1")).value, decimalNumber("10.5"));
        for (const QString &input : QStringList{"", "x=", "x=1 K=2", "x=\nK=8\nx=2", "x=\nK=nan", "K=0\nz=1\nx="})
        {
            QVERIFY2(!trial.prepare(formula, input, "x", original).isEmpty(), qPrintable(input));
            QVERIFY(!trial.evaluate(original).ok);
        }
    }
    void expandedScientificFunctions_data()
    {
        QTest::addColumn<QString>("formula");
        QTest::addColumn<double>("expected");
        const double pi = std::acos(-1.0);
        const auto row = [](const char *formula, double expected) {
            QTest::newRow(formula) << QString::fromLatin1(formula) << expected;
        };
        row("asin(0.5)", pi / 6); row("asin(1)", pi / 2); row("acos(-1)", pi);
        row("atan(1)", pi / 4); row("atan2(1,-1)", 3 * pi / 4);
        row("ATAN2(-1,-1)", -3 * pi / 4); row("atan2(1e308,1e308)", pi / 4);
        row("cbrt(2)", std::cbrt(2.0)); row("cbrt(-2)", -std::cbrt(2.0));
        row("rad(180)", pi); row("deg(pi)", 180); row("deg(rad(90))", 90);
        row("rad(1e308)", 1e308 * (pi / 180));
        row("log2(8)", 3); row("LOG2(0.5)", -1);
        row("log(8,2)", 3); row("log(8,0.5)", -3); row("log(1,2)", 0);
        row("ln(1.00000000000000000001)", std::log1p(1e-20));
        row("log2(0.99999999999999999999)", std::log1p(-1e-20) / std::log(2.0));
        row("log(1.00000000000000000001)", std::log1p(1e-20) / std::log(10.0));
        row("1/log(1.00000000000000000001)", std::log(10.0) / std::log1p(1e-20));
        row("log(1.00000000000000000001,1.00000000000000000001)", 1);
        row("log(2,1.00000000000000000001)", std::log(2.0) / std::log1p(1e-20));
        row("hypot(3,4)", 5); row("hypot(-3,-4)", 5);
        row("hypot(1e308,1e308)", std::hypot(1e308, 1e308));
        row("hypot(1e-300,1e-300)", std::hypot(1e-300, 1e-300));
    }
    void expandedScientificFunctions()
    {
        QFETCH(QString, formula);
        QFETCH(double, expected);
        const auto result = ExpressionEngine::evaluate(formula);
        QVERIFY2(result.ok, qPrintable(result.text));
        QVERIFY(result.value.isBinary());
        QVERIFY(result.value.sources() & NumericValue::Approximate);
        const double actual = asDouble(result.value);
        if (expected == 0) QCOMPARE(actual, expected);
        else QVERIFY2(std::abs((actual - expected) / expected) < 2e-14, qPrintable(result.text));
    }
    void expandedFunctionErrors_data()
    {
        QTest::addColumn<QString>("formula");
        QTest::addColumn<int>("kind");
        QTest::addColumn<QString>("target");
        const auto row = [](const char *formula, CalculationError kind, const char *target) {
            QTest::newRow(formula) << QString::fromLatin1(formula) << int(kind) << QString::fromLatin1(target);
        };
        row("asin(1.00000000000000000001)", CalculationError::Domain, "1.00000000000000000001");
        row("acos(-1.00000000000000000001)", CalculationError::Domain, "-1.00000000000000000001");
        row("log2(0)", CalculationError::Domain, "0");
        row("log(-2,10)", CalculationError::Domain, "-2");
        row("log(8,1)", CalculationError::Domain, "1");
        row("log(8,-2)", CalculationError::Domain, "-2");
        row("round(1.2,0.5)", CalculationError::Domain, "0.5");
        row("round(1.2,1e-999)", CalculationError::Domain, "1e-999");
        row("round(1.2,1000)", CalculationError::Limit, "1000");
        row("round(1.2,-1000)", CalculationError::Limit, "-1000");
        row("round(9.9e999,-999)", CalculationError::Overflow, "round");
        row("atan(1e400)", CalculationError::Overflow, "1e400");
        row("cbrt(2e999)", CalculationError::Overflow, "2e999");
        row("rad(1e-400)", CalculationError::Underflow, "1e-400");
        row("atan2(1e-300,1e300)", CalculationError::Underflow, "atan2");
        row("hypot(1.5e308,1.5e308)", CalculationError::Overflow, "hypot");
        row("min(2,3,4,1e400,pi)", CalculationError::Overflow, "1e400");
        row("SIN2(1)", CalculationError::UnknownName, "SIN2");
    }
    void expandedFunctionErrors()
    {
        QFETCH(QString, formula);
        QFETCH(int, kind);
        QFETCH(QString, target);
        CalculationHistory history;
        history.calculate(QStringLiteral("42"));
        const auto result = history.calculate(formula).result;
        QVERIFY(!result.ok);
        QCOMPARE(int(result.error), kind);
        QCOMPARE(formula.mid(result.errorPosition, result.errorLength), target);
        QCOMPARE(history.answer(), decimalNumber(QStringLiteral("42")));
    }
    void expandedFunctionArityAndIntermediateLimits()
    {
        const QStringList invalid = {"round()", "round(1,2,3)", "log()", "log(2,3,4)",
            "atan2(1)", "atan2(1,2,3)", "sum()", "avg()", "min(1)", "max(1)",
            "sum(,1)", "sum(1,)", "avg(1,,2)", "median()", "median(2,)"};
        for (const auto &formula : invalid)
        {
            const auto result = ExpressionEngine::evaluate(formula);
            QVERIFY2(!result.ok, qPrintable(formula));
            QCOMPARE(result.error, CalculationError::ArgumentCount);
            QVector<ExpressionParameter> parameters;
            QCOMPARE(ExpressionEngine::inspect(formula, parameters).error, CalculationError::ArgumentCount);
        }
        QStringList arguments;
        for (int i = 0; i < 256; ++i) arguments.append(QStringLiteral("1"));
        for (const QString &function : {QStringLiteral("sum"), QStringLiteral("avg"), QStringLiteral("min"),
                                        QStringLiteral("max"), QStringLiteral("median")})
        {
            const QString formula = function + QLatin1Char('(') + arguments.join(QLatin1Char(',')) + QLatin1Char(')');
            const auto result = ExpressionEngine::evaluate(formula);
            QVERIFY2(result.ok, qPrintable(formula + result.text));
            QCOMPARE(result.value.text(), function == QStringLiteral("sum") ? QStringLiteral("256") : QStringLiteral("1"));
            const auto excessive = ExpressionEngine::evaluate(formula.left(formula.size() - 1) + QStringLiteral(",1)"));
            QVERIFY(!excessive.ok);
            QCOMPARE(excessive.error, CalculationError::ArgumentCount);
        }
        for (const auto &formula : {QStringLiteral("sum(1e50,1,-1e50)"), QStringLiteral("avg(1e50,1,-1e50)")})
        {
            const auto result = ExpressionEngine::evaluate(formula);
            QVERIFY(!result.ok);
            QCOMPARE(result.error, CalculationError::Limit);
        }
        QCOMPARE(ExpressionEngine::evaluate(QStringLiteral("atan2(0,-0)")).error, CalculationError::Domain);
        QCOMPARE(ExpressionEngine::evaluate(QStringLiteral("deg(1e308)")).error, CalculationError::Overflow);
        QCOMPARE(ExpressionEngine::evaluate(QStringLiteral("avg(9e999,9e999)")).error, CalculationError::Overflow);
    }
    void expandedFunctionsKeepSourcesAndBinaryValues()
    {
        for (const auto &formula : {QStringLiteral("round(1/3,2)"), QStringLiteral("trunc(1/3)"),
             QStringLiteral("cbrt(floor(1/3))"), QStringLiteral("min(5,4,1/3,2)"),
             QStringLiteral("max(5,4,1/3,2)"), QStringLiteral("avg(1,0,0)")})
        {
            const auto result = ExpressionEngine::evaluate(formula);
            QVERIFY2(result.ok, qPrintable(formula + result.text));
            QVERIFY(!result.value.isBinary());
            QCOMPARE(result.value.sources(), unsigned(NumericValue::Rounded));
        }
        const auto binaryRound = ExpressionEngine::evaluate(QStringLiteral("round(2.675+sin(0),2)"));
        QVERIFY2(binaryRound.ok, qPrintable(binaryRound.text));
        QVERIFY(binaryRound.value.isBinary());
        QCOMPARE(asDouble(binaryRound.value), 2.67); // 对保存的 binary64 值舍入，不能先乘 100 改变中点。
        QCOMPARE(binaryRound.value.sources(), unsigned(NumericValue::Approximate | NumericValue::ConversionLoss));
        const auto approximatePlaces = ExpressionEngine::evaluate(QStringLiteral("round(1.25,cos(0))"));
        QVERIFY2(approximatePlaces.ok, qPrintable(approximatePlaces.text));
        QVERIFY(approximatePlaces.value.isBinary());
        QCOMPARE(asDouble(approximatePlaces.value), 1.3);
        QCOMPARE(approximatePlaces.value.sources(), unsigned(NumericValue::Approximate));
        const auto roundedPlaces = ExpressionEngine::evaluate(QStringLiteral("round(1.25,floor(1/3))"));
        QVERIFY(roundedPlaces.ok);
        QVERIFY(!roundedPlaces.value.isBinary());
        QCOMPARE(roundedPlaces.value.text(), QStringLiteral("1"));
        QCOMPARE(roundedPlaces.value.sources(), unsigned(NumericValue::Rounded));
        for (const auto &formula : {QStringLiteral("round(1e308+sin(0),999)"), QStringLiteral("trunc(1e308+sin(0))")})
        {
            const auto result = ExpressionEngine::evaluate(formula);
            QVERIFY2(result.ok, qPrintable(result.text));
            QCOMPARE(asDouble(result.value), 1e308);
        }
        for (const auto &formula : {QStringLiteral("round(-1e-300+sin(0),-999)"), QStringLiteral("trunc(-0.5+sin(0))"),
             QStringLiteral("asin(-0)"), QStringLiteral("atan(-0)"), QStringLiteral("rad(-0)"), QStringLiteral("deg(-0)"),
             QStringLiteral("atan2(-0,1)"), QStringLiteral("min(-0,sin(0),0)"),
             QStringLiteral("(-sin(0))^9007199254740993")})
        {
            const auto result = ExpressionEngine::evaluate(formula);
            QVERIFY2(result.ok, qPrintable(formula + result.text));
            QVERIFY(result.value.isBinary());
            QCOMPARE(bits(result.value), bits(-0.0));
        }
        const auto allSources = ExpressionEngine::evaluate(QStringLiteral("max(2,1/3,sin(0),0.1)"));
        QVERIFY(allSources.ok);
        QCOMPARE(allSources.value.sources(), unsigned(NumericValue::Rounded | NumericValue::Approximate | NumericValue::ConversionLoss));
        // 原位输出不得覆盖尚未读取的参数；失败保持输出及其来源。
        QVector<NumericValue> args{decimalNumber(QStringLiteral("1.25")), decimalNumber(QStringLiteral("1"))};
        QVERIFY(NumericValue::function(QStringLiteral("round"), args, args[1]).ok());
        QCOMPARE(args[1], decimalNumber(QStringLiteral("1.3")));
        args = {decimalNumber(QStringLiteral("0.1")), decimalNumber(QStringLiteral("0.2")), decimalNumber(QStringLiteral("0.3"))};
        QVERIFY(NumericValue::function(QStringLiteral("avg"), args, args[0]).ok());
        QCOMPARE(args[0], decimalNumber(QStringLiteral("0.2")));
        NumericValue sentinel = allSources.value;
        const auto before = sentinel;
        QVERIFY(!NumericValue::function(QStringLiteral("log"), {decimalNumber(QStringLiteral("8")), decimalNumber(QStringLiteral("1"))}, sentinel).ok());
        QCOMPARE(sentinel, before);
    }
    void decimalRoundingAndCubeRootAreAtomicAndAliasSafe()
    {
        DecimalValue value;
        QCOMPARE(DecimalValue::parse(QStringLiteral("-12.345"), value), DecimalError::None);
        QCOMPARE(DecimalValue::round(value, 2, value), DecimalError::None);
        QCOMPARE(NumericValue(value), decimalNumber(QStringLiteral("-12.35")));
        QCOMPARE(DecimalValue::parse(QStringLiteral("9.99e999"), value), DecimalError::None);
        const NumericValue before(value);
        QCOMPARE(DecimalValue::round(value, -999, value), DecimalError::Overflow);
        QCOMPARE(NumericValue(value), before);
        QCOMPARE(DecimalValue::round(value, 1000, value), DecimalError::ResourceLimit);
        QCOMPARE(NumericValue(value), before);
        const QPair<const char *, const char *> roots[] = {{"-0", "-0"}, {"-8", "-2"},
            {"1e999", "1e333"}, {"1e-999", "1e-333"}};
        for (const auto &root : roots)
        {
            QCOMPARE(DecimalValue::parse(QString::fromLatin1(root.first), value), DecimalError::None);
            bool exact = false;
            QCOMPARE(DecimalValue::cubeRootExact(value, value, exact), DecimalError::None);
            QVERIFY(exact);
            QCOMPARE(NumericValue(value), decimalNumber(QString::fromLatin1(root.second)));
        }
        QCOMPARE(DecimalValue::parse(QStringLiteral("2"), value), DecimalError::None);
        bool exact = true;
        QCOMPARE(DecimalValue::cubeRootExact(value, value, exact), DecimalError::None);
        QVERIFY(!exact);
        QCOMPARE(NumericValue(value), decimalNumber(QStringLiteral("2")));
    }
    void newFunctionNamesPreserveCustomParametersAndSessions()
    {
        const QStringList newNames = {"trunc", "asin", "acos", "atan", "atan2", "cbrt", "rad", "deg", "log2", "hypot", "sum", "avg", "median"};
        for (const auto &name : newNames)
        {
            CustomFormula named, parameter;
            QVERIFY2(CustomFormula::parse(name + QStringLiteral("=x+1"), named).isEmpty(), qPrintable(name));
            QVERIFY2(CustomFormula::parse(QStringLiteral("A=") + name + QStringLiteral("+1"), parameter).isEmpty(), qPrintable(name));
            QCOMPARE(parameter.parameters(), QStringList({name}));
        }
        CustomFormula formula;
        QVERIFY(CustomFormula::parse(QStringLiteral("A=log2+log2(x)+sum(sum,x)"), formula).isEmpty());
        QCOMPARE(formula.parameters(), QStringList({"log2", "x", "sum"}));
        QString expression;
        QVERIFY(formula.substitute(QStringLiteral("log2=2\nx=8\nsum=4"), expression).isEmpty());
        const auto substituted = ExpressionEngine::evaluate(expression);
        QVERIFY2(substituted.ok, qPrintable(substituted.text));
        QCOMPARE(asDouble(substituted.value), 17.0);
        QVERIFY(substituted.value.isBinary());
        QCOMPARE(substituted.value.sources(), unsigned(NumericValue::Approximate));
        // 新增函数前即可成立的 v4 自定义参数/公式名，升级后仍可恢复原快照。
        CalculationSession session;
        QString error;
        const QString definition = QStringLiteral("avg=sum+log2+atan2");
        const QString input = QStringLiteral("sum=2\nlog2=4\natan2=8");
        const auto record = session.history.calculateCustom(definition, input, error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY(record.result.ok);
        session.customInput = {input, input.size(), input.size(), definition};
        session.input = session.customInput;
        const auto bytes = SessionFormat::encode(session);
        CalculationSession restored;
        QVERIFY2(SessionFormat::decode(bytes, restored).isEmpty(), bytes.constData());
        QCOMPARE(SessionFormat::encode(restored), bytes);
        QCOMPARE(restored.history.answer(), decimalNumber(QStringLiteral("14")));
        QCOMPARE(restored.input.customDefinition, definition);
        const auto next = restored.history.calculateCustom(QStringLiteral("A=round(avg(x,y),2)+log2(z)"),
            QStringLiteral("x=1.005\ny=1.005\nz=8"), error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY2(next.result.ok, qPrintable(next.result.text));
        QVERIFY(std::abs(asDouble(next.result.value) - 4.01) < 1e-14);
    }
    void integerTextUsesSavedValue_data()
    {
        QTest::addColumn<QString>("expression");
        QTest::addColumn<QString>("expected");
        QTest::newRow("decimal") << QStringLiteral("9007199254740993") << QStringLiteral("9007199254740993");
        QTest::newRow("fraction") << QStringLiteral("1.5") << QString();
        QTest::newRow("small") << QStringLiteral("1e-999") << QString();
        QTest::newRow("negative-zero") << QStringLiteral("-0") << QStringLiteral("0");
        QTest::newRow("rounded-integer") << QStringLiteral("floor(1/3)") << QStringLiteral("0");
        QTest::newRow("approximate-zero") << QStringLiteral("sin(0)") << QStringLiteral("0");
        QTest::newRow("conversion-loss-integer") << QStringLiteral("floor(sin(0)+0.1)") << QStringLiteral("0");
        QTest::newRow("approximate-fraction") << QStringLiteral("sin(1)") << QString();
        QTest::newRow("exact-binary-integer") << QStringLiteral("18446744073709549568+sin(0)") << QStringLiteral("18446744073709549568");
        QTest::newRow("binary-over-uint64") << QStringLiteral("18446744073709551615+sin(0)") << QStringLiteral("18446744073709551616");
        QTest::newRow("signed-minimum") << QStringLiteral("-9223372036854775808+sin(0)") << QStringLiteral("-9223372036854775808");
        QTest::newRow("scientific-integer") << QStringLiteral("1e21") << QStringLiteral("1000000000000000000000");
    }
    void integerTextUsesSavedValue()
    {
        QFETCH(QString, expression);
        QFETCH(QString, expected);
        const auto result = ExpressionEngine::evaluate(expression);
        QVERIFY2(result.ok, qPrintable(result.text));
        const auto before = result.value;
        QCOMPARE(result.value.integerText(), expected);
        QCOMPARE(result.value, before);
        if (expression == QStringLiteral("18446744073709549568+sin(0)"))
            QVERIFY(result.value.text() != expected);
        // 整数正文不依赖区域或浮点舍入模式；调用后保留原环境。
        RestoreLocale locale;
        QLocale::setDefault(QLocale(QLocale::German));
        const int rounding = std::fegetround();
        for (int mode : {FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO, FE_TONEAREST})
        {
            std::fesetround(mode);
            const auto actual = result.value.integerText();
            const int after = std::fegetround();
            std::fesetround(rounding);
            QCOMPARE(actual, expected);
            QCOMPARE(after, mode);
        }
    }
    void mixedExportKeepsIntegerContexts_data()
    {
        QTest::addColumn<bool>("markdown");
        QTest::newRow("txt") << false;
        QTest::newRow("markdown") << true;
    }
    void mixedExportKeepsIntegerContexts()
    {
        QFETCH(bool, markdown);
        CalculationHistory history;
        const auto math = history.calculate(QStringLiteral("1/3"));
        QString error;
        const auto custom = history.calculateCustom(QStringLiteral("A=x+sin(0)"), QStringLiteral("x=2"), error);
        QVERIFY(error.isEmpty());
        const auto negative = history.calculateProgrammer(QStringLiteral("0xFF"), {8, true});
        QCOMPARE(negative.calculationText(), QStringLiteral("程序员 · 8 位 · 有符号\n0xFF\nDEC  -1\nHEX  0xFF\nBIN  1111 1111\nOCT  0o377"));
        history.calculateProgrammer(QStringLiteral("255+1"), {8, false});
        history.calculateProgrammer(QStringLiteral("ans+65535+1"), {16, false});
        history.calculateProgrammer(QStringLiteral("ans+4294967295+1"), {32, false});
        const auto wrapped = history.calculateProgrammer(QStringLiteral("ans+18446744073709551615+1"), {64, false});
        QCOMPARE(wrapped.sourceText(), QStringLiteral("含 8 位回绕；含 16 位回绕；含 32 位回绕；含 64 位回绕"));
        const auto maximum = history.calculateProgrammer(QStringLiteral("18446744073709551615"), {64, false});
        const auto minimum = history.calculateProgrammer(QStringLiteral("-9223372036854775808"), {64, true});
        const auto failure = history.calculateProgrammer(QStringLiteral("1/0\n```\n中文😀"), {16, true});
        QVERIFY(!failure.result.ok);
        QCOMPARE(failure.calculationText(), QStringLiteral("程序员 · 16 位 · 有符号\n") + failure.expression
                 + QStringLiteral("\n无法计算：") + failure.result.text);
        QVERIFY(!failure.calculationText().contains(QStringLiteral("DEC")));
        const auto snapshot = history.records();
        const auto answer = history.answer();
        const auto integer = history.programmerAnswer();
        const auto format = markdown ? CalculationExport::Format::Markdown : CalculationExport::Format::Text;
        const auto bytes = CalculationExport::serialize(snapshot, format);
        const auto text = QString::fromUtf8(bytes);
        QVERIFY(!bytes.startsWith(QByteArray::fromHex("efbbbf")));
        QVERIFY(!bytes.contains('\r'));
        QCOMPARE(text.toUtf8(), bytes);
        QVERIFY(text.contains(math.calculationText()));
        QVERIFY(text.contains(custom.calculationText()));
        QVERIFY(text.contains(wrapped.calculationText()));
        QVERIFY(text.contains(maximum.calculationText()));
        QVERIFY(text.contains(minimum.calculationText()));
        QVERIFY(text.contains(failure.calculationText()));
        QVERIFY(text.contains(QStringLiteral("DEC  18446744073709551615\nHEX  0xFFFFFFFFFFFFFFFF")));
        QVERIFY(text.contains(QStringLiteral("DEC  -9223372036854775808\nHEX  0x8000000000000000")));
        int previous = -1;
        for (const auto &record : snapshot)
        {
            const int position = text.indexOf(record.calculationText(), previous + 1);
            QVERIFY(position > previous);
            previous = position;
        }
        if (markdown) QVERIFY(text.contains(QStringLiteral("````text\n") + failure.calculationText()));
        QCOMPARE(history.count(), snapshot.size());
        QCOMPARE(history.answer(), answer);
        QCOMPARE(history.programmerAnswer(), integer);
        history.calculateProgrammer(QStringLiteral("7"), {8, false});
        history.calculate(QStringLiteral("999"));
        QCOMPARE(CalculationExport::serialize(snapshot, format), bytes);
    }
    void mixedHistoryKeepsAnswersAndFrozenContexts()
    {
        CalculationHistory history, other;
        other.calculate(QStringLiteral("99"));
        other.calculateProgrammer(QStringLiteral("9007199254740993"), {64, false});
        QVector<CalculationRecord> frozen;
        frozen.append(history.calculate(QStringLiteral("1/3")));
        const auto math = history.answer();
        QString error;
        frozen.append(history.calculateCustom(QStringLiteral("A=x+ans"), QStringLiteral("x=0"), error));
        QVERIFY(error.isEmpty());
        QCOMPARE(frozen.last().answerBefore, math);
        QCOMPARE(history.answer(), math);
        unsigned sources = 0;
        for (int width : {8, 16, 32, 64})
        {
            const auto before = history.programmerAnswer();
            frozen.append(history.calculateProgrammer(
                QStringLiteral("ans+0x") + QString(width / 4, QLatin1Char('F')) + QStringLiteral("+1"), {width, false}));
            QVERIFY(frozen.last().result.ok);
            QCOMPARE(frozen.last().programmerAnswerBefore, before);
            QCOMPARE(frozen.last().programmerConfig, (ProgrammerConfig{width, false}));
            sources = sources * 2 + 1;
            QCOMPARE(history.programmerAnswer().sources(), sources);
            QCOMPARE(history.programmerAnswer().text(), QStringLiteral("0"));
            QCOMPARE(history.answer(), math);
            frozen.append(history.calculate(QStringLiteral("1/0")));
            QVERIFY(!frozen.last().result.ok);
            QCOMPARE(history.answer(), math);
        }
        const auto integer = history.programmerAnswer();
        frozen.append(history.calculateProgrammer(QStringLiteral("ans*0"), {16, true}));
        QCOMPARE(history.programmerAnswer().sources(), 15u);
        QCOMPARE(frozen.last().programmerAnswerBefore, integer);
        const auto preserved = history.programmerAnswer();
        frozen.append(history.calculateProgrammer(QStringLiteral("ans/0"), {8, true}));
        QVERIFY(!frozen.last().result.ok);
        QCOMPARE(frozen.last().programmerAnswerBefore, preserved);
        QCOMPARE(history.programmerAnswer(), preserved);
        frozen.append(history.calculateCustom(QStringLiteral("B=1/x"), QStringLiteral("x=0"), error));
        QVERIFY(error.isEmpty());
        QVERIFY(!frozen.last().result.ok);
        QCOMPARE(history.answer(), math);
        const auto rejected = history.calculateCustom(QStringLiteral("B=x"), QStringLiteral("x=1\ny=2"), error);
        QVERIFY(!error.isEmpty());
        QCOMPARE(rejected.id, quint64(0));
        QCOMPARE(history.count(), frozen.size());
        for (int index = 0; index < frozen.size(); ++index)
        {
            const auto &actual = history.records().at(index);
            const auto &expected = frozen.at(index);
            QCOMPARE(actual.id, quint64(index + 1));
            QCOMPARE(actual.expression, expected.expression);
            QCOMPARE(actual.programmer, expected.programmer);
            QCOMPARE(actual.customDefinition, expected.customDefinition);
            QCOMPARE(actual.parameterInput, expected.parameterInput);
            QCOMPARE(actual.answerBefore, expected.answerBefore);
            QCOMPARE(actual.programmerAnswerBefore, expected.programmerAnswerBefore);
            QCOMPARE(actual.programmerConfig, expected.programmerConfig);
            QCOMPARE(actual.programmerValue, expected.programmerValue);
            QCOMPARE(actual.result.value, expected.result.value);
            QCOMPARE(actual.result.ok, expected.result.ok);
            QCOMPARE(actual.result.error, expected.result.error);
            QCOMPARE(actual.result.errorPosition, expected.result.errorPosition);
            QCOMPARE(actual.result.errorLength, expected.result.errorLength);
        }
        history.clear();
        QCOMPARE(history.count(), 0);
        QCOMPARE(history.answer(), NumericValue());
        QCOMPARE(history.programmerAnswer(), ProgrammerValue());
        QCOMPARE(other.answer().text(), QStringLiteral("99"));
        QCOMPARE(other.programmerAnswer().text(), QStringLiteral("9007199254740993"));
        QCOMPARE(history.calculateProgrammer(QStringLiteral("ans+1"), {64, true}).id, quint64(1));
        QCOMPARE(history.programmerAnswer().sources(), 0u);
    }
    void programmerRadixFormatting_data()
    {
        QTest::addColumn<int>("width");
        QTest::addColumn<bool>("signedMode");
        QTest::addColumn<bool>("maximumBits");
        for (int width : {8, 16, 32, 64})
            for (bool signedMode : {false, true})
                for (bool maximumBits : {false, true})
                    QTest::newRow(qPrintable(QStringLiteral("%1-%2-%3").arg(width).arg(signedMode).arg(maximumBits)))
                        << width << signedMode << maximumBits;
    }
    void programmerRadixFormatting()
    {
        QFETCH(int, width);
        QFETCH(bool, signedMode);
        QFETCH(bool, maximumBits);
        const QString expression = maximumBits ? QStringLiteral("0x") + QString(width / 4, QLatin1Char('F')) : QStringLiteral("0");
        const auto result = ProgrammerEngine::evaluate(expression, {width, signedMode});
        QVERIFY(result.ok);
        QCOMPARE(result.value.hexText(), QStringLiteral("0x") + QString(width / 4, maximumBits ? QLatin1Char('F') : QLatin1Char('0')));
        const QString binary = result.value.binaryText();
        QCOMPARE(binary.size(), width + width / 4 - 1);
        const auto groups = binary.split(QLatin1Char(' '));
        QCOMPARE(groups.size(), width / 4);
        for (const auto &group : groups) QCOMPARE(group, maximumBits ? QStringLiteral("1111") : QStringLiteral("0000"));
        // 显示值重新按原配置解析，检查补位及八进制位模式不受符号解释影响。
        for (const auto &literal : {result.value.hexText(), result.value.octalText(),
                                   QStringLiteral("0b") + QString(binary).remove(QLatin1Char(' '))})
        {
            const auto parsed = ProgrammerEngine::evaluate(literal, {width, signedMode});
            QVERIFY(parsed.ok);
            QCOMPARE(parsed.value, result.value);
        }
        if (maximumBits && signedMode) QCOMPARE(result.value.text(), QStringLiteral("-1"));
        if (!maximumBits) QCOMPARE(result.value.octalText(), QStringLiteral("0o0"));
    }
    void programmerRecordSnapshotAndSessionSerialization()
    {
        CalculationSession session;
        session.history.calculate(QStringLiteral("2^3"));
        const auto first = session.history.calculateProgrammer(QStringLiteral("255+1"), {8, false});
        const auto second = session.history.calculateProgrammer(QStringLiteral("ans+1"), {16, false});
        session.history.calculateProgrammer(QStringLiteral("1/0"), {32, true});
        QCOMPARE(first.valueText(), QStringLiteral("0"));
        QCOMPARE(second.valueText(), QStringLiteral("1"));
        QCOMPARE(second.sourceText(), QStringLiteral("含 8 位回绕"));
        QCOMPARE(first.programmerValue.hexText(), QStringLiteral("0x00"));
        QCOMPARE(second.programmerValue.hexText(), QStringLiteral("0x0001"));
        QCOMPARE(session.history.answer().text(), QStringLiteral("8"));
        QCOMPARE(session.history.programmerAnswer().text(), QStringLiteral("1"));
        QCOMPARE(second.programmerAnswerBefore, first.programmerValue);
        CalculationSession restored;
        const auto bytes = SessionFormat::encode(session);
        QVERIFY(SessionFormat::decode(bytes, restored).isEmpty());
        QCOMPARE(SessionFormat::encode(restored), bytes);
        QCOMPARE(restored.history.programmerAnswer(), second.programmerValue);
        QVERIFY(!CalculationExport::serialize(session.history.records(), CalculationExport::Format::Text).isEmpty());
        QVERIFY(!CalculationExport::serialize(session.history.records(), CalculationExport::Format::Markdown).isEmpty());
        CalculationHistory math;
        math.calculate(QStringLiteral("42"));
        QVERIFY(math.restoreRecords(session.history.records()));
        QCOMPARE(math.answer(), session.history.answer());
        QCOMPARE(math.programmerAnswer(), session.history.programmerAnswer());
        session.history.clear();
        QCOMPARE(session.history.answer().text(), QStringLiteral("0"));
        QCOMPARE(session.history.programmerAnswer().text(), QStringLiteral("0"));
        QVERIFY(!SessionFormat::encode(session).isEmpty());
        session.programmerInput.programmer = true;
        session.programmerInput.text = QStringLiteral("0xF+");
        QVERIFY(SessionFormat::decode(SessionFormat::encode(session), restored).isEmpty());
        QCOMPARE(restored.programmerInput.text, session.programmerInput.text);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("protected.calctabdd"));
        CalculationSessionFile file;
        CalculationSession blank;
        QVERIFY(file.create(path, blank).isEmpty());
        QFile read(path);
        QVERIFY(read.open(QIODevice::ReadOnly));
        const auto contents = read.readAll();
        read.close();
        QVERIFY(file.save(session).isEmpty());
        QVERIFY(read.open(QIODevice::ReadOnly));
        const auto saved = read.readAll();
        QVERIFY(saved != contents);
        QVERIFY(SessionFormat::decode(saved, restored).isEmpty());
        QCOMPARE(restored.programmerInput.text, QStringLiteral("0xF+"));
    }
    void programmerSessionBitsAndSources_data()
    {
        QTest::addColumn<int>("width");
        QTest::addColumn<bool>("signedMode");
        QTest::addColumn<qulonglong>("raw");
        QTest::addColumn<uint>("sources");
        for (int width : {8, 16, 32, 64})
            for (bool signedMode : {false, true})
                for (quint64 raw : {quint64(0), quint64(1) << (width - 1),
                     std::numeric_limits<quint64>::max() >> (64 - width)})
                    for (unsigned sources : {0u, 1u, 10u, 15u})
                    {
                        const auto name = QStringLiteral("%1%2-%3-%4").arg(signedMode ? 'S' : 'U').arg(width).arg(raw).arg(sources);
                        QTest::newRow(qPrintable(name)) << width << signedMode << qulonglong(raw) << sources;
                    }
        QTest::newRow("above-2-to-53") << 64 << false << qulonglong(9007199254740993ULL) << 1u;
    }
    void programmerSessionBitsAndSources()
    {
        QFETCH(int, width);
        QFETCH(bool, signedMode);
        QFETCH(qulonglong, raw);
        QFETCH(uint, sources);
        const ProgrammerConfig config{width, signedMode};
        const auto hex = QString::number(raw, 16).rightJustified(width / 4, QLatin1Char('0'));
        ProgrammerValue value;
        QVERIFY(ProgrammerValue::restore(hex, config, sources, value));
        CalculationRecord record;
        record.id = 1;
        record.programmer = true;
        record.programmerConfig = config;
        record.programmerValue = value;
        // 与实际求值刻意不同：恢复读取保存值，不能重新计算这个除零表达式。
        record.expression = QStringLiteral("1/0");
        record.result.ok = true;
        CalculationSession original;
        QVERIFY(original.history.restoreRecords({record}));
        original.programmerInput = {QStringLiteral("  ans+😀 "), 3, 8, {}, {}, true, config};
        original.input = original.programmerInput;
        const auto bytes = SessionFormat::encode(original);
        const auto root = QJsonDocument::fromJson(bytes).object();
        QCOMPARE(root.value("version").toInt(), 4);
        QCOMPARE(root.value("programmerAnswer").toObject().value("bits"), QJsonValue(hex));
        QVERIFY(root.value("records").toArray().first().toObject().value("value").toObject().value("bits").isString());
        CalculationSession restored;
        QVERIFY2(SessionFormat::decode(bytes, restored).isEmpty(), bytes.constData());
        QCOMPARE(restored.history.programmerAnswer(), value);
        QCOMPARE(restored.history.records().first().result.text, value.text());
        QCOMPARE(restored.input.programmerConfig, config);
        QCOMPARE(restored.input.position, 3);
        QCOMPARE(restored.input.anchor, 8);
        QCOMPARE(SessionFormat::encode(restored), bytes);
        const auto before = value;
        QVERIFY(!ProgrammerValue::restore(QStringLiteral("bad"), config, sources, value));
        QCOMPARE(value, before);
        QVERIFY(!ProgrammerValue::restore(hex, config, 16u, value));
        QCOMPARE(value, before);
    }
    void mixedSessionRestoresBothAnswerChains()
    {
        CalculationSession original;
        original.history.calculate(QStringLiteral("sin(1/3)"));
        QString error;
        original.history.calculateCustom(QStringLiteral("A=x+ans"), QStringLiteral("x=1"), error);
        QVERIFY(error.isEmpty());
        for (int width : {8, 16, 32, 64})
        {
            const auto record = original.history.calculateProgrammer(QStringLiteral("ans+(~0)+1"), {width, false});
            QVERIFY(record.result.ok);
        }
        original.history.calculateProgrammer(QStringLiteral("1<<64"), {64, false});
        original.history.calculate(QStringLiteral("ln(0)"));
        original.normalInput = {QStringLiteral("普通😀\n"), 1, 5};
        original.customInput = {QStringLiteral("x=7"), 3, 1, QStringLiteral("A=x+ans"), QStringLiteral("unconfirmed(")};
        original.programmerInput = {QStringLiteral("ans+"), 4, 2, {}, {}, true, {16, true}};
        original.draft = original.customInput;
        original.input = {QStringLiteral("ans+2"), 3, 5, {}, {}, true, {32, true}};
        original.historyPosition = 2;
        original.recalledInputs.insert(3, original.input);
        original.recalledInputs.insert(2, {QStringLiteral("x=11"), 2, 4, QStringLiteral("A=x+ans")});
        const auto bytes = SessionFormat::encode(original);
        CalculationSession restored;
        QVERIFY2(SessionFormat::decode(bytes, restored).isEmpty(), bytes.constData());
        QCOMPARE(SessionFormat::encode(restored), bytes);
        QCOMPARE(restored.history.answer(), original.history.answer());
        QCOMPARE(restored.history.programmerAnswer(), original.history.programmerAnswer());
        QCOMPARE(restored.history.programmerAnswer().sources(), 15u);
        QCOMPARE(restored.history.records().at(6).result.error, CalculationError::Domain);
        QCOMPARE(restored.history.records().last().result.error, CalculationError::Domain);
        QCOMPARE(restored.recalledInputs.value(3).programmerConfig, (ProgrammerConfig{32, true}));
        QCOMPARE(restored.draft.customDefinition, original.customInput.customDefinition);
        QVERIFY(restored.draft.definitionDraft.isNull());
        QVERIFY(restored.customInput.definitionDraft.isNull());
        for (int i = 0; i < original.history.count(); ++i)
        {
            const auto &a = original.history.records().at(i), &b = restored.history.records().at(i);
            QCOMPARE(a.calculationText(), b.calculationText());
            QCOMPARE(a.answerBefore, b.answerBefore);
            QCOMPARE(a.programmerAnswerBefore, b.programmerAnswerBefore);
        }
        QCOMPARE(restored.history.calculateProgrammer(QStringLiteral("ans+1"), {16, false}).valueText(), QStringLiteral("1"));
        QCOMPARE(restored.history.programmerAnswer().sources(), 15u);
        QCOMPARE(restored.history.calculate(QStringLiteral("ans")).result.value, original.history.answer());
    }
    void corruptProgrammerSessionsAreAtomic_data()
    {
        QTest::addColumn<QString>("path");
        QTest::addColumn<QJsonValue>("replacement");
        const auto row = [](const char *name, const char *path, const QJsonValue &value) {
            QTest::newRow(name) << QString::fromLatin1(path) << value;
        };
        for (const auto *target : {"programmerAnswer", "record.value", "record.programmerAnswerBefore"})
        {
            const QString prefix = QString::fromLatin1(target);
            const auto add = [&prefix](const char *name, const char *field, const QJsonValue &value) {
                const auto title = prefix + QLatin1Char('-') + QString::fromLatin1(name);
                QTest::newRow(qPrintable(title)) << prefix + QLatin1Char('.') + QString::fromLatin1(field) << value;
            };
            add("numeric-bits", "bits", 9007199254740992.0);
            add("missing-bits", "bits", QJsonValue(QJsonValue::Undefined));
            add("short-bits", "bits", "0");
            add("long-bits", "bits", "00000000000000000");
            add("uppercase-bits", "bits", "FFFFFFFFFFFFFFFF");
            add("prefix-bits", "bits", "0xffffffffffffffff");
            add("nonhex-bits", "bits", "zzzzzzzzzzzzzzzz");
            add("signed-bits", "bits", "-000000000000001");
            add("unknown-kind", "kind", "binary64");
            add("unknown-width", "config.bitWidth", 24);
            add("string-width", "config.bitWidth", "64");
            add("fractional-width", "config.bitWidth", 63.5);
            add("numeric-sign", "config.isSigned", 1);
            add("missing-sign", "config.isSigned", QJsonValue(QJsonValue::Undefined));
            add("unknown-source", "sources", QJsonArray{8, 24});
            add("duplicate-source", "sources", QJsonArray{8, 8});
            add("unsorted-source", "sources", QJsonArray{64, 8});
            add("string-source", "sources", QJsonArray{"8"});
            add("fractional-source", "sources", QJsonArray{8.5});
            add("nonarray-source", "sources", "8");
            add("unexpected-field", "extra", true);
        }
        row("answer-value-mismatch", "programmerAnswer.bits", "0000000000000001");
        row("answer-sign-mismatch", "programmerAnswer.config.isSigned", true);
        row("answer-source-mismatch", "programmerAnswer.sources", QJsonArray{8});
        row("before-value-mismatch", "record.programmerAnswerBefore.bits", "00000001");
        row("before-source-mismatch", "record.programmerAnswerBefore.sources", QJsonArray{8});
        row("record-config-mismatch", "record.programmerConfig.isSigned", true);
        row("unknown-record-mode", "record.mode", "future");
        row("wrong-record-mode", "record.mode", "normal");
        row("integer-custom-definition", "record.customDefinition", "A=x");
        row("integer-parameters", "record.parameterInput", "x=1");
        row("missing-programmer-buffer", "programmerInput", QJsonValue(QJsonValue::Undefined));
        row("wrong-buffer-mode", "programmerInput.mode", "normal");
        row("math-buffer-mode", "normalInput.mode", "programmer");
        row("custom-buffer-mode", "customInput.mode", "programmer");
        row("invalid-input-mode", "input.mode", "future");
        row("invalid-input-config", "input.programmerConfig.bitWidth", 7);
        row("invalid-input-selection", "input.anchor", 100);
        row("math-config-contamination", "normalInput.programmerConfig.isSigned", true);
        row("unexpected-root-field", "extra", true);
        row("recalled-missing-current", "recalledInputs", QJsonObject());
        row("recalled-input-mismatch", "input.text", "ans-1");
        row("recalled-mode-mismatch", "recalledInputs.1.mode", "normal");
        row("unknown-recalled-id", "recalledInputs.2", QJsonObject());
    }
    void corruptProgrammerSessionsAreAtomic()
    {
        QFETCH(QString, path);
        QFETCH(QJsonValue, replacement);
        CalculationSession original;
        original.history.calculateProgrammer(QStringLiteral("0xFFFFFFFFFFFFFFFF"), {64, false});
        original.input = {QStringLiteral("ans+1"), 5, 2, {}, {}, true, {64, false}};
        original.historyPosition = 0;
        original.recalledInputs.insert(1, original.input);
        auto root = QJsonDocument::fromJson(SessionFormat::encode(original)).object();
        const bool recordTarget = path.startsWith(QStringLiteral("record."));
        const auto fields = (recordTarget ? path.mid(7) : path).split(QLatin1Char('.'));
        const auto patch = [&](QJsonObject object, const auto &self, int depth) -> QJsonObject {
            const QString field = fields.at(depth);
            if (depth == fields.size() - 1) object.insert(field, replacement);
            else object.insert(field, self(object.value(field).toObject(), self, depth + 1));
            return object;
        };
        if (recordTarget)
        {
            auto records = root.value("records").toArray();
            records[0] = patch(records.first().toObject(), patch, 0);
            root.insert("records", records);
        }
        else root = patch(root, patch, 0);
        CalculationSession destination;
        destination.history.calculate(QStringLiteral("42"));
        destination.history.calculateProgrammer(QStringLiteral("255+1"), {8, false});
        destination.programmerInput = {QStringLiteral("草稿😀"), 1, 4, {}, {}, true, {16, true}};
        const auto before = SessionFormat::encode(destination);
        QVERIFY2(!SessionFormat::decode(QJsonDocument(root).toJson(), destination).isEmpty(), qPrintable(path));
        QCOMPARE(SessionFormat::encode(destination), before);
    }
    void programmerReference_data()
    {
        QTest::addColumn<int>("width");
        QTest::addColumn<bool>("signedMode");
        QTest::addColumn<QString>("formula");
        QTest::addColumn<QString>("error");
        QTest::addColumn<QString>("expected");
        QTest::addColumn<QString>("expectedBits");
        QTest::addColumn<uint>("sources");
        QFile file(QFINDTESTDATA("data/programmer_vectors.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto rows = QJsonDocument::fromJson(file.readAll()).array();
        QCOMPARE(rows.size(), 1896);
        for (const auto &entry : rows)
        {
            const auto row = entry.toObject();
            QTest::newRow(qPrintable(row.value("name").toString())) << row.value("width").toInt()
                << row.value("signed").toBool() << row.value("expression").toString()
                << row.value("error").toString() << row.value("text").toString()
                << row.value("bits").toString() << uint(row.value("sources").toInt());
        }
    }
    void programmerReference()
    {
        QFETCH(int, width);
        QFETCH(bool, signedMode);
        QFETCH(QString, formula);
        QFETCH(QString, error);
        QFETCH(QString, expected);
        QFETCH(QString, expectedBits);
        QFETCH(uint, sources);
        const auto result = ProgrammerEngine::evaluate(formula, {width, signedMode});
        if (error != QStringLiteral("None"))
        {
            QVERIFY2(!result.ok, qPrintable(formula));
            QCOMPARE(result.error, error == QStringLiteral("Domain") ? CalculationError::Domain
                                                                   : CalculationError::DivisionByZero);
            QVERIFY(result.errorPosition >= 0 && result.errorLength > 0);
            QVERIFY(result.errorPosition + result.errorLength <= formula.size());
            return;
        }
        QVERIFY2(result.ok, qPrintable(formula + QStringLiteral(": ") + result.text));
        QCOMPARE(result.text, expected);
        QCOMPARE(result.value.text(), expected);
        QCOMPARE(QString::number(result.value.bits(), 16), expectedBits);
        QCOMPARE(result.value.config().bitWidth, width);
        QCOMPARE(result.value.config().isSigned, signedMode);
        QCOMPARE(result.value.sources(), sources);
        QCOMPARE(result.error, CalculationError::None);
        QCOMPARE(result.errorPosition, -1);
        QCOMPARE(result.errorLength, 0);
    }
    void programmerRules_data()
    {
        QTest::addColumn<QString>("formula");
        QTest::addColumn<int>("width");
        QTest::addColumn<bool>("signedMode");
        QTest::addColumn<QString>("expected");
        QTest::addColumn<uint>("sources");
        struct Example { const char *formula; int width; bool signedMode; const char *expected; uint sources; };
        const Example examples[] = {
            {"255", 8, false, "255", 0}, {"0xFF", 8, false, "255", 0},
            {"0b11111111", 8, false, "255", 0}, {"0o377", 8, false, "255", 0},
            {"010", 8, false, "10", 0}, {"0x10+0b10+0o10+10", 8, false, "36", 0},
            {"0XFFFF_FFFF", 32, false, "4294967295", 0}, {"0B1111_0000", 32, false, "240", 0},
            {"0O377", 32, false, "255", 0}, {"1_000", 32, false, "1000", 0},
            {"(0x12 & 0x0F) << 4", 16, false, "32", 0},
            {"0xFF^0x0F", 8, false, "240", 0}, {"~0x0F", 8, false, "240", 0},
            {"0x10|0x03", 8, false, "19", 0}, {"2^3", 8, false, "1", 0},
            {"1+2<<3", 8, false, "24", 0}, {"1<<2+1", 8, false, "8", 0},
            {"1|2^3&4", 8, false, "3", 0}, {"~1&3", 8, false, "2", 0},
            {"2^3^2", 8, false, "3", 0}, {"8/4/2", 8, false, "1", 0},
            {"8>>1>>1", 8, false, "2", 0}, {"20-6-3", 8, false, "11", 0},
            {"255+1", 8, false, "0", 1}, {"(255+1)/2", 8, false, "0", 1},
            {"127+1", 8, true, "-128", 1}, {"-1", 8, false, "255", 1},
            {"7/3", 8, true, "2", 0}, {"-7/3", 8, true, "-2", 0},
            {"-7%3", 8, true, "-1", 0}, {"7%-3", 8, true, "1", 0},
            {"0x80>>1", 8, true, "-64", 0}, {"0x80>>>1", 8, true, "64", 0},
            {"0x80>>>0", 8, true, "-128", 0}, {"-3>>1", 8, true, "-2", 0},
            {"-3/2", 8, true, "-1", 0}, {"64<<1", 8, true, "-128", 1},
            {"-1<<1", 8, true, "-2", 0}, {"128<<1", 8, false, "0", 1},
            {"-(-128)", 8, true, "-128", 1}, {"-128/-1", 8, true, "-128", 1},
            {"-128%-1", 8, true, "0", 0}, {"1<<(255+1)", 8, false, "1", 1},
            {"(255+1)*0", 8, false, "0", 1}, {"(255+1)^(255+1)", 8, false, "0", 1},
            {"18446744073709551615", 64, false, "18446744073709551615", 0},
            {"0xFFFFFFFFFFFFFFFF", 64, false, "18446744073709551615", 0},
            {"18446744073709551615+1", 64, false, "0", 8},
            {"9007199254740993+2", 64, false, "9007199254740995", 0},
            {"18446744073709551615/3", 64, false, "6148914691236517205", 0},
            {"0xFFFFFFFFFFFFFFFF*0xFFFFFFFFFFFFFFFF", 64, false, "1", 8},
            {"0xFFFFFFFFFFFFFFFF*0xFFFFFFFFFFFFFFFF", 64, true, "1", 0},
            {"-9223372036854775808/-1", 64, true, "-9223372036854775808", 8},
            {"-9223372036854775808%-1", 64, true, "0", 0},
            {"-9223372036854775808>>63", 64, true, "-1", 0},
            {"-9223372036854775808>>>63", 64, true, "1", 0},
            {"-1<<63", 64, true, "-9223372036854775808", 0},
            {"1<<63", 64, true, "-9223372036854775808", 8},
            {"1<<63", 64, false, "9223372036854775808", 0}
        };
        for (const auto &example : examples)
        {
            const QByteArray name = QByteArray(example.formula) + (example.signedMode ? "-s" : "-u") + QByteArray::number(example.width);
            QTest::newRow(name) << QString::fromLatin1(example.formula) << example.width << example.signedMode
                               << QString::fromLatin1(example.expected) << example.sources;
        }
    }
    void programmerRules()
    {
        QFETCH(QString, formula);
        QFETCH(int, width);
        QFETCH(bool, signedMode);
        QFETCH(QString, expected);
        QFETCH(uint, sources);
        RestoreLocale locale;
        QLocale::setDefault(QLocale(QLocale::German));
        const auto result = ProgrammerEngine::evaluate(formula, {width, signedMode});
        QVERIFY2(result.ok, qPrintable(result.text));
        QCOMPARE(result.text, expected);
        QCOMPARE(result.value.sources(), sources);
        QCOMPARE(result.value.sourceText(), sources ? QStringLiteral("含 %1 位回绕").arg(width) : QString());
    }
    void programmerErrors_data()
    {
        QTest::addColumn<QString>("formula");
        QTest::addColumn<int>("kind");
        QTest::addColumn<int>("position");
        QTest::addColumn<int>("length");
        struct Example { const char *text; CalculationError kind; int position; int length; };
        const Example cases[] = {
            {"", CalculationError::Syntax, 0, 0}, {" \t", CalculationError::Syntax, 2, 0},
            {"256", CalculationError::Overflow, 0, 3}, {"0x100", CalculationError::Overflow, 0, 5},
            {"999999999999999999999999999999", CalculationError::Overflow, 0, 30},
            {"0b102", CalculationError::Syntax, 4, 1}, {"0o8", CalculationError::Syntax, 2, 1},
            {"0xG", CalculationError::Syntax, 2, 1}, {"0x", CalculationError::Syntax, 2, 0},
            {"0x_FF", CalculationError::Syntax, 2, 1}, {"1__0", CalculationError::Syntax, 1, 1},
            {"1_", CalculationError::Syntax, 1, 1}, {"0b1_2", CalculationError::Syntax, 3, 1},
            {"1.5", CalculationError::Syntax, 1, 1}, {"1e2", CalculationError::Syntax, 1, 1},
            {"1,000", CalculationError::Syntax, 1, 1}, {"1 000", CalculationError::Syntax, 2, 1},
            {"1/0", CalculationError::DivisionByZero, 2, 1},
            {" 7 % (3-3) ", CalculationError::DivisionByZero, 5, 5},
            {"1<<8", CalculationError::Domain, 3, 1}, {"1>>>8", CalculationError::Domain, 4, 1},
            {"1<<-1", CalculationError::Domain, 3, 2}, {"1+(", CalculationError::Syntax, 3, 0},
            {"(1+2", CalculationError::Syntax, 4, 0}, {"1)", CalculationError::Syntax, 1, 1},
            {"2(3)", CalculationError::Syntax, 1, 1}, {"sqrt(4)", CalculationError::UnknownName, 0, 4},
            {"pi", CalculationError::UnknownName, 0, 2}, {"ans2", CalculationError::UnknownName, 0, 4},
            {"1==1", CalculationError::Syntax, 1, 2}, {"1&&2", CalculationError::Syntax, 1, 2},
            {"1||2", CalculationError::Syntax, 1, 2}, {"1<2", CalculationError::Syntax, 1, 1},
            {"1=2", CalculationError::Syntax, 1, 1}, {"!1", CalculationError::Syntax, 0, 1},
            {"1**2", CalculationError::Syntax, 1, 2}
        };
        for (const auto &example : cases)
            QTest::newRow(example.text) << QString::fromLatin1(example.text) << int(example.kind)
                                       << example.position << example.length;
        QTest::newRow("surrogate") << QString::fromUtf8("1+😀") << int(CalculationError::Syntax) << 2 << 2;
        QTest::newRow("unicode-digit") << QString::fromUtf8("１") << int(CalculationError::Syntax) << 0 << 1;
        QTest::newRow("leading-separator") << QStringLiteral("_1") << int(CalculationError::Syntax) << 0 << 1;
    }
    void programmerErrors()
    {
        QFETCH(QString, formula);
        QFETCH(int, kind);
        QFETCH(int, position);
        QFETCH(int, length);
        const auto answer = ProgrammerEngine::evaluate(QStringLiteral("255+1"), {8, false}).value;
        const auto before = answer;
        const auto result = ProgrammerEngine::evaluate(formula, {8, false}, answer);
        QVERIFY2(!result.ok, qPrintable(formula));
        QCOMPARE(int(result.error), kind);
        QCOMPARE(result.errorPosition, position);
        QCOMPARE(result.errorLength, length);
        QVERIFY(!result.text.isEmpty());
        QCOMPARE(answer, before);
    }
    void programmerMinimumAndLimits()
    {
        for (int width : {8, 16, 32, 64})
        {
            const QString magnitude = QString::number(quint64(1) << (width - 1));
            for (const QString &formula : {QStringLiteral("-") + magnitude, QStringLiteral("-((") + magnitude + QStringLiteral("))")})
            {
                const auto value = ProgrammerEngine::evaluate(formula, {width, true});
                QVERIFY2(value.ok, qPrintable(value.text));
                QCOMPARE(value.text, QStringLiteral("-") + magnitude);
                QCOMPARE(value.value.sources(), 0u);
            }
            for (const QString &formula : {magnitude, magnitude + QStringLiteral("+0"),
                                           QStringLiteral("-(") + magnitude + QStringLiteral("+0)"),
                                           QStringLiteral("-(+") + magnitude + QStringLiteral(")"),
                                           QStringLiteral("~(") + magnitude + QStringLiteral(")")})
            {
                const auto result = ProgrammerEngine::evaluate(formula, {width, true});
                QVERIFY(!result.ok);
                QCOMPARE(result.error, CalculationError::Overflow);
                QCOMPARE(formula.mid(result.errorPosition, result.errorLength), magnitude);
            }
            const auto negativeShift = ProgrammerEngine::evaluate(QStringLiteral("1<<-1"), {width, true});
            QCOMPARE(negativeShift.error, CalculationError::Domain);
            for (int count : {0, width - 1, width})
                QCOMPARE(ProgrammerEngine::evaluate(QStringLiteral("1<<%1").arg(count), {width, false}).ok, count < width);
        }
        for (int depth : {128, 129})
        {
            const QString parentheses = QString(depth, QLatin1Char('(')) + QStringLiteral("1") + QString(depth, QLatin1Char(')'));
            const QString unary = QString(depth, QLatin1Char('-')) + QStringLiteral("1");
            for (const auto &formula : {parentheses, unary})
            {
                const auto result = ProgrammerEngine::evaluate(formula);
                QCOMPARE(result.ok, depth == 128);
                if (!result.ok) QCOMPARE(result.error, CalculationError::Limit);
            }
        }
        const QString longFormula = QStringLiteral("1+").repeated(2047) + QStringLiteral("1 ");
        QCOMPARE(longFormula.size(), 4096);
        const auto longResult = ProgrammerEngine::evaluate(longFormula, {8, false});
        QVERIFY(longResult.ok);
        QCOMPARE(longResult.text, QStringLiteral("0"));
        QCOMPARE(longResult.value.sources(), uint(ProgrammerValue::Wrap8));
        const auto tooLong = ProgrammerEngine::evaluate(longFormula + QLatin1Char(' '));
        QCOMPARE(tooLong.error, CalculationError::Limit);
        QCOMPARE(tooLong.errorPosition, 4096);
        QCOMPARE(tooLong.errorLength, 1);
        QVERIFY(ProgrammerEngine::evaluate(QString(4095, QLatin1Char('0')) + QLatin1Char('1')).ok);
        QCOMPARE(ProgrammerEngine::evaluate(QStringLiteral("4294967295")).text, QStringLiteral("4294967295"));
        QCOMPARE(ProgrammerEngine::evaluate(QStringLiteral("4294967296")).error, CalculationError::Overflow);
        QCOMPARE(ExpressionEngine::evaluate(QStringLiteral("2^3")).text, QStringLiteral("8"));
    }
    void programmerAnswerSourcesAndFailureProtection()
    {
        ProgrammerValue answer;
        unsigned sources = 0;
        for (int width : {8, 16, 32, 64})
        {
            const auto formula = QStringLiteral("ans+0x") + QString(width / 4, QLatin1Char('F')) + QStringLiteral("+1");
            const auto result = ProgrammerEngine::evaluate(formula, {width, false}, answer);
            QVERIFY(result.ok);
            sources = sources * 2 + 1;
            QCOMPARE(result.value.sources(), sources);
            QCOMPARE(result.value.text(), QStringLiteral("0"));
            answer = result.value;
            for (const auto &reuse : {QStringLiteral("ANS-ans"), QStringLiteral("ans*0"), QStringLiteral("~ans & 0")})
            {
                const auto reused = ProgrammerEngine::evaluate(reuse, {width, false}, answer);
                QVERIFY(reused.ok);
                QCOMPARE(reused.value.sources(), sources);
                QCOMPARE(reused.text, QStringLiteral("0"));
            }
        }
        QCOMPARE(answer.sourceText(), QStringLiteral("含 8 位回绕；含 16 位回绕；含 32 位回绕；含 64 位回绕"));
        QCOMPARE(ProgrammerEngine::evaluate(answer.text()).value.sources(), 0u);
        const auto wide = ProgrammerEngine::evaluate(QStringLiteral("256"), {16, false}).value;
        QCOMPARE(ProgrammerEngine::evaluate(QStringLiteral("ans"), {8, false}, wide).error, CalculationError::Overflow);
        QVERIFY(ProgrammerEngine::evaluate(QStringLiteral("7"), {8, false}, wide).ok);
        const auto unsignedByte = ProgrammerEngine::evaluate(QStringLiteral("255"), {8, false}).value;
        QCOMPARE(ProgrammerEngine::evaluate(QStringLiteral("ans"), {8, true}, unsignedByte).error, CalculationError::Overflow);
        QCOMPARE(ProgrammerEngine::evaluate(QStringLiteral("ans"), {16, true}, unsignedByte).text, QStringLiteral("255"));
        const auto negative = ProgrammerEngine::evaluate(QStringLiteral("-1"), {8, true}).value;
        QCOMPARE(ProgrammerEngine::evaluate(QStringLiteral("ans"), {16, true}, negative).text, QStringLiteral("-1"));
        QCOMPARE(ProgrammerEngine::evaluate(QStringLiteral("ans"), {16, false}, negative).error, CalculationError::Overflow);
        const ProgrammerValue before = answer;
        QCOMPARE(negative.converted({16, false}, answer), ProgrammerError::Overflow);
        QCOMPARE(answer, before);
        for (int width : {-1, 0, 7, 9, 63, 65, 128, std::numeric_limits<int>::max()})
        {
            QCOMPARE(ProgrammerEngine::evaluate(QStringLiteral("1"), {width, true}).error, CalculationError::Domain);
            QCOMPARE(ProgrammerValue::fromBits(0, {width, true}, answer), ProgrammerError::InvalidConfig);
            QCOMPARE(answer, before);
        }
        QCOMPARE(ProgrammerValue::fromBits(256, {8, false}, answer), ProgrammerError::Overflow);
        QCOMPARE(answer, before);
        ProgrammerValue zero, one;
        QCOMPARE(ProgrammerValue::fromBits(0, {64, false}, zero), ProgrammerError::None);
        QCOMPARE(ProgrammerValue::fromBits(1, {64, false}, one), ProgrammerError::None);
        for (auto op : {IntegerBinary::Divide, IntegerBinary::Remainder})
        {
            QCOMPARE(ProgrammerValue::operate(op, answer, zero, answer), ProgrammerError::DivisionByZero);
            QCOMPARE(answer, before);
        }
        QCOMPARE(ProgrammerValue::operate(IntegerBinary::Add, one, answer, answer), ProgrammerError::None);
        QCOMPARE(answer.text(), QStringLiteral("1"));
        QCOMPARE(answer.sources(), 15u);
        QCOMPARE(answer.converted({8, true}, answer), ProgrammerError::None);
        QCOMPARE(answer.text(), QStringLiteral("1"));
        QCOMPARE(answer.sources(), 15u);
        const auto signedBefore = answer;
        QCOMPARE(ProgrammerValue::operate(IntegerBinary::Add, answer, one, answer), ProgrammerError::InvalidConfig);
        QCOMPARE(answer, signedBefore);
        const auto invalidShift = ProgrammerEngine::evaluate(QStringLiteral("8"), {8, true}).value;
        QCOMPARE(ProgrammerValue::operate(IntegerBinary::LeftShift, answer, invalidShift, answer), ProgrammerError::ShiftRange);
        QCOMPARE(answer, signedBefore);
    }
    void programmerExhaustiveByteArithmetic()
    {
        const IntegerBinary operations[] = {IntegerBinary::Add, IntegerBinary::Subtract, IntegerBinary::Multiply,
            IntegerBinary::Divide, IntegerBinary::Remainder, IntegerBinary::And, IntegerBinary::Xor, IntegerBinary::Or};
        for (bool signedMode : {false, true})
        {
            const ProgrammerConfig config{8, signedMode};
            for (int a = 0; a < 256; ++a)
            {
                const int x = signedMode && a >= 128 ? a - 256 : a;
                ProgrammerValue operand;
                QCOMPARE(ProgrammerValue::fromBits(quint64(a), config, operand), ProgrammerError::None);
                for (const auto op : {IntegerUnary::Plus, IntegerUnary::Negate, IntegerUnary::Complement})
                {
                    ProgrammerValue result = operand;
                    QCOMPARE(ProgrammerValue::operate(op, result, result), ProgrammerError::None);
                    const int expected = op == IntegerUnary::Negate ? -x : op == IntegerUnary::Complement ? ~a : a;
                    const bool wrapped = op == IntegerUnary::Negate
                        && (expected < (signedMode ? -128 : 0) || expected > (signedMode ? 127 : 255));
                    QCOMPARE(result.bits(), quint64(quint32(expected) & 255));
                    QCOMPARE(result.sources(), wrapped ? uint(ProgrammerValue::Wrap8) : 0u);
                }
                for (int shift = 0; shift < 8; ++shift)
                {
                    ProgrammerValue count;
                    QCOMPARE(ProgrammerValue::fromBits(quint64(shift), config, count), ProgrammerError::None);
                    for (auto op : {IntegerBinary::LeftShift, IntegerBinary::RightShift, IntegerBinary::LogicalRightShift})
                    {
                        ProgrammerValue result = count;
                        QCOMPARE(ProgrammerValue::operate(op, operand, result, result), ProgrammerError::None);
                        const int scale = 1 << shift;
                        const int expected = op == IntegerBinary::LeftShift ? x * scale
                            : op == IntegerBinary::LogicalRightShift ? a / scale
                            : x / scale - (x < 0 && x % scale != 0 ? 1 : 0);
                        const bool wrapped = op == IntegerBinary::LeftShift
                            && (expected < (signedMode ? -128 : 0) || expected > (signedMode ? 127 : 255));
                        QCOMPARE(result.bits(), quint64(quint32(expected) & 255));
                        QCOMPARE(result.sources(), wrapped ? uint(ProgrammerValue::Wrap8) : 0u);
                    }
                }
                for (int b = 0; b < 256; ++b)
                {
                    const int y = signedMode && b >= 128 ? b - 256 : b;
                    ProgrammerValue left, right;
                    QCOMPARE(ProgrammerValue::fromBits(quint64(a), config, left), ProgrammerError::None);
                    QCOMPARE(ProgrammerValue::fromBits(quint64(b), config, right), ProgrammerError::None);
                    for (const auto op : operations)
                    {
                        ProgrammerValue result = left;
                        const auto status = ProgrammerValue::operate(op, result, right, result);
                        if ((op == IntegerBinary::Divide || op == IntegerBinary::Remainder) && y == 0)
                        {
                            QCOMPARE(status, ProgrammerError::DivisionByZero);
                            QCOMPARE(result, left);
                            continue;
                        }
                        QCOMPARE(status, ProgrammerError::None);
                        int expected = 0;
                        bool arithmetic = true;
                        switch (op)
                        {
                        case IntegerBinary::Add: expected = x + y; break;
                        case IntegerBinary::Subtract: expected = x - y; break;
                        case IntegerBinary::Multiply: expected = x * y; break;
                        case IntegerBinary::Divide: expected = x / y; break;
                        case IntegerBinary::Remainder: expected = x % y; arithmetic = false; break;
                        case IntegerBinary::And: expected = a & b; arithmetic = false; break;
                        case IntegerBinary::Xor: expected = a ^ b; arithmetic = false; break;
                        case IntegerBinary::Or: expected = a | b; arithmetic = false; break;
                        default: QFAIL("Unexpected operation");
                        }
                        const bool wrapped = arithmetic && (expected < (signedMode ? -128 : 0) || expected > (signedMode ? 127 : 255));
                        QCOMPARE(result.bits(), quint64(quint32(expected) & 255));
                        QCOMPARE(result.sources(), wrapped ? uint(ProgrammerValue::Wrap8) : 0u);
                    }
                }
            }
        }
    }
    void canonicalNumericText_data()
    {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("expected");
        QFile file(QFINDTESTDATA("data/numeric_text_vectors.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto rows = QJsonDocument::fromJson(file.readAll()).array();
        QVERIFY(rows.size() >= 600);
        for (const auto &entry : rows)
        {
            const auto row = entry.toObject();
            QTest::newRow(qPrintable(row.value("name").toString())) << row.value("kind").toString()
                << row.value("input").toString() << row.value("text").toString();
        }
    }
    void canonicalNumericText()
    {
        QFETCH(QString, kind);
        QFETCH(QString, input);
        QFETCH(QString, expected);
        RestoreLocale locale;
        QLocale::setDefault(QLocale(QLocale::German));
        NumericValue value;
        if (kind == QStringLiteral("decimal")) QVERIFY(NumericValue::parse(input, value).ok());
        else QVERIFY(NumericValue::restoreBinary(input, NumericValue::Approximate, value));
        QCOMPARE(value.text(), expected);
        QVERIFY(value.text().size() <= 58);
        const auto parsed = ExpressionEngine::evaluate(value.text());
        QVERIFY(parsed.ok);
        QVERIFY(!parsed.value.isBinary());
        QCOMPARE(parsed.value.sources(), 0u);
        if (value.isBinary()) QCOMPARE(bits(parsed.value), bits(value));
        else QCOMPARE(parsed.value, value);
        NumericValue restored;
        QVERIFY(value.isBinary() ? NumericValue::restoreBinary(value.binaryHex(), value.sources(), restored)
                                 : NumericValue::restoreDecimal(value.text(), value.sources(), restored));
        QCOMPARE(restored, value);
        QCOMPARE(restored.text(), expected);
    }
    void textFormattingIgnoresFloatingRoundingMode()
    {
        const int previous = std::fegetround();
        const double halves[] = {std::ldexp(1., -25), std::ldexp(3., -25), -std::ldexp(1., -25), -std::ldexp(3., -25)};
        const QStringList expected{"2.9802322387695312e-8", "8.9406967163085938e-8", "-2.9802322387695312e-8", "-8.9406967163085938e-8"};
        struct Restore { int mode; ~Restore() { std::fesetround(mode); } } restore{previous};
        for (int mode : {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO})
        {
            QVERIFY(std::fesetround(mode) == 0);
            for (int i = 0; i < 4; ++i) QCOMPARE(binaryNumber(halves[i]).text(), expected.at(i));
            QCOMPARE(std::fegetround(), mode);
        }
    }
    void typedProductPipeline_data()
    {
        QTest::addColumn<QString>("formula");
        QTest::addColumn<QString>("definition");
        QTest::addColumn<QString>("parameters");
        QTest::addColumn<uint>("sources");
        QTest::addColumn<bool>("binary");
        const uint R = NumericValue::Rounded, A = NumericValue::Approximate, C = NumericValue::ConversionLoss;
        QTest::newRow("exact") << QStringLiteral("0.1+0.2") << QStringLiteral("A=x+y") << QStringLiteral("x=0.1\ny=0.2") << 0u << false;
        QTest::newRow("rounded") << QStringLiteral("1/3") << QStringLiteral("A=x/y") << QStringLiteral("x=1\ny=3") << R << false;
        QTest::newRow("rounded-zero") << QStringLiteral("floor(1/3)") << QStringLiteral("A=floor(x/y)") << QStringLiteral("x=1\ny=3") << R << false;
        QTest::newRow("approx-zero") << QStringLiteral("sin(0)") << QStringLiteral("A=sin(x)") << QStringLiteral("x=0") << A << true;
        QTest::newRow("conversion-loss") << QStringLiteral("sin(0.1)") << QStringLiteral("A=sin(x)") << QStringLiteral("x=0.1") << uint(A | C) << true;
        QTest::newRow("all-sources") << QStringLiteral("sin(1/3)") << QStringLiteral("A=sin(x/y)") << QStringLiteral("x=1\ny=3") << uint(R | A | C) << true;
        QTest::newRow("negative-zero") << QStringLiteral("0/(-8)") << QStringLiteral("A=x/y") << QStringLiteral("x=0\ny=-8") << 0u << false;
        QTest::newRow("approx-negative-zero") << QStringLiteral("sin(-0)") << QStringLiteral("A=sin(x)") << QStringLiteral("x=-0") << A << true;
        QTest::newRow("maximum-exponent") << QStringLiteral("1e999") << QStringLiteral("A=x") << QStringLiteral("x=1e999") << 0u << false;
        QTest::newRow("minimum-exponent") << QStringLiteral("1e-999") << QStringLiteral("A=x") << QStringLiteral("x=1e-999") << 0u << false;
        QTest::newRow("fifty-digits") << QString(50, '9') << QStringLiteral("A=x") << QStringLiteral("x=") + QString(50, '9') << 0u << false;
    }
    void typedProductPipeline()
    {
        QFETCH(QString, formula);
        QFETCH(QString, definition);
        QFETCH(QString, parameters);
        QFETCH(uint, sources);
        QFETCH(bool, binary);
        CalculationSession session;
        const auto normal = session.history.calculate(formula);
        QString error;
        const auto custom = session.history.calculateCustom(definition, parameters, error);
        QVERIFY2(error.isEmpty() && normal.result.ok && custom.result.ok, qPrintable(error + normal.result.text));
        QCOMPARE(normal.result.value, custom.result.value);
        QCOMPARE(custom.result.value.sources(), sources);
        QCOMPARE(custom.result.value.isBinary(), binary);
        QCOMPARE(custom.answerBefore, normal.result.value);
        QCOMPARE(custom.result.text, custom.valueText());
        const auto answer = session.history.answer();
        const auto failure = session.history.calculate(QStringLiteral("1/0"));
        QVERIFY(!failure.result.ok);
        QCOMPARE(session.history.answer(), answer);
        QCOMPARE(failure.answerBefore, answer);
        const auto reuse = session.history.calculate(QStringLiteral("ans"));
        QCOMPARE(reuse.result.value, answer);
        const auto plain = ExpressionEngine::evaluate(custom.insertionText());
        QVERIFY(plain.ok);
        QVERIFY(!plain.value.isBinary());
        QCOMPARE(plain.value.sources(), 0u);
        if (binary) QCOMPARE(bits(plain.value), bits(answer));
        else QCOMPARE(plain.value.text(), answer.text());
        for (auto format : {CalculationExport::Format::Text, CalculationExport::Format::Markdown})
        {
            const QString output = QString::fromUtf8(CalculationExport::serialize(session.history.records(), format));
            QVERIFY(output.contains(custom.calculationText()));
            if (sources) QVERIFY(output.contains(answer.sourceText()));
            QVERIFY(!output.contains(QLatin1Char('\r')));
        }
        session.customInput = {parameters, parameters.size(), 0, definition};
        const auto bytes = SessionFormat::encode(session);
        const auto json = QJsonDocument::fromJson(bytes).object();
        QCOMPARE(json.value("version").toInt(), 4);
        QVERIFY(json.value("answer").isObject());
        QVERIFY(!json.value("records").toArray().first().toObject().contains("text"));
        CalculationSession restored;
        QVERIFY2(SessionFormat::decode(bytes, restored).isEmpty(), qPrintable(formula));
        QCOMPARE(restored.history.answer(), answer);
        QCOMPARE(restored.customInput.text, parameters);
        QCOMPARE(SessionFormat::encode(restored), bytes);
        for (int i = 0; i < session.history.count(); ++i)
        {
            const auto &a = session.history.records().at(i), &b = restored.history.records().at(i);
            QCOMPARE(a.result.value, b.result.value);
            QCOMPARE(a.answerBefore, b.answerBefore);
            QCOMPARE(a.result.text, b.result.text);
        }
        QCOMPARE(restored.history.calculate(QStringLiteral("ans")).result.value, answer);
        session.history.clear();
        QCOMPARE(session.history.answer(), NumericValue());
        QCOMPARE(restored.history.answer(), answer);
    }
    void typedNumericObjectsRejectCorruption_data()
    {
        QTest::addColumn<QJsonObject>("value");
        const auto decimal = [](const QString &text, const QJsonArray &sources = {}) {
            return QJsonObject{{"kind", "decimal"}, {"text", text}, {"sources", sources}};
        };
        const auto binary = [](const QString &bits, const QJsonArray &sources = QJsonArray{"A"}) {
            return QJsonObject{{"kind", "binary64"}, {"bits", bits}, {"sources", sources}};
        };
        QTest::newRow("decimal-approx") << decimal("1", {"A"});
        QTest::newRow("conversion-without-approx") << decimal("1", {"C"});
        QTest::newRow("unknown-source") << decimal("1", {"X"});
        QTest::newRow("duplicate-source") << decimal("1", {"R", "R"});
        QTest::newRow("nonstring-source") << decimal("1", {1});
        QTest::newRow("unsorted-source") << binary("0000000000000000", {"A", "R"});
        QTest::newRow("binary-missing-A") << binary("0000000000000000", {});
        QTest::newRow("binary-only-C") << binary("0000000000000000", {"C"});
        QTest::newRow("infinity") << binary("7ff0000000000000");
        QTest::newRow("negative-infinity") << binary("fff0000000000000");
        QTest::newRow("nan") << binary("7ff8000000000000");
        QTest::newRow("uppercase-bits") << binary("3FF0000000000000");
        QTest::newRow("short-bits") << binary("0");
        QTest::newRow("nonhex-bits") << binary("z000000000000000");
        QTest::newRow("trailing-zeros") << decimal("1.00");
        QTest::newRow("positive-prefix") << decimal("+1");
        QTest::newRow("padded-exponent") << decimal("1e+099");
        QTest::newRow("wrong-notation") << decimal("1e-6");
        QTest::newRow("decimal-overflow") << decimal("1e+1000");
        QTest::newRow("decimal-underflow") << decimal("1e-1000");
        QTest::newRow("too-many-digits") << decimal(QString(51, '1'));
        QTest::newRow("missing-sources") << QJsonObject{{"kind", "decimal"}, {"text", "0"}};
        QTest::newRow("unknown-kind") << QJsonObject{{"kind", "integer"}, {"text", "0"}, {"sources", QJsonArray()}};
        QTest::newRow("numeric-payload") << QJsonObject{{"kind", "decimal"}, {"text", 1}, {"sources", QJsonArray()}};
        QTest::newRow("unexpected-key") << QJsonObject{{"kind", "decimal"}, {"text", "0"}, {"sources", QJsonArray()}, {"bits", "0000000000000000"}};
    }
    void typedNumericObjectsRejectCorruption()
    {
        QFETCH(QJsonObject, value);
        CalculationSession original;
        original.history.calculate(QStringLiteral("sin(1/3)"));
        const auto root = QJsonDocument::fromJson(SessionFormat::encode(original)).object();
        for (const auto &target : {QStringLiteral("answer"), QStringLiteral("value"), QStringLiteral("answerBefore")})
        {
            auto changed = root;
            if (target == QStringLiteral("answer")) changed.insert(target, value);
            else
            {
                auto records = changed.value("records").toArray();
                auto record = records.first().toObject();
                record.insert(target, value);
                records[0] = record;
                changed.insert("records", records);
            }
            CalculationSession destination;
            destination.history.calculate(QStringLiteral("42"));
            const auto before = SessionFormat::encode(destination);
            QVERIFY(!SessionFormat::decode(QJsonDocument(changed).toJson(), destination).isEmpty());
            QCOMPARE(SessionFormat::encode(destination), before);
        }
    }
    void typedSessionChainIncludesSourcesAndZeroSigns()
    {
        for (const auto &formula : {QStringLiteral("floor(1/3)"), QStringLiteral("sin(0)"), QStringLiteral("sin(-0)")})
        {
            CalculationSession session;
            session.history.calculate(formula);
            session.history.calculate(QStringLiteral("1/0"));
            const auto original = QJsonDocument::fromJson(SessionFormat::encode(session)).object();
            for (bool top : {false, true})
            {
                auto root = original;
                if (top) root.insert("answer", QJsonObject{{"kind", "decimal"}, {"text", "0"}, {"sources", QJsonArray()}});
                else
                {
                    auto records = root.value("records").toArray();
                    auto failure = records.at(1).toObject();
                    failure.insert("answerBefore", QJsonObject{{"kind", "decimal"}, {"text", "0"}, {"sources", QJsonArray()}});
                    records[1] = failure;
                    root.insert("records", records);
                }
                CalculationSession result;
                QVERIFY(!SessionFormat::decode(QJsonDocument(root).toJson(), result).isEmpty());
                QCOMPARE(result.history.count(), 0);
            }
        }
        auto value = decimalNumber(QStringLiteral("42"));
        QVERIFY(!NumericValue::restoreBinary(QStringLiteral("7ff0000000000000"), NumericValue::Approximate, value));
        QCOMPARE(value, decimalNumber(QStringLiteral("42")));
        QVERIFY(!NumericValue::restoreDecimal(QStringLiteral("1.0"), 0, value));
        QCOMPARE(value, decimalNumber(QStringLiteral("42")));
    }

    void numericReferences_data()
    {
        QTest::addColumn<QByteArray>("data");
        QFile file(QFINDTESTDATA("data/numeric_vectors.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(file.readAll(), &error);
        QCOMPARE(error.error, QJsonParseError::NoError);
        QVERIFY(document.isArray());
        QVERIFY(document.array().size() > 800);
        for (const auto &entry : document.array())
            QTest::newRow(qPrintable(entry.toObject().value(QStringLiteral("name")).toString()))
                << QJsonDocument(entry.toObject()).toJson(QJsonDocument::Compact);
    }
    void numericReferences()
    {
        QFETCH(QByteArray, data);
        const auto row = QJsonDocument::fromJson(data).object();
        const QString operation = row.value(QStringLiteral("operation")).toString();
        const QString left = row.value(QStringLiteral("left")).toString();
        const QString right = row.value(QStringLiteral("right")).toString();
        const QString error = row.value(QStringLiteral("error")).toString();
        RestoreLocale locale;
        QLocale::setDefault(QLocale(QLocale::German));
        DecimalValue a, b, sentinel;
        QCOMPARE(DecimalValue::parse(left, a), DecimalError::None);
        QCOMPARE(DecimalValue::parse(right, b), DecimalError::None);
        QCOMPARE(DecimalValue::parse(QStringLiteral("-42.5"), sentinel), DecimalError::None);
        const auto equal = [](const DecimalValue &x, const DecimalValue &y) {
            return x.coefficient() == y.coefficient() && x.exponent() == y.exponent() && x.isNegative() == y.isNegative();
        };
        if (operation == QStringLiteral("convert"))
        {
            const NumericError expectedError = error == QStringLiteral("conversion-overflow") ? NumericError::ConversionOverflow
                : error == QStringLiteral("conversion-underflow") ? NumericError::ConversionUnderflow : NumericError::None;
            for (bool initial : {false, true})
            {
                double result = -42.5;
                bool changed = initial;
                const auto status = NumericValue(a).toBinary(result, changed);
                QCOMPARE(status.error, expectedError);
                if (!status.ok()) { QCOMPARE(result, -42.5); QCOMPARE(changed, initial); }
                else
                {
                    bool ok = false;
                    const quint64 expected = row.value(QStringLiteral("bits")).toString().toULongLong(&ok, 16);
                    QVERIFY(ok);
                    QCOMPARE(bits(result), expected);
                    QCOMPARE(changed, row.value(QStringLiteral("changed")).toBool());
                }
            }
            return;
        }
        if (operation == QStringLiteral("compare"))
        {
            const int expected = row.value(QStringLiteral("comparison")).toInt();
            QCOMPARE(DecimalValue::compare(a, b), expected);
            QCOMPARE(DecimalValue::compare(b, a), -expected);
            return;
        }
        const QMap<QString, DecimalError> errors = {{QStringLiteral("none"), DecimalError::None},
            {QStringLiteral("overflow"), DecimalError::Overflow}, {QStringLiteral("underflow"), DecimalError::Underflow},
            {QStringLiteral("precision"), DecimalError::PrecisionLimit}, {QStringLiteral("domain"), DecimalError::Domain},
            {QStringLiteral("division-by-zero"), DecimalError::DivisionByZero}, {QStringLiteral("resource"), DecimalError::ResourceLimit}};
        QVERIFY(errors.contains(error));
        // 分别验证独立输出、左别名、右别名，以及布尔输出的两种初始值。
        for (int alias = 0; alias < 3; ++alias)
            for (bool initial : {false, true})
            {
                DecimalValue x = a, y = b, separate = sentinel;
                DecimalValue &output = alias == 0 ? separate : alias == 1 ? x : y;
                const DecimalValue before = output;
                bool flag = initial;
                DecimalError actual;
                if (operation == QStringLiteral("remainder")) actual = DecimalValue::remainder(x, y, output);
                else if (operation == QStringLiteral("power")) actual = DecimalValue::integerPower(x, y, output, flag);
                else if (operation == QStringLiteral("sqrt")) actual = DecimalValue::squareRootExact(x, output, flag);
                else actual = DecimalValue::integral(x, operation == QStringLiteral("floor") ? DecimalValue::IntegralRounding::Floor
                    : operation == QStringLiteral("ceil") ? DecimalValue::IntegralRounding::Ceiling : DecimalValue::IntegralRounding::HalfAwayFromZero, output);
                QCOMPARE(actual, errors.value(error));
                if (actual != DecimalError::None) { QVERIFY(equal(output, before)); QCOMPARE(flag, initial); continue; }
                if (operation == QStringLiteral("sqrt"))
                {
                    QCOMPARE(flag, row.value(QStringLiteral("exact")).toBool());
                    if (!flag) { QVERIFY(equal(output, before)); continue; }
                }
                if (operation == QStringLiteral("power")) QCOMPARE(flag, row.value(QStringLiteral("inexact")).toBool());
                QCOMPARE(output.coefficient(), row.value(QStringLiteral("coefficient")).toString().toLatin1());
                QCOMPARE(output.exponent(), row.value(QStringLiteral("exponent")).toInt());
                QCOMPARE(output.isNegative(), row.value(QStringLiteral("negative")).toBool());
            }
    }
    void numericExpressions_data()
    {
        QTest::addColumn<QString>("formula");
        QTest::addColumn<QString>("expected");
        QTest::addColumn<bool>("binary");
        QTest::addColumn<uint>("sources");
        const auto row = [](const char *formula, const QString &value, bool binary = false, unsigned sources = 0) {
            QTest::newRow(formula) << QString::fromUtf8(formula) << value << binary << sources;
        };
        const unsigned R = NumericValue::Rounded, A = NumericValue::Approximate, C = NumericValue::ConversionLoss;
        row("1+2*3", "7"); row("(1+2)*3", "9"); row("8/4/2", "1");
        row("--2", "2"); row("1+-2", "-1"); row(".5+1.", "1.5");
        row("1e3 + 2.5e-2", "1000.025"); row("1E+2", "100");
        row("2 × 3 ÷ 2 − 1", "2"); row("\n 1 +\t2 ", "3");
        row("ans * 2", "84"); row("SQRT(16)", "4");
        row("0.1+0.2", "0.3"); row("(0.1+0.2)-0.3", "0"); row("0.1*0.2", "0.02");
        row("19.9*3", "59.7"); row("0.3%0.1", "0"); row("-5.5%2", "-1.5"); row("5.5%-2", "1.5");
        row("1e999%3", "1"); row("abs(-0.3)", "0.3"); row("floor(-1.2)", "-2"); row("ceil(-1.2)", "-1");
        row("round(2.5)", "3"); row("round(-2.5)", "-3"); row("round(1.005*100)/100", "1.01");
        row("min(9007199254740993,9007199254740992)", "9007199254740992");
        row("max(9007199254740993,9007199254740992)", "9007199254740993");
        row("0.1^2", "0.01"); row("2^-3", "0.125"); row("pow(2,-3)", "0.125");
        row("3^-1", QStringLiteral("0.") + QString(50, '3'), false, R);
        row("2^3^2", "512"); row("-2^2", "-4"); row("(-2)^2", "4"); row("0^0", "1");
        row("pow(0,0)", "1"); row("1^10000", "1"); row("(-1)^9999", "-1");
        row("1e999^1", "1e999"); row("1e-999^1", "1e-999"); row("1e999^0", "1");
        row("sqrt(0.09)", "0.3"); row("sqrt(1e400)", "1e200"); row("sqrt(1e-998)", "1e-499");
        row("sqrt(0.04)", "0.2"); row("MAX(sqrt(9),pow(2,3))", "8");
        row("sqrt(2)", "1.4142135623730951", true, A); row("4^0.5", "2", true, A);
        row("sin(0)", "0", true, A); row("cos(0)", "1", true, A); row("tan(0)", "0", true, A);
        row("ln(1)", "0", true, A); row("log(1000)", "3", true, A); row("exp(0)", "1", true, A);
        row("pi", "3.141592653589793", true, A); row("e", "2.718281828459045", true, A);
        row("sin(pi)", "1.2246467991473532e-16", true, A); row("sin(pi/2)", "1", true, A);
        row("cos(pi)", "-1", true, A); row("tan(1)", "1.5574077246549023", true, A);
        row("ln(e)", "1", true, A); row("exp(1)", "2.718281828459045", true, A);
        row("abs(-pi)", "3.141592653589793", true, A); row("floor(pi)", "3", true, A);
        row("ceil(pi)", "4", true, A); row("round(pi)", "3", true, A);
        row("sqrt(0.02)", "0.1414213562373095", true, A | C);
        row("0.5+sin(0)", "0.5", true, A); row("0.1+sin(0)", "0.1", true, A | C);
        row("9007199254740993+sin(0)", "9007199254740992", true, A | C);
        row("(-cos(0))^9007199254740993", "-1", true, A | C);
        row("pow(-cos(0),-9007199254740993)", "-1", true, A | C);
        row("(-cos(0))^9007199254740994", "1", true, A);
        row("(-cos(0))^1e20", "1", true, A);
        row("ln(1.00000000000000000001)*1e20", "1", true, A | C);
        row("floor(1/3)", "0", false, R); row("sqrt(floor(1/3))", "0", false, R);
        row("max(1,1/3)", "1", false, R); row("min(1,pi)", "1", true, A);
        row("max(4,pi)", "4", true, A); row("pi-pi", "0", true, A); row("sin(0)*0", "0", true, A);
        row("sin(1/3)", "0.3271946967961522", true, R | A | C);
        row("(1/3)-(1/3)", "0", false, R); row("(1/3)*3", QStringLiteral("0.") + QString(50, '9'), false, R);
        row("(0.1+0.2)-0.3+sin(0)", "0", true, A);
        row("(1e-300+sin(0))*1e-20", "1e-320", true, A | C);
        row("pow(-8,cos(0))", "-8", true, A); row("(5.5+sin(0))%2", "1.5", true, A);
        row("min(0.1,sin(0))", "0", true, A | C); row("(1/3)^0", "1", false, R);
    }
    void numericExpressions()
    {
        QFETCH(QString, formula);
        QFETCH(QString, expected);
        QFETCH(bool, binary);
        QFETCH(uint, sources);
        const auto result = ExpressionEngine::evaluate(formula, decimalNumber(QStringLiteral("42")));
        QVERIFY2(result.ok, qPrintable(result.text));
        QCOMPARE(result.text, result.value.text());
        QCOMPARE(result.value.isBinary(), binary);
        QCOMPARE(result.value.sources(), sources);
        if (binary)
        {
            const double value = expected.toDouble();
            if (value == 0 || std::abs(value) < 1e-300) QCOMPARE(asDouble(result.value), value);
            else QVERIFY(std::abs(asDouble(result.value) - value) <= std::abs(value) * 2e-14);
        }
        else QCOMPARE(result.value.text(), decimalNumber(expected).text());
    }
    void numericErrors_data()
    {
        QTest::addColumn<QString>("formula");
        QTest::addColumn<int>("error");
        QTest::addColumn<int>("position");
        QTest::addColumn<int>("length");
        const auto row = [](const char *input, CalculationError error, const char *target) {
            const QString formula = QString::fromLatin1(input), text = QString::fromLatin1(target);
            QTest::newRow(input) << formula << int(error) << formula.lastIndexOf(text) << text.size();
        };
        row("2^167", CalculationError::Limit, "^"); row("2^-200", CalculationError::Limit, "^");
        row("1^10001", CalculationError::Limit, "10001"); row("(-1)^10001", CalculationError::Limit, "10001");
        row("0^10001", CalculationError::Limit, "10001"); row("10^-1000", CalculationError::Overflow, "^");
        row("1%0", CalculationError::DivisionByZero, "0"); row("1/(-0)", CalculationError::DivisionByZero, "(-0)");
        row("0^-1", CalculationError::Domain, "-1"); row("(-8)^(1/3)", CalculationError::Domain, "(1/3)");
        row("pow(-8,1/3)", CalculationError::Domain, "1/3"); row("sqrt(-1)", CalculationError::Domain, "-1");
        row("ln(-1e400)", CalculationError::Domain, "-1e400"); row("log(0)", CalculationError::Domain, "0");
        row("ln(1e400)", CalculationError::Overflow, "1e400"); row("sin(1e-400)", CalculationError::Underflow, "1e-400");
        row("exp(-1000)", CalculationError::Underflow, "exp"); row("exp(1000)", CalculationError::Overflow, "exp");
        row("(1/6)*6", CalculationError::Limit, "*"); QTest::newRow("decimal-node-before-scientific") << QStringLiteral("(1e50+1)-1e50+sin(0)")
            << int(CalculationError::Limit) << 5 << 1;
        row("1e400+sin(0)", CalculationError::Overflow, "1e400");
        row("max(1,1e400+sin(0))", CalculationError::Overflow, "1e400");
        row("(1e-200+sin(0))*1e-200", CalculationError::Underflow, "*");
        row("(1e-200+sin(0))/1e200", CalculationError::Underflow, "/");
        row("pow(1e-200+sin(0),2)", CalculationError::Underflow, "pow");
        row("1e1000", CalculationError::Overflow, "1e1000"); row("1e-1000", CalculationError::Underflow, "1e-1000");
        row("1.0000000000000000000000000000000000000000000000001e-999%1e-999", CalculationError::Underflow, "%");
        row("min(1e999,pi)", CalculationError::Overflow, "1e999");
        row("min(pi,1e999)", CalculationError::Overflow, "1e999");
        row("sin(0)+1e400", CalculationError::Overflow, "1e400");
        row("pow(-2,1.00000000000000000001)", CalculationError::Domain, "1.00000000000000000001");
        row("pow(-2+sin(0),1.00000000000000000001)", CalculationError::Domain, "1.00000000000000000001");
        row("sqrt(-1e-400)", CalculationError::Domain, "-1e-400");
        row("pow(sin(0),-1)", CalculationError::Domain, "-1");
        row("1^(-10001)", CalculationError::Limit, "(-10001)");
    }
    void numericErrors()
    {
        QFETCH(QString, formula);
        QFETCH(int, error);
        QFETCH(int, position);
        QFETCH(int, length);
        const auto answer = ExpressionEngine::evaluate(QStringLiteral("sin(1/3)"));
        QVERIFY(answer.ok);
        const auto result = ExpressionEngine::evaluate(formula, answer.value);
        QVERIFY(!result.ok);
        QCOMPARE(int(result.error), error);
        QCOMPARE(result.errorPosition, position);
        QCOMPARE(result.errorLength, length);
        QCOMPARE(answer.value.sources(), unsigned(NumericValue::Rounded | NumericValue::Approximate | NumericValue::ConversionLoss));
        const auto reuse = ExpressionEngine::evaluate(QStringLiteral("ans"), answer.value);
        QVERIFY(reuse.ok);
        QCOMPARE(reuse.value, answer.value);
    }
    void numericFailuresPreserveOutputs()
    {
        const auto sentinel = ExpressionEngine::evaluate(QStringLiteral("sin(1/3)")).value;
        NumericValue zero, one;
        QVERIFY(NumericValue::parse(QStringLiteral("1"), one).ok());
        for (const auto &bad : {QStringLiteral("1e1000"), QStringLiteral("no"), QString(51, '1')})
        {
            NumericValue output = sentinel;
            QVERIFY(!NumericValue::parse(bad, output).ok());
            QCOMPARE(output, sentinel);
        }
        for (double bad : {std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()})
        {
            NumericValue output = sentinel;
            QVERIFY(!NumericValue::fromBinary(bad, output).ok());
            QCOMPARE(output, sentinel);
        }
        NumericValue output = sentinel;
        QVERIFY(!NumericValue::operate('/', output, zero, output).ok());
        QCOMPARE(output, sentinel);
        QVERIFY(!NumericValue::function(QStringLiteral("pow"), {one}, output).ok());
        QVERIFY(!NumericValue::constant(QStringLiteral("unknown"), output).ok());
        QCOMPARE(output, sentinel);
        QVERIFY(NumericValue::operate('-', output, output, output).ok());
        QVERIFY(output.isZero());
        QCOMPARE(output.sources(), sentinel.sources());
        QVERIFY(NumericValue::function(QStringLiteral("abs"), {output}, output).ok());
        QCOMPARE(output.sources(), sentinel.sources());
        // 所有输入／输出同对象，以及精确开方和取整的原位路径。
        DecimalValue same;
        QVERIFY(DecimalValue::parse(QStringLiteral("2"), same) == DecimalError::None);
        bool inexact = true;
        QCOMPARE(DecimalValue::integerPower(same, same, same, inexact), DecimalError::None);
        QCOMPARE(same.coefficient(), QByteArray("4"));
        QVERIFY(!inexact);
        QCOMPARE(DecimalValue::remainder(same, same, same), DecimalError::None);
        QVERIFY(same.isZero());
    }
    void numericSignedZeroAndAliases()
    {
        const auto evaluate = [](const QString &text) { return ExpressionEngine::evaluate(text); };
        for (const QString &text : {QStringLiteral("-4%2"), QStringLiteral("sqrt(-0)"), QStringLiteral("round(-0.1)"),
             QStringLiteral("min(-0,0)"), QStringLiteral("max(-0,0)")})
        {
            const auto result = evaluate(text);
            QVERIFY2(result.ok, qPrintable(text));
            QCOMPARE(result.value, decimalNumber(QStringLiteral("-0")));
        }
        for (const QString &text : {QStringLiteral("abs(-0)"), QStringLiteral("min(0,-0)"), QStringLiteral("max(0,-0)")})
        {
            const auto result = evaluate(text);
            QVERIFY2(result.ok, qPrintable(text));
            QCOMPARE(result.value, NumericValue());
        }
        for (const QString &text : {QStringLiteral("min(-0,sin(0))"), QStringLiteral("max(-0,sin(0))"), QStringLiteral("sin(-0)")})
        {
            const auto result = evaluate(text);
            QVERIFY2(result.ok, qPrintable(text));
            QCOMPARE(result.value, binaryNumber(-0.0));
        }
        struct Case { const char *left; char operation; const char *right; const char *expected; };
        for (const auto &entry : {Case{"0.1", '+', "0.2", "0.3"}, Case{"0.3", '%', "0.1", "0"},
             Case{"3", '^', "-1", "3^-1"}, Case{"1/3", '-', "1/3", "(1/3)-(1/3)"},
             Case{"1/3", '+', "pi", "1/3+pi"}, Case{"pi", '*', "0", "pi*0"}})
        {
            const auto a = evaluate(QString::fromLatin1(entry.left)).value;
            const auto b = evaluate(QString::fromLatin1(entry.right)).value;
            const auto expected = evaluate(QString::fromLatin1(entry.expected));
            QVERIFY(expected.ok);
            for (int alias = 0; alias < 3; ++alias)
            {
                NumericValue x = a, y = b, separate;
                NumericValue &output = alias == 0 ? separate : alias == 1 ? x : y;
                QVERIFY(NumericValue::operate(entry.operation, x, y, output).ok());
                QCOMPARE(output, expected.value);
            }
        }
        const auto limit = evaluate(QStringLiteral("1e999")).value;
        auto approximate = evaluate(QStringLiteral("pi")).value;
        const auto before = approximate;
        QCOMPARE(NumericValue::operate('+', approximate, limit, approximate).error, NumericError::ConversionOverflow);
        QCOMPARE(approximate, before);
        // 函数输出可以直接复用 QVector 中的参数，但两参数来源仍合并。
        QVector<NumericValue> parameters{evaluate(QStringLiteral("1")).value, evaluate(QStringLiteral("1/3")).value};
        QVERIFY(NumericValue::function(QStringLiteral("max"), parameters, parameters[0]).ok());
        QCOMPARE(parameters[0].sources(), unsigned(NumericValue::Rounded));
        QCOMPARE(parameters[0].text(), QStringLiteral("1"));
    }
    void numericFloatingEnvironment()
    {
        std::fenv_t environment;
        QCOMPARE(std::fegetenv(&environment), 0);
        const int oldErrno = errno;
        std::feclearexcept(FE_ALL_EXCEPT);
        std::feraiseexcept(FE_DIVBYZERO);
        errno = EDOM;
        const auto result = ExpressionEngine::evaluate(QStringLiteral("exp(-1000)"));
        const int flags = std::fetestexcept(FE_ALL_EXCEPT);
        const int errorNumber = errno;
        std::fesetenv(&environment);
        errno = oldErrno;
        QVERIFY(!result.ok);
        QCOMPARE(result.error, CalculationError::Underflow);
        QCOMPARE(flags, int(FE_DIVBYZERO));
        QCOMPARE(errorNumber, EDOM);
    }
    void decimalParsing_data()
    {
        QTest::addColumn<QString>("input");
        QTest::addColumn<QByteArray>("coefficient");
        QTest::addColumn<int>("exponent");
        QTest::addColumn<bool>("negative");
        QTest::newRow("default-zero") << QStringLiteral("0") << QByteArray("0") << 0 << false;
        QTest::newRow("signed-zero") << QStringLiteral("-0.000") << QByteArray("0") << 0 << true;
        QTest::newRow("padding") << QStringLiteral("+00012.3400") << QByteArray("1234") << -2 << false;
        QTest::newRow("leading-fraction") << QStringLiteral("-.000123") << QByteArray("123") << -6 << true;
        QTest::newRow("integer-zeros") << QStringLiteral("1000.") << QByteArray("1") << 3 << false;
        QTest::newRow("internal-zeros") << QStringLiteral("100.001000") << QByteArray("100001") << -3 << false;
        QTest::newRow("upper-inclusive") << QStringLiteral("1e999") << QByteArray("1") << 999 << false;
        QTest::newRow("lower-inclusive") << QStringLiteral("-1E-999") << QByteArray("1") << -999 << true;
        QTest::newRow("normalized-exponent") << QStringLiteral("0.1e1000") << QByteArray("1") << 999 << false;
        QTest::newRow("normalized-exponent-negative") << QStringLiteral("10e-1000") << QByteArray("1") << -999 << false;
        QTest::newRow("maximum-value") << QString(50, QLatin1Char('9')) + QStringLiteral("e950") << QByteArray(50, '9') << 950 << false;
        QTest::newRow("minimum-quantum") << QStringLiteral("1.") + QString(48, QLatin1Char('0')) + QStringLiteral("1e-999")
            << QByteArray("1") + QByteArray(48, '0') + "1" << -1048 << false;
        QTest::newRow("long-leading-zeros") << QString(4095, QLatin1Char('0')) + QLatin1Char('1') << QByteArray("1") << 0 << false;
        QTest::newRow("long-fractional-padding") << QStringLiteral("1.") + QString(4094, QLatin1Char('0')) << QByteArray("1") << 0 << false;
        QTest::newRow("long-exponent-padding") << QStringLiteral("1e") + QString(4091, QLatin1Char('0')) + QStringLiteral("999") << QByteArray("1") << 999 << false;
        QTest::newRow("compensated-large-exponent") << QStringLiteral("0.") + QString(3900, QLatin1Char('0')) + QStringLiteral("1e4900") << QByteArray("1") << 999 << false;
        QTest::newRow("zero-large-exponent") << QStringLiteral("0e") + QString(4094, QLatin1Char('9')) << QByteArray("0") << 0 << false;
    }
    void decimalParsing()
    {
        QFETCH(QString, input);
        QFETCH(QByteArray, coefficient);
        QFETCH(int, exponent);
        QFETCH(bool, negative);
        RestoreLocale locale;
        QLocale::setDefault(QLocale(QLocale::German));
        DecimalValue value;
        QCOMPARE(DecimalValue::parse(input, value), DecimalError::None);
        QCOMPARE(value.coefficient(), coefficient);
        QCOMPARE(value.exponent(), exponent);
        QCOMPARE(value.isNegative(), negative);
    }
    void decimalInvalidLiterals_data()
    {
        QTest::addColumn<QString>("input");
        QTest::addColumn<int>("error");
        for (const QString &text : {QString(), QStringLiteral("+"), QStringLiteral("-"), QStringLiteral("."),
             QStringLiteral("1e"), QStringLiteral("1e+"), QStringLiteral("1e-"), QStringLiteral("e1"),
             QStringLiteral(" 1"), QStringLiteral("1 "), QStringLiteral("1,2"), QStringLiteral("１"),
             QStringLiteral("١"), QStringLiteral("NaN"), QStringLiteral("Infinity"), QStringLiteral("1..2"),
             QStringLiteral("1e2.0"), QStringLiteral("--1"), QStringLiteral("1_000"), QStringLiteral("1+2")})
            QTest::newRow(qPrintable(QStringLiteral("syntax-") + text)) << text << int(DecimalError::Syntax);
        QTest::newRow("too-many-digits") << QString(51, QLatin1Char('1')) << int(DecimalError::PrecisionLimit);
        QTest::newRow("too-many-fractional-digits") << QStringLiteral("0.") + QString(51, QLatin1Char('1')) << int(DecimalError::PrecisionLimit);
        QTest::newRow("internal-zero-precision") << QStringLiteral("1") + QString(49, QLatin1Char('0')) + QLatin1Char('1') << int(DecimalError::PrecisionLimit);
        QTest::newRow("overflow") << QStringLiteral("1e1000") << int(DecimalError::Overflow);
        QTest::newRow("underflow") << QStringLiteral("9.9e-1000") << int(DecimalError::Underflow);
        QTest::newRow("exponent-integer-overflow") << QStringLiteral("1e99999999999999999999999999999") << int(DecimalError::Overflow);
        QTest::newRow("exponent-integer-underflow") << QStringLiteral("1e-99999999999999999999999999999") << int(DecimalError::Underflow);
        QTest::newRow("giant-exponent-still-validates-syntax") << QStringLiteral("0e") + QString(4000, QLatin1Char('9')) + QLatin1Char('x') << int(DecimalError::Syntax);
        QTest::newRow("literal-resource-limit") << QString(4097, QLatin1Char('0')) << int(DecimalError::ResourceLimit);
        QTest::newRow("compensated-still-overflow") << QStringLiteral("0.") + QString(3900, QLatin1Char('0')) + QStringLiteral("1e4901") << int(DecimalError::Overflow);
        QTest::newRow("maximum-mantissa-overflow") << QStringLiteral("1") + QString(4095, QLatin1Char('0')) << int(DecimalError::Overflow);
    }
    void decimalInvalidLiterals()
    {
        QFETCH(QString, input);
        QFETCH(int, error);
        DecimalValue value;
        QCOMPARE(DecimalValue::parse(QStringLiteral("-42.5"), value), DecimalError::None);
        QCOMPARE(int(DecimalValue::parse(input, value)), error);
        QCOMPARE(value.coefficient(), QByteArray("425"));
        QCOMPARE(value.exponent(), -1);
        QVERIFY(value.isNegative());
    }
    void decimalArithmetic_data()
    {
        QTest::addColumn<QString>("left");
        QTest::addColumn<QString>("right");
        QTest::addColumn<char>("operation");
        QTest::addColumn<QString>("expected");
        QTest::addColumn<int>("error");
        const auto row = [](const char *name, const QString &a, char op, const QString &b, const QString &result,
                            DecimalError error = DecimalError::None) {
            QTest::newRow(name) << a << b << op << result << int(error);
        };
        row("decimal-sum", "0.1", '+', "0.2", "0.3");
        row("decimal-difference", "0.3", '-', "0.2", "0.1");
        row("decimal-product", "0.1", '*', "0.2", "0.02");
        row("price-product", "19.9", '*', "3", "59.7");
        row("negative-sum", "-0.1", '-', "0.2", "-0.3");
        row("different-signs", "-2.5", '+', "4.05", "1.55");
        row("reverse-magnitudes", "2.5", '+', "-4.05", "-1.55");
        row("negative-product", "-19.9", '*', "3", "-59.7");
        row("both-negative-product", "-19.9", '*', "-3", "59.7");
        row("carry-boundary", "1e49", '+', "1", "1" + QString(48, '0') + "1");
        row("precision-boundary", "1e50", '+', "1", {}, DecimalError::PrecisionLimit);
        row("normalized-carry", QString(50, '9'), '+', "1", "1e50");
        row("borrow-chain", "1e50", '-', "1", QString(50, '9'));
        row("cancellation", "1e999", '-', "1e999", "0");
        row("overflow-product", "1e999", '*', "10", {}, DecimalError::Overflow);
        row("overflow-sum", "9e999", '+', "1e999", {}, DecimalError::Overflow);
        row("underflow-product", "1e-999", '*', "0.1", {}, DecimalError::Underflow);
        row("underflow-difference", "1.00001e-999", '-', "1e-999", {}, DecimalError::Underflow);
        row("precision-product", QString(50, '9'), '*', QString(50, '9'), {}, DecimalError::PrecisionLimit);
        row("normalized-product", "5e49", '*', "2", "1e50");
        row("full-product-normalizes", "2361183241434822606848", '*', "42351647362715016953416125033982098102569580078125", "1e71");
        row("wide-exponent-product", "1e999", '*', "1e-999", "1");
        row("widest-alignment", "1e999", '+', "1." + QString(48, '0') + "1e-999", {}, DecimalError::PrecisionLimit);
        row("widest-subtraction", "1e999", '-', "1." + QString(48, '0') + "1e-999", {}, DecimalError::PrecisionLimit);
        row("zero-add-large", "0", '+', "1e999", "1e999");
        row("large-add-zero", "1e999", '+', "0", "1e999");
        row("zero-product", "0", '*', "1e999", "0");
        row("negative-zero-product", "-0", '*', "1e999", "-0");
        row("negative-zeros-sum", "-0", '+', "-0", "-0");
        row("mixed-zeros-sum", "-0", '+', "0", "0");
    }
    void decimalArithmetic()
    {
        QFETCH(QString, left);
        QFETCH(QString, right);
        QFETCH(char, operation);
        QFETCH(QString, expected);
        QFETCH(int, error);
        DecimalValue a, b, output, result;
        QCOMPARE(DecimalValue::parse(left, a), DecimalError::None);
        QCOMPARE(DecimalValue::parse(right, b), DecimalError::None);
        QCOMPARE(DecimalValue::parse(QStringLiteral("-42.5"), output), DecimalError::None);
        const auto apply = [operation](const DecimalValue &a, const DecimalValue &b, DecimalValue &value) {
            if (operation == '+') return DecimalValue::add(a, b, value);
            if (operation == '-') return DecimalValue::subtract(a, b, value);
            return DecimalValue::multiply(a, b, value);
        };
        QCOMPARE(int(apply(a, b, output)), error);
        QCOMPARE(DecimalValue::parse(error == int(DecimalError::None) ? expected : QStringLiteral("-42.5"), result), DecimalError::None);
        QCOMPARE(output.coefficient(), result.coefficient());
        QCOMPARE(output.exponent(), result.exponent());
        QCOMPARE(output.isNegative(), result.isNegative());
        // 输出别名不能改变输入的读取；失败保留原数值，成功与独立输出一致。
        const DecimalValue originalA = a, originalB = b;
        QCOMPARE(int(apply(a, b, a)), error);
        const DecimalValue expectedA = error ? originalA : result;
        QCOMPARE(a.coefficient(), expectedA.coefficient());
        QCOMPARE(a.exponent(), expectedA.exponent());
        QCOMPARE(a.isNegative(), expectedA.isNegative());
        QCOMPARE(int(apply(originalA, b, b)), error);
        const DecimalValue expectedB = error ? originalB : result;
        QCOMPARE(b.coefficient(), expectedB.coefficient());
        QCOMPARE(b.exponent(), expectedB.exponent());
        QCOMPARE(b.isNegative(), expectedB.isNegative());
    }
    void decimalDivision_data()
    {
        QTest::addColumn<QString>("left");
        QTest::addColumn<QString>("right");
        QTest::addColumn<QString>("expected");
        QTest::addColumn<bool>("inexact");
        QTest::addColumn<int>("error");
        const auto row = [](const char *name, const QString &a, const QString &b, const QString &expected,
                            bool inexact = false, DecimalError error = DecimalError::None) {
            QTest::newRow(name) << a << b << expected << inexact << int(error);
        };
        row("eighth-exact", QStringLiteral("1"), QStringLiteral("8"), QStringLiteral("0.125"));
        row("third-round-down", QStringLiteral("1"), QStringLiteral("3"), QStringLiteral("0.") + QString(50, '3'), true);
        row("two-thirds-round-up", QStringLiteral("2"), QStringLiteral("3"), QStringLiteral("0.") + QString(49, '6') + '7', true);
        row("sixth-round-up", QStringLiteral("1"), QStringLiteral("6"), QStringLiteral("0.1") + QString(48, '6') + '7', true);
        row("sticky-five-even", QStringLiteral("2"), QStringLiteral("7"),
            QStringLiteral("0.28571428571428571428571428571428571428571428571429"), true);
        row("carry-and-normalize", QStringLiteral("6"), QStringLiteral("23"),
            QStringLiteral("0.2608695652173913043478260869565217391304347826087"), true);
        row("exact-padding", QStringLiteral("12.3400"), QStringLiteral("0.010"), QStringLiteral("1234"));
        row("coefficient-shorter", QStringLiteral("1"), QStringLiteral("125"), QStringLiteral("0.008"));
        row("coefficient-longer", QStringLiteral("125"), QStringLiteral("2"), QStringLiteral("62.5"));
        row("normalized-equal-length", QStringLiteral("12"), QStringLiteral("24"), QStringLiteral("0.5"));
        row("negative-numerator", QStringLiteral("-1"), QStringLiteral("8"), QStringLiteral("-0.125"));
        row("negative-denominator", QStringLiteral("1"), QStringLiteral("-8"), QStringLiteral("-0.125"));
        row("both-negative", QStringLiteral("-1"), QStringLiteral("-8"), QStringLiteral("0.125"));
        row("signed-zero", QStringLiteral("0"), QStringLiteral("-8"), QStringLiteral("-0"));
        row("negative-zero", QStringLiteral("-0"), QStringLiteral("8"), QStringLiteral("-0"));
        row("negative-zero-negative-denominator", QStringLiteral("-0"), QStringLiteral("-8"), QStringLiteral("0"));
        row("zero-positive-denominator", QStringLiteral("0"), QStringLiteral("8"), QStringLiteral("0"));
        row("upper-inclusive", QStringLiteral("1e999"), QStringLiteral("1"), QStringLiteral("1e999"));
        row("lower-inclusive", QStringLiteral("1e-999"), QStringLiteral("1"), QStringLiteral("1e-999"));
        row("largest-exact", QString(50, '9') + QStringLiteral("e950"), QStringLiteral("1"), QString(50, '9') + QStringLiteral("e950"));
        row("smallest-quantum", QStringLiteral("1e-999"), QStringLiteral("3"), {}, false, DecimalError::Underflow);
        row("low-rounded-in-range", QStringLiteral("1e-998"), QStringLiteral("3"), QString(50, '3') + QStringLiteral("e-1048"), true);
        row("high-rounded-in-range", QStringLiteral("1e999"), QStringLiteral("3"), QString(50, '3') + QStringLiteral("e949"), true);
        row("far-exponents-overflow", QStringLiteral("1e999"), QStringLiteral("1e-999"), {}, false, DecimalError::Overflow);
        row("far-exponents-underflow", QStringLiteral("1e-999"), QStringLiteral("1e999"), {}, false, DecimalError::Underflow);
        row("divide-by-positive-zero", QStringLiteral("1"), QStringLiteral("0"), {}, false, DecimalError::DivisionByZero);
        row("divide-by-negative-zero", QStringLiteral("-1"), QStringLiteral("-0"), {}, false, DecimalError::DivisionByZero);
        row("zero-over-zero", QStringLiteral("0"), QStringLiteral("0"), {}, false, DecimalError::DivisionByZero);
        row("signed-zero-over-zero", QStringLiteral("-0"), QStringLiteral("-0"), {}, false, DecimalError::DivisionByZero);
        row("long-exact-50", QString(50, '1'), QStringLiteral("1"), QString(50, '1'));
        row("finite-over-50", QStringLiteral("1"), QStringLiteral("1267650600228229401496703205376"),
            QStringLiteral("7.8886090522101180541172856528278622967320643510902e-31"), true);
        // 50 位整数的 .5 半值：偶数不进位，奇数进位；同一规则用于负数。
        for (const QString &sign : {QString(), QStringLiteral("-")})
        {
            const QByteArray name = sign.isEmpty() ? "positive-" : "negative-";
            row((name + "tie-even").constData(), sign + QString(49, '9') + '3', QStringLiteral("2"),
                sign + '4' + QString(48, '9') + '6', true);
            row((name + "tie-odd").constData(), sign + QString(49, '9') + '5', QStringLiteral("2"),
                sign + '4' + QString(48, '9') + '8', true);
            row((name + "below-half").constData(), sign + QString(49, '9') + '3', QStringLiteral("4"),
                sign + "24" + QString(47, '9') + '8', true);
            row((name + "above-half").constData(), sign + QString(49, '9') + '5', QStringLiteral("4"),
                sign + "24" + QString(47, '9') + '9', true);
        }

        QFile file(QFINDTESTDATA("data/decimal_division_vectors.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QJsonParseError parseError;
        const auto document = QJsonDocument::fromJson(file.readAll(), &parseError);
        QCOMPARE(parseError.error, QJsonParseError::NoError);
        QVERIFY(document.isArray());
        const auto rows = document.array();
        QCOMPARE(rows.size(), 475);
        for (const auto &item : rows)
        {
            const auto entry = item.toObject();
            const auto errorName = entry.value(QStringLiteral("error")).toString();
            QVERIFY(errorName == QStringLiteral("none") || errorName == QStringLiteral("overflow")
                || errorName == QStringLiteral("underflow") || errorName == QStringLiteral("division-by-zero"));
            const auto error = errorName == QStringLiteral("overflow") ? DecimalError::Overflow
                : errorName == QStringLiteral("underflow") ? DecimalError::Underflow
                : errorName == QStringLiteral("division-by-zero") ? DecimalError::DivisionByZero : DecimalError::None;
            const QString expected = (entry.value(QStringLiteral("negative")).toBool() ? QStringLiteral("-") : QString())
                + entry.value(QStringLiteral("coefficient")).toString() + QLatin1Char('e')
                + QString::number(entry.value(QStringLiteral("exponent")).toInt());
            row(qPrintable(entry.value(QStringLiteral("name")).toString()), entry.value(QStringLiteral("left")).toString(),
                entry.value(QStringLiteral("right")).toString(), expected, entry.value(QStringLiteral("inexact")).toBool(), error);
        }
    }
    void decimalDivision()
    {
        QFETCH(QString, left);
        QFETCH(QString, right);
        QFETCH(QString, expected);
        QFETCH(bool, inexact);
        QFETCH(int, error);
        RestoreLocale locale;
        QLocale::setDefault(QLocale(QLocale::German));
        DecimalValue originalA, originalB, sentinel, result;
        QCOMPARE(DecimalValue::parse(left, originalA), DecimalError::None);
        QCOMPARE(DecimalValue::parse(right, originalB), DecimalError::None);
        QCOMPARE(DecimalValue::parse(QStringLiteral("-42.5"), sentinel), DecimalError::None);
        if (!error) QCOMPARE(DecimalValue::parse(expected, result), DecimalError::None);
        const auto equal = [](const DecimalValue &a, const DecimalValue &b) {
            return a.coefficient() == b.coefficient() && a.exponent() == b.exponent() && a.isNegative() == b.isNegative();
        };
        for (bool initialFlag : {false, true})
        {
            for (int alias = 0; alias < 3; ++alias)
            {
                DecimalValue a = originalA, b = originalB, output = sentinel;
                DecimalValue &target = alias == 1 ? a : alias == 2 ? b : output;
                const DecimalValue before = target;
                bool changed = initialFlag;
                QCOMPARE(int(DecimalValue::divide(a, b, target, changed)), error);
                QVERIFY(equal(target, error ? before : result));
                QCOMPARE(changed, error ? initialFlag : inexact);
                if (alias != 1) QVERIFY(equal(a, originalA));
                if (alias != 2) QVERIFY(equal(b, originalB));
            }
        }
    }
    void decimalDivisionSelfAlias()
    {
        for (const QString &text : {QStringLiteral("0"), QStringLiteral("-0"), QStringLiteral("2"),
             QStringLiteral("-2"), QStringLiteral("1e999"), QStringLiteral("-1e-999"), QString(50, '9')})
        {
            DecimalValue value;
            QCOMPARE(DecimalValue::parse(text, value), DecimalError::None);
            const DecimalValue before = value;
            bool changed = true;
            const bool zero = value.isZero();
            QCOMPARE(DecimalValue::divide(value, value, value, changed), zero ? DecimalError::DivisionByZero : DecimalError::None);
            QCOMPARE(value.coefficient(), zero ? before.coefficient() : QByteArray("1"));
            QCOMPARE(value.exponent(), 0);
            QCOMPARE(value.isNegative(), zero ? before.isNegative() : false);
            QCOMPARE(changed, zero);
        }
    }
    void decimalScaledIntegerOracle()
    {
        // 独立 qint64 精确参考，覆盖进位、借位、符号和小数位；所有整数运算远离溢出。
        std::mt19937 generator(20261007);
        std::uniform_int_distribution<int> distribution(-999999999, 999999999);
        for (int i = 0; i < 1000; ++i)
        {
            const qint64 a = distribution(generator), b = distribution(generator);
            DecimalValue left, right;
            QCOMPARE(DecimalValue::parse(QString::number(a) + QStringLiteral("e-9"), left), DecimalError::None);
            QCOMPARE(DecimalValue::parse(QString::number(b) + QStringLiteral("e-9"), right), DecimalError::None);
            for (int operation = 0; operation < 3; ++operation)
            {
                DecimalValue actual, expected;
                const qint64 integer = operation == 0 ? a + b : operation == 1 ? a - b : a * b;
                QCOMPARE(DecimalValue::parse(QString::number(integer) + (operation == 2 ? QStringLiteral("e-18") : QStringLiteral("e-9")), expected), DecimalError::None);
                const auto error = operation == 0 ? DecimalValue::add(left, right, actual)
                    : operation == 1 ? DecimalValue::subtract(left, right, actual) : DecimalValue::multiply(left, right, actual);
                QCOMPARE(error, DecimalError::None);
                QCOMPARE(actual.coefficient(), expected.coefficient());
                QCOMPARE(actual.exponent(), expected.exponent());
                if (!actual.isZero()) QCOMPARE(actual.isNegative(), expected.isNegative());
            }
        }
    }
    void decimalIndependentGoldenVectors()
    {
        QFile file(QFINDTESTDATA("data/decimal_vectors.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QJsonParseError parseError;
        const auto document = QJsonDocument::fromJson(file.readAll(), &parseError);
        QCOMPARE(parseError.error, QJsonParseError::NoError);
        QVERIFY(document.isArray());
        const auto rows = document.array();
        QCOMPARE(rows.size(), 360);
        for (const auto &item : rows)
        {
            const auto row = item.toObject();
            DecimalValue a, b, actual;
            QCOMPARE(DecimalValue::parse(row.value(QStringLiteral("left")).toString(), a), DecimalError::None);
            QCOMPARE(DecimalValue::parse(row.value(QStringLiteral("right")).toString(), b), DecimalError::None);
            const auto operation = row.value(QStringLiteral("operation")).toString();
            const auto error = operation == QStringLiteral("+") ? DecimalValue::add(a, b, actual)
                : operation == QStringLiteral("-") ? DecimalValue::subtract(a, b, actual) : DecimalValue::multiply(a, b, actual);
            const auto errorName = row.value(QStringLiteral("error")).toString();
            const auto expectedError = errorName == QStringLiteral("overflow") ? DecimalError::Overflow
                : errorName == QStringLiteral("underflow") ? DecimalError::Underflow
                : errorName == QStringLiteral("precision") ? DecimalError::PrecisionLimit : DecimalError::None;
            const auto description = row.value(QStringLiteral("left")).toString() + operation + row.value(QStringLiteral("right")).toString();
            QVERIFY2(error == expectedError, qPrintable(description));
            if (error != DecimalError::None) continue;
            QCOMPARE(actual.coefficient(), row.value(QStringLiteral("coefficient")).toString().toLatin1());
            QCOMPARE(actual.exponent(), row.value(QStringLiteral("exponent")).toInt());
            QCOMPARE(actual.isNegative(), row.value(QStringLiteral("negative")).toBool());
        }
    }
    void customExpandedLengthLimit()
    {
        CustomFormula formula;
        QCOMPARE(CustomFormula::parse(QStringLiteral("A=x+x"), formula), QString());
        QString output = QStringLiteral("unchanged");
        const QString largeValue = QString(2047, QLatin1Char('0')) + QLatin1Char('1');
        QVERIFY(formula.substitute(QStringLiteral("x=") + largeValue, output).contains(QStringLiteral("4096")));
        QCOMPARE(output, QStringLiteral("unchanged"));
        const QString fittingValue = QString(2046, QLatin1Char('0')) + QLatin1Char('1');
        QCOMPARE(formula.substitute(QStringLiteral("x=") + fittingValue, output), QString());
        QCOMPARE(output.size(), 4095);
        QCOMPARE(CustomFormula::parse(QStringLiteral("A=x+x "), formula), QString());
        // 恰好 4096：保留内部空格；定义两端空白会被解析器去掉。
        QCOMPARE(CustomFormula::parse(QStringLiteral("A=x +x"), formula), QString());
        QCOMPARE(formula.substitute(QStringLiteral("x=") + fittingValue, output), QString());
        QCOMPARE(output.size(), 4096);
        // 有符号参数代入时的括号也计入展开上限。
        output = QStringLiteral("unchanged");
        QVERIFY(formula.substitute(QStringLiteral("x=-") + fittingValue, output).contains(QStringLiteral("4096")));
        QCOMPARE(output, QStringLiteral("unchanged"));
        CalculationHistory history;
        history.calculate(QStringLiteral("42"));
        QString error;
        const auto record = history.calculateCustom(QStringLiteral("A=x+x"), QStringLiteral("x=") + largeValue, error);
        QCOMPARE(record.id, quint64(0));
        QVERIFY(error.contains(QStringLiteral("4096")));
        QCOMPARE(history.count(), 1);
        QCOMPARE(asDouble(history.answer()), 42.0);
    }
    void customFunctions_data()
    {
        QTest::addColumn<QString>("body");
        QTest::addColumn<QString>("input");
        QTest::addColumn<QString>("substituted");
        QTest::addColumn<double>("expected");
        QTest::newRow("add-lines") << QStringLiteral("x+y") << QStringLiteral("x=1\ny=2") << QStringLiteral("1+2") << 3.0;
        QTest::newRow("crlf-with-padding") << QStringLiteral("x+y") << QStringLiteral("  x = 1 \r\n\r\n\ty = 2\r\n") << QStringLiteral("1+2") << 3.0;
        QTest::newRow("blank-lines") << QStringLiteral("x+y") << QStringLiteral("\n x=1\n  \n y=2\n") << QStringLiteral("1+2") << 3.0;
        QTest::newRow("signed-power") << QStringLiteral("x^2+y") << QStringLiteral("x=-2\ny=3") << QStringLiteral("(-2)^2+3") << 7.0;
        QTest::newRow("unary-power") << QStringLiteral("-x^2") << QStringLiteral("x=-2") << QStringLiteral("-(-2)^2") << -4.0;
        QTest::newRow("scientific") << QStringLiteral("x+x1+_x+X+e2") << QStringLiteral("x=1e2\nx1=.5\n_x=2.\nX=+3\ne2=4") << QStringLiteral("1e2+.5+2.+(+3)+4") << 109.5;
        QTest::newRow("sqrt") << QStringLiteral("sqrt(x)") << QStringLiteral("x=9") << QStringLiteral("sqrt(9)") << 3.0;
        QTest::newRow("sqrt-large-decimal") << QStringLiteral("sqrt(x)") << QStringLiteral("x=1e400") << QStringLiteral("sqrt(1e400)") << 1e200;
        QTest::newRow("scientific-with-answer") << QStringLiteral("sin(x)+ans") << QStringLiteral("x=0.1") << QStringLiteral("sin(0.1)+ans") << std::sin(0.1) + 10;
        QTest::newRow("negative-power") << QStringLiteral("pow(x,y)") << QStringLiteral("x=2\ny=-3") << QStringLiteral("pow(2,(-3))") << 0.125;
        QTest::newRow("abs") << QStringLiteral("abs(x)") << QStringLiteral("x=-2") << QStringLiteral("abs((-2))") << 2.0;
        QTest::newRow("sin") << QStringLiteral("sin(x)") << QStringLiteral("x=0") << QStringLiteral("sin(0)") << 0.0;
        QTest::newRow("cos") << QStringLiteral("cos(x)") << QStringLiteral("x=0") << QStringLiteral("cos(0)") << 1.0;
        QTest::newRow("tan") << QStringLiteral("tan(x)") << QStringLiteral("x=0") << QStringLiteral("tan(0)") << 0.0;
        QTest::newRow("ln") << QStringLiteral("ln(x)") << QStringLiteral("x=1") << QStringLiteral("ln(1)") << 0.0;
        QTest::newRow("log") << QStringLiteral("log(x)") << QStringLiteral("x=100") << QStringLiteral("log(100)") << 2.0;
        QTest::newRow("exp") << QStringLiteral("exp(x)") << QStringLiteral("x=0") << QStringLiteral("exp(0)") << 1.0;
        QTest::newRow("floor") << QStringLiteral("floor(x)") << QStringLiteral("x=1.8") << QStringLiteral("floor(1.8)") << 1.0;
        QTest::newRow("ceil") << QStringLiteral("ceil(x)") << QStringLiteral("x=1.2") << QStringLiteral("ceil(1.2)") << 2.0;
        QTest::newRow("round") << QStringLiteral("round(x)") << QStringLiteral("x=1.5") << QStringLiteral("round(1.5)") << 2.0;
        QTest::newRow("min") << QStringLiteral("min(x,y)") << QStringLiteral("x=4\ny=2") << QStringLiteral("min(4,2)") << 2.0;
        QTest::newRow("max") << QStringLiteral("max(x,y)") << QStringLiteral("x=4\ny=2") << QStringLiteral("max(4,2)") << 4.0;
        QTest::newRow("pow") << QStringLiteral("pow(x,y)") << QStringLiteral("x=-2\ny=3") << QStringLiteral("pow((-2),3)") << -8.0;
        QTest::newRow("nested") << QStringLiteral("sqrt(x^2+y^2)+max(z,0)") << QStringLiteral("x=3\ny=4\nz=2") << QStringLiteral("sqrt(3^2+4^2)+max(2,0)") << 7.0;
        QTest::newRow("unicode-operators") << QStringLiteral("x×y−x÷y+x%y") << QStringLiteral("x=6\ny=3") << QStringLiteral("6×3−6÷3+6%3") << 16.0;
        QTest::newRow("constants-no-parameters") << QStringLiteral("PI+e+ans") << QStringLiteral("") << QStringLiteral("PI+e+ans") << std::acos(-1.0)+std::exp(1.0)+10;
        QTest::newRow("token-boundaries") << QStringLiteral("exp(x)+max(x1,x)+1e3") << QStringLiteral("x=0\nx1=2") << QStringLiteral("exp(0)+max(2,0)+1e3") << 1003.0;
    }
    void customFunctions()
    {
        RestoreLocale locale;
        QLocale::setDefault(QLocale(QLocale::German));
        QFETCH(QString, body);
        QFETCH(QString, input);
        QFETCH(QString, substituted);
        QFETCH(double, expected);
        CalculationHistory history;
        history.calculate(QStringLiteral("10"));
        QString error;
        const auto record = history.calculateCustom(QStringLiteral("A=")+body, input, error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY2(record.result.ok, qPrintable(record.result.text));
        QCOMPARE(record.expression, QStringLiteral("A=")+substituted);
        QCOMPARE(record.customDefinition, QStringLiteral("A=")+body);
        QCOMPARE(record.parameterInput, input);
        QCOMPARE(asDouble(record.answerBefore), 10.0);
        QCOMPARE(asDouble(record.result.value), expected);
        QCOMPARE(asDouble(history.answer()), expected);
        QCOMPARE(record.id, quint64(2));
    }
    void customInvalidDefinition_data()
    {
        QTest::addColumn<QString>("definition");
        for (const auto *text : {"x+y", "1A=x", "sin=x", "ANS=x", "A=A+1", "A=x+", "A=foo(x)",
                                "A=pow(x)", "A=sin(x,y)", "A=sin", "A=x y", "A=x=1", "A=2x", "A=1e", "A="})
            QTest::newRow(text) << QString::fromLatin1(text);
        QTest::newRow("chinese-name") << QStringLiteral("面积=x");
        QTest::newRow("chinese-parameter") << QStringLiteral("A=宽+1");
        QTest::newRow("length") << QStringLiteral("A=x+") + QString(4096, QLatin1Char('1'));
        QTest::newRow("depth") << QStringLiteral("A=") + QString(130, '(') + QStringLiteral("x") + QString(130, ')');
    }
    void customInvalidDefinition()
    {
        QFETCH(QString, definition);
        CustomFormula formula;
        QVERIFY(CustomFormula::parse(QStringLiteral("Original=x+y"), formula).isEmpty());
        QVERIFY(!CustomFormula::parse(definition, formula).isEmpty());
        QCOMPARE(formula.definition(), QStringLiteral("Original=x+y"));
    }
    void customInvalidParameters_data()
    {
        QTest::addColumn<QString>("input");
        for (const auto *text : {"", "x=1", "x=\ny=2", "x=1\ny=", "x=1\nx=2\ny=3", "x=1\nz=2", "X=1\ny=2",
                                "x=1+2\ny=3", "x=nan\ny=2", "x=inf\ny=2", "x=1e1000\ny=2", "x=1e-1000\ny=2",
                                "x=1y=2", "x=1,\ny=2", "x=(1)\ny=2", "oops\nx=1\ny=2", "x=1\ny=2 extra", "x=ans\ny=2"})
            QTest::newRow(text[0] ? qPrintable(QString::fromLatin1(text).replace(QLatin1Char('\n'), QStringLiteral(" / "))) : "empty") << QString::fromLatin1(text);
        QTest::newRow("same-line-space") << QStringLiteral("x=1 y=2");
        QTest::newRow("same-line-tab") << QStringLiteral("x=1\ty=2");
        QTest::newRow("value-on-next-line") << QStringLiteral("x=\n1\ny=2");
        QTest::newRow("extra-equals") << QStringLiteral("x==1\ny=2");
        QTest::newRow("fullwidth") << QStringLiteral("x=１\ny=2");
    }
    void customInvalidParameters()
    {
        QFETCH(QString, input);
        CustomFormula formula;
        QVERIFY(CustomFormula::parse(QStringLiteral("A=x+y"), formula).isEmpty());
        QString expression = QStringLiteral("unchanged");
        QVERIFY(!formula.substitute(input, expression).isEmpty());
        QCOMPARE(expression, QStringLiteral("unchanged"));
        CalculationHistory history;
        history.calculate(QStringLiteral("42"));
        QString error;
        QCOMPARE(history.calculateCustom(QStringLiteral("A=x+y"), input, error).id, quint64(0));
        QVERIFY(!error.isEmpty());
        QCOMPARE(history.count(), 1);
        QCOMPARE(asDouble(history.answer()), 42.0);
    }
    void customManyParametersAndSignedZero()
    {
        QStringList names, assignments;
        for (int i = 0; i < 40; ++i)
        {
            const QString name = QStringLiteral("x_%1").arg(i);
            names.append(name);
            assignments.append(name + QStringLiteral("=1"));
        }
        CustomFormula formula;
        QVERIFY(CustomFormula::parse(QStringLiteral("Total=") + names.join(QLatin1Char('+')), formula).isEmpty());
        QCOMPARE(formula.parameters().size(), 40);
        QCOMPARE(formula.parameterTemplate().split(QLatin1Char('\n')).size(), 40);
        CalculationHistory history;
        QString error;
        QCOMPARE(asDouble(history.calculateCustom(formula.definition(), assignments.join(QLatin1Char('\n')), error).result.value), 40.0);
        const auto zero = history.calculateCustom(QStringLiteral("Zero=x"), QStringLiteral("x=-0"), error);
        QCOMPARE(zero.valueText(), QStringLiteral("-0"));
        QCOMPARE(zero.expression, QStringLiteral("Zero=(-0)"));
    }
    void customAnalysisDoesNotEvaluateAndKeepsParameterOrder()
    {
        CustomFormula formula;
        QVERIFY(CustomFormula::parse(QStringLiteral(" A_1 = ln(x-1)+1/(y-y)+sqrt(-2)+1e400+X+x "), formula).isEmpty());
        QCOMPARE(formula.parameters(), QStringList({"x", "y", "X"}));
        QCOMPARE(formula.parameterTemplate(), QStringLiteral("x=\ny=\nX="));
        QCOMPARE(formula.parameterTemplate(QStringLiteral("y=\nx=1e-\nold=2\nX=4")), QStringLiteral("x=1e-\ny=\nX=4"));
        // 不把普通模式扩展成变量／赋值系统。
        QVERIFY(!ExpressionEngine::evaluate(QStringLiteral("x+1")).ok);
        QVERIFY(!ExpressionEngine::evaluate(QStringLiteral("A=1+2")).ok);
    }
    void customMathFailuresAndSnapshots()
    {
        CalculationHistory history;
        QString error;
        const auto first = history.calculateCustom(QStringLiteral("A=x+y"), QStringLiteral("x=1\ny=2"), error);
        const auto again = history.calculateCustom(QStringLiteral("A=x+y"), QStringLiteral("x=1\ny=2"), error);
        QCOMPARE(again.id, quint64(2));
        const auto failed = history.calculateCustom(QStringLiteral("LongName=x/y"), QStringLiteral("x=1\ny=0"), error);
        QVERIFY(error.isEmpty());
        QVERIFY(!failed.result.ok);
        QCOMPARE(failed.result.error, CalculationError::DivisionByZero);
        QCOMPARE(failed.expression.mid(failed.result.errorPosition, failed.result.errorLength), QStringLiteral("0"));
        QCOMPARE(asDouble(history.answer()), 3.0);
        const auto domain = history.calculateCustom(QStringLiteral("A=sqrt(x)"), QStringLiteral("x=-1"), error);
        QCOMPARE(domain.result.error, CalculationError::Domain);
        QCOMPARE(asDouble(history.calculate(QStringLiteral("ans+1")).result.value), 4.0);
        QCOMPARE(history.records().first().calculationText(), QStringLiteral("A=1+2\n= 3"));
        QCOMPARE(first.expression, history.records().first().expression);
        QVERIFY(CalculationExport::serialize(history.records(), CalculationExport::Format::Text).contains("A=1+2\n= 3"));
        QVERIFY(CalculationExport::serialize(history.records(), CalculationExport::Format::Markdown).contains("A=1+2"));
    }
    void customSessionSnapshots()
    {
        CalculationSession original;
        QString error;
        original.history.calculateCustom(QStringLiteral("A=x+y"), QStringLiteral("x=1\ny=2"), error);
        auto records = original.history.records();
        records[0].result.value = decimalNumber(QStringLiteral("17")); // 已保存的结果快照必须保留，不能用当前求值替换成 3。
        records[0].result.text = QStringLiteral("历史结果 17");
        QVERIFY(original.history.restoreRecords(records));
        original.input = {QStringLiteral("x=5\ny=6"), 3, 3, QStringLiteral("A=x+y")};
        original.customInput = original.input;
        original.normalInput = {QStringLiteral("123+"), 4, 2};
        CalculationSession restored;
        const auto bytes = SessionFormat::encode(original);
        QVERIFY(SessionFormat::decode(bytes, restored).isEmpty());
        QCOMPARE(SessionFormat::encode(restored), bytes);
        QCOMPARE(asDouble(restored.history.answer()), 17.0);
        QCOMPARE(restored.history.records().first().result.text, QStringLiteral("17"));
        QCOMPARE(restored.normalInput.text, QStringLiteral("123+"));
    }
    void corruptCustomSessionsAreAtomic_data()
    {
        QTest::addColumn<QString>("field");
        for (const auto *field : {"definition", "values", "display", "normal-mode", "missing-buffer", "active-definition"})
            QTest::newRow(field) << QString::fromLatin1(field);
    }
    void corruptCustomSessionsAreAtomic()
    {
        QFETCH(QString, field);
        CalculationSession original;
        QString error;
        original.history.calculateCustom(QStringLiteral("A=x"), QStringLiteral("x=2"), error);
        auto root = QJsonDocument::fromJson(SessionFormat::encode(original)).object();
        auto records = root.value("records").toArray();
        auto record = records.first().toObject();
        if (field == "definition") record.insert("customDefinition", "A=foo(x)");
        if (field == "values") record.insert("parameterInput", "x=3");
        if (field == "display") record.insert("expression", "A=3");
        records[0] = record;
        root.insert("records", records);
        if (field == "normal-mode" || field == "active-definition")
        {
            const QString key = field == "normal-mode" ? QStringLiteral("normalInput") : QStringLiteral("input");
            auto input = root.value(key).toObject();
            input.insert("customDefinition", field == "normal-mode" ? "A=x" : "A=x+");
            root.insert(key, input);
        }
        if (field == "missing-buffer") root.remove("customInput");
        CalculationSession destination;
        destination.history.calculate(QStringLiteral("42"));
        const auto before = SessionFormat::encode(destination);
        QVERIFY(!SessionFormat::decode(QJsonDocument(root).toJson(), destination).isEmpty());
        QCOMPARE(SessionFormat::encode(destination), before);
    }
    void unsupportedVersionFileStaysUnchanged_data()
    {
        QTest::addColumn<int>("version");
        QTest::newRow("unsupported-1") << 1;
        QTest::newRow("unsupported-2") << 2;
        QTest::newRow("unsupported-3") << 3;
        QTest::newRow("unsupported-5") << 5;
    }
    void unsupportedVersionFileStaysUnchanged()
    {
        QFETCH(int, version);
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("future.calctabdd"));
        CalculationSession original;
        original.history.calculate(QStringLiteral("42"));
        auto root = QJsonDocument::fromJson(SessionFormat::encode(original)).object();
        root.insert(QStringLiteral("version"), version);
        root.insert(QStringLiteral("futureState"), QStringLiteral("preserve unknown data"));
        const QByteArray bytes = QJsonDocument(root).toJson();
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(bytes), qint64(bytes.size()));
        file.close();
        CalculationSessionFile store;
        CalculationSession restored;
        QVERIFY(store.load(path, restored).contains(QStringLiteral("格式版本")));
        QCOMPARE(restored.history.count(), 0);
        QVERIFY(store.path().isEmpty());
        QVERIFY(!QFileInfo::exists(path + QStringLiteral(".lock")));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), bytes);
    }
    void sessionFilesSurviveProcessExit_data()
    {
        QTest::addColumn<bool>("crash");
        QTest::newRow("normal-exit") << false;
        QTest::newRow("abrupt-exit") << true;
    }
    void sessionFilesSurviveProcessExit()
    {
        QFETCH(bool, crash);
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("process.calctabdd"));
        QProcess process;
        process.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--hold-session"), path});
        QVERIFY(process.waitForStarted(5000));
        QVERIFY(process.waitForReadyRead(5000));
        QCOMPARE(process.readAllStandardOutput().trimmed(), QByteArray("LOCKED"));
        CalculationSessionFile file;
        CalculationSession session;
        QVERIFY(!file.load(path, session).isEmpty());
        if (crash) process.kill();
        else process.write("close\n");
        QVERIFY(process.waitForFinished(5000));
        if (!crash) QCOMPARE(process.exitCode(), 0);
        QVERIFY2(file.load(path, session).isEmpty(), "Session should be available after its process exits");
        QCOMPARE(session.history.count(), 4);
        QCOMPARE(asDouble(session.history.answer()), 42.0);
        QCOMPARE(session.history.programmerAnswer().text(), QStringLiteral("18446744073709551615"));
        QCOMPARE(session.programmerInput.programmerConfig, (ProgrammerConfig{16, true}));
        QCOMPARE(session.programmerInput.text, QStringLiteral("ans+1"));
        QCOMPARE(session.input.text, QStringLiteral("跨进程草稿😀"));
        QCOMPARE(session.history.records().last().result.error, CalculationError::DivisionByZero);
    }
    void sessionRoundTripKeepsSnapshotsAndNavigation()
    {
        CalculationSession original;
        original.history.calculate(QStringLiteral("0.1+0.2"));
        original.history.calculate(QStringLiteral("ans+1"));
        original.history.calculate(QStringLiteral("ln(0)"));
        original.input = {QStringLiteral("临时😀\nans + 7"), 5, 1};
        original.draft = {QStringLiteral("  草稿😀\n99 + "), 3, 8};
        original.historyPosition = 1;
        original.recalledInputs.insert(2, original.input);
        original.recalledInputs.insert(3, {QStringLiteral("ln(9)"), 4, 4});
        // 独立构造历史快照，确保恢复不会再次调用求值。
        auto records = original.history.records();
        records[0].expression = QStringLiteral("old_function(中文😀)");
        records[0].result.text = QStringLiteral("历史显示文本");
        QVERIFY(original.history.restoreRecords(records));
        RestoreLocale locale;
        QLocale::setDefault(QLocale(QLocale::German));
        const QByteArray bytes = SessionFormat::encode(original);
        CalculationSession restored;
        const QString error = SessionFormat::decode(bytes, restored);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(SessionFormat::encode(restored), bytes);
        QCOMPARE(bits(restored.history.answer()), bits(original.history.answer()));
        QCOMPARE(restored.history.records().first().expression, records[0].expression);
        QCOMPARE(restored.history.records().first().result.text, records[0].result.value.text());
        QCOMPARE(restored.history.records().last().result.error, CalculationError::Domain);
        QCOMPARE(restored.input.text, original.input.text);
        QCOMPARE(restored.input.anchor, 1);
        QCOMPARE(restored.draft.position, 3);
        QCOMPARE(restored.recalledInputs.value(3).text, QStringLiteral("ln(9)"));
        QCOMPARE(restored.history.calculate(QStringLiteral("ans+1")).id, quint64(4));
        QCOMPARE(bits(restored.history.answer()), bits(ExpressionEngine::evaluate(QStringLiteral("ans+1"), original.history.answer()).value));
    }
    void sessionNumbersRoundTripExactly()
    {
        QVector<double> values{0, -0.0, std::numeric_limits<double>::max(),
            std::numeric_limits<double>::min(), std::numeric_limits<double>::denorm_min(),
            -std::numeric_limits<double>::denorm_min(), 0.1 + 0.2, 9007199254740992.0};
        std::mt19937_64 random(803);
        while (values.size() < 500)
        {
            const quint64 raw = random();
            double value;
            std::memcpy(&value, &raw, sizeof(value));
            if (std::isfinite(value)) values.append(value);
        }
        CalculationSession original;
        QVector<CalculationRecord> records;
        NumericValue before;
        for (const double value : values)
        {
            CalculationRecord entry;
            entry.id = static_cast<quint64>(records.size()) + 1;
            entry.expression = QStringLiteral("historical result");
            entry.result.ok = true;
            entry.result.value = binaryNumber(value);
            entry.result.text = QStringLiteral("saved display");
            entry.answerBefore = before;
            records.append(entry);
            before = entry.result.value;
        }
        QVERIFY(original.history.restoreRecords(records));
        CalculationSession restored;
        const QString error = SessionFormat::decode(SessionFormat::encode(original), restored);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        for (int i = 0; i < values.size(); ++i)
        {
            QCOMPARE(bits(restored.history.records().at(i).result.value), bits(values[i]));
            QCOMPARE(bits(restored.history.records().at(i).answerBefore), bits(records[i].answerBefore));
        }
    }
    void invalidSessionsLeaveDestinationUntouched_data()
    {
        QTest::addColumn<QString>("field");
        QTest::addColumn<QJsonValue>("replacement");
        QTest::newRow("future-version") << QStringLiteral("version") << QJsonValue(5);
        QTest::newRow("previous-version") << QStringLiteral("version") << QJsonValue(3);
        QTest::newRow("other-version") << QStringLiteral("version") << QJsonValue(1);
        QTest::newRow("zero-version") << QStringLiteral("version") << QJsonValue(0);
        QTest::newRow("missing-version") << QStringLiteral("version") << QJsonValue();
        QTest::newRow("wrong-format") << QStringLiteral("format") << QJsonValue("Other.Session");
        QTest::newRow("numeric-answer") << QStringLiteral("answer") << QJsonValue(42);
        QTest::newRow("answer-mismatch") << QStringLiteral("answer")
            << QJsonValue(QJsonObject{{"kind", "decimal"}, {"text", "41"}, {"sources", QJsonArray()}});
        QTest::newRow("missing-records") << QStringLiteral("records") << QJsonValue();
        QTest::newRow("invalid-navigation") << QStringLiteral("historyPosition") << QJsonValue(1);
        QTest::newRow("fractional-navigation") << QStringLiteral("historyPosition") << QJsonValue(0.5);
        QTest::newRow("invalid-input") << QStringLiteral("input")
            << QJsonValue(QJsonObject{{"text", "x"}, {"position", 2}, {"anchor", 0}, {"customDefinition", ""}});
        QTest::newRow("invalid-draft") << QStringLiteral("draft")
            << QJsonValue(QJsonObject{{"text", "x"}, {"position", 0}, {"anchor", 2}, {"customDefinition", ""}});
        QTest::newRow("missing-recalled") << QStringLiteral("recalledInputs") << QJsonValue();
        QTest::newRow("wrong-id") << QStringLiteral("record.id") << QJsonValue("2");
        QTest::newRow("unknown-error") << QStringLiteral("record.error") << QJsonValue(99);
        QTest::newRow("success-with-error") << QStringLiteral("record.error") << QJsonValue(1);
        QTest::newRow("negative-length") << QStringLiteral("record.errorLength") << QJsonValue(-1);
        QTest::newRow("invalid-position") << QStringLiteral("record.errorPosition") << QJsonValue(999);
        QTest::newRow("missing-ok") << QStringLiteral("record.ok") << QJsonValue();
        QTest::newRow("before-mismatch") << QStringLiteral("record.answerBefore")
            << QJsonValue(QJsonObject{{"kind", "decimal"}, {"text", "9"}, {"sources", QJsonArray()}});
        QTest::newRow("missing-value") << QStringLiteral("record.value") << QJsonValue();
        QTest::newRow("unexpected-success-text") << QStringLiteral("record.text") << QJsonValue("untrusted");
        QTest::newRow("missing-record-definition") << QStringLiteral("record.customDefinition") << QJsonValue();
        QTest::newRow("missing-record-parameters") << QStringLiteral("record.parameterInput") << QJsonValue();
        QTest::newRow("missing-mode-draft") << QStringLiteral("normalInput") << QJsonValue();
        QTest::newRow("missing-expression") << QStringLiteral("record.expression") << QJsonValue();
    }
    void invalidSessionsLeaveDestinationUntouched()
    {
        QFETCH(QString, field);
        QFETCH(QJsonValue, replacement);
        CalculationSession original;
        original.history.calculate(QStringLiteral("42"));
        auto root = QJsonDocument::fromJson(SessionFormat::encode(original)).object();
        if (field.startsWith(QStringLiteral("record.")))
        {
            auto array = root.value(QStringLiteral("records")).toArray();
            auto record = array.first().toObject();
            record.insert(field.mid(7), replacement);
            array[0] = record;
            root.insert(QStringLiteral("records"), array);
        }
        else root.insert(field, replacement);
        CalculationSession destination;
        destination.history.calculate(QStringLiteral("7"));
        destination.input = {QStringLiteral("草稿"), 1, 0};
        const QByteArray before = SessionFormat::encode(destination);
        QVERIFY(!SessionFormat::decode(QJsonDocument(root).toJson(), destination).isEmpty());
        QCOMPARE(SessionFormat::encode(destination), before);
    }
    void truncatedAndOversizedSessionsAreRejected()
    {
        CalculationSession session;
        session.history.calculate(QStringLiteral("5"));
        const auto before = SessionFormat::encode(session);
        for (const QByteArray &invalid : {before.left(before.size() / 2), QByteArray("[]"), QByteArray(),
                                        QByteArray(SessionFormat::maximumBytes + 1, ' ')})
        {
            QVERIFY(!SessionFormat::decode(invalid, session).isEmpty());
            QCOMPARE(SessionFormat::encode(session), before);
        }
        auto root = QJsonDocument::fromJson(before).object();
        QJsonArray records;
        for (int i = 0; i <= SessionFormat::maximumRecords; ++i) records.append(QJsonObject());
        root.insert(QStringLiteral("records"), records);
        QVERIFY(!SessionFormat::decode(QJsonDocument(root).toJson(), session).isEmpty());
        QCOMPARE(SessionFormat::encode(session), before);
    }
    void repeatedSessionSavesFollowHistorySnapshots()
    {
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("snapshots.calctabdd"));
        CalculationSession original;
        original.history.calculate(QStringLiteral("1+1"));
        const QByteArray originalBytes = SessionFormat::encode(original);
        CalculationSession draft = original;
        draft.input = {QStringLiteral("草稿😀\n    \"records\": [\n    ],\n路径\\和引号\""), 3, 1};
        draft.normalInput = draft.input;
        CalculationSession sameCount = original;
        sameCount.history.clear();
        sameCount.history.calculate(QStringLiteral("2"));
        CalculationSession restored = original;
        auto records = original.history.records();
        records[0].expression = QStringLiteral("historical_function()");
        QVERIFY(restored.history.restoreRecords(records));
        CalculationSession customBranch = original;
        QString error;
        customBranch.history.calculateCustom(QStringLiteral("A=x/3"), QStringLiteral("x=1"), error);
        QVERIFY(error.isEmpty());
        CalculationSession integerBranch = original;
        integerBranch.history.calculateProgrammer(QStringLiteral("0xFF+1"), {8, false});
        integerBranch.history.calculateProgrammer(QStringLiteral("1/0"), {8, false});
        CalculationSession rebuilt = original;
        rebuilt.history.clear();
        rebuilt.history.calculate(QStringLiteral("6/3"));
        CalculationSessionFile file;
        QVERIFY(file.create(path, original).isEmpty());
        for (const auto &session : {draft, sameCount, restored, customBranch, integerBranch,
                                   original, CalculationSession(), rebuilt, draft})
        {
            QVERIFY(file.save(session).isEmpty());
            QCOMPARE(savedSessionBytes(path), SessionFormat::encode(session));
        }
        QCOMPARE(SessionFormat::encode(original), originalBytes);
    }

    void repeatedSessionSavesStillRejectInvalidState_data()
    {
        QTest::addColumn<int>("change");
        const char *names[] = {"cursor", "anchor", "normal-mode", "custom-without-definition",
            "invalid-definition", "programmer-draft-mode", "invalid-config", "conflicting-mode",
            "navigation-range", "missing-recall", "recalled-id", "recalled-mode", "recalled-definition",
            "browsing-input-mismatch", "orphan-recalled", "orphan-draft", "oversized-draft"};
        for (int i = 0; i < int(sizeof(names) / sizeof(names[0])); ++i) QTest::newRow(names[i]) << i;
    }

    void repeatedSessionSavesStillRejectInvalidState()
    {
        QFETCH(int, change);
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("state.calctabdd"));
        CalculationSession valid;
        valid.history.calculate(QStringLiteral("2"));
        QString error;
        valid.history.calculateCustom(QStringLiteral("A=x"), QStringLiteral("x=3"), error);
        QVERIFY(error.isEmpty());
        valid.history.calculateProgrammer(QStringLiteral("7"), {16, false});
        valid.input = {QStringLiteral("draft"), 2, 0};
        valid.normalInput = valid.input;
        CalculationSessionFile file;
        QVERIFY(file.create(path, valid).isEmpty());
        const auto before = savedSessionBytes(path);
        CalculationSession invalid = valid;
        switch (change)
        {
        case 0: invalid.input.position = 6; break;
        case 1: invalid.input.anchor = -1; break;
        case 2: invalid.normalInput.programmer = true; break;
        case 3: invalid.customInput.text = QStringLiteral("x=1"); break;
        case 4: invalid.input.customDefinition = QStringLiteral("A=x+"); break;
        case 5: invalid.programmerInput.programmer = false; break;
        case 6: invalid.programmerInput.programmerConfig = {7, false}; break;
        case 7: invalid.input.programmer = true; invalid.input.customDefinition = QStringLiteral("A=x"); break;
        case 8: invalid.historyPosition = 3; break;
        case 9: invalid.historyPosition = 0; break;
        case 10: invalid.recalledInputs.insert(99, valid.input); break;
        case 11:
            invalid.historyPosition = 0;
            invalid.input.programmer = true;
            invalid.recalledInputs.insert(1, invalid.input);
            break;
        case 12:
            invalid.historyPosition = 1;
            invalid.input.customDefinition = QStringLiteral("B=y");
            invalid.recalledInputs.insert(2, invalid.input);
            break;
        case 13:
            invalid.historyPosition = 0;
            invalid.recalledInputs.insert(1, {QStringLiteral("other"), 0, 0});
            break;
        case 14: invalid.recalledInputs.insert(1, valid.input); break;
        case 15: invalid.draft.text = QStringLiteral("orphan"); break;
        case 16: invalid.input.text = QString(SessionFormat::maximumBytes, QLatin1Char('x')); break;
        }
        CalculationSession checked;
        QVERIFY(!SessionFormat::decode(SessionFormat::encode(invalid), checked).isEmpty());
        QVERIFY(!file.save(invalid).isEmpty());
        QCOMPARE(savedSessionBytes(path), before);
        valid.input = {QStringLiteral("retry"), 5, 0};
        QVERIFY(file.save(valid).isEmpty());
        QCOMPARE(savedSessionBytes(path), SessionFormat::encode(valid));
    }

    void repeatedSessionSavesPreserveConflictAndRetryProtection()
    {
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("retry.calctabdd"));
        CalculationSession session;
        session.history.calculate(QStringLiteral("42"));
        session.history.calculate(QStringLiteral("-0"));
        QString error;
        session.history.calculateCustom(QStringLiteral("A=x/3"), QStringLiteral("x=1"), error);
        QVERIFY(error.isEmpty());
        session.history.calculateProgrammer(QStringLiteral("255+1"), {8, false});
        session.history.calculate(QStringLiteral("1/0"));
        {
            CalculationSessionFile initial;
            QVERIFY(initial.create(path, session).isEmpty());
        }
        // 加载的合法文件可以使用不同排版；外部修改检测必须保存原始字节。
        QFile formatted(path);
        QVERIFY(formatted.open(QIODevice::WriteOnly));
        const QByteArray compact = QJsonDocument::fromJson(SessionFormat::encode(session))
            .toJson(QJsonDocument::Compact) + "\r\n";
        QCOMPARE(formatted.write(compact), qint64(compact.size()));
        formatted.close();
        CalculationSessionFile file;
        CalculationSession loaded;
        QVERIFY(file.load(path, loaded).isEmpty());
        const QByteArray original = savedSessionBytes(path);
        QFile external(path);
        QVERIFY(external.open(QIODevice::WriteOnly));
        QByteArray changed = original;
        changed[changed.size() - 1] = ' '; // 相同长度、仍为合法 JSON 的尾部单字节修改。
        QCOMPARE(external.write(changed), qint64(changed.size()));
        external.close();
        loaded.input = {QStringLiteral("draft"), 5, 1};
        QVERIFY(!file.save(loaded).isEmpty());
        QCOMPARE(savedSessionBytes(path), changed);
        QVERIFY(external.open(QIODevice::WriteOnly));
        QCOMPARE(external.write(original), qint64(original.size()));
        external.close();
        QVERIFY(file.save(loaded).isEmpty());
        const QByteArray savedDraft = savedSessionBytes(path);
        QCOMPARE(savedDraft, SessionFormat::encode(loaded));
        CalculationSession appended = loaded;
        appended.history.calculate(QStringLiteral("ans+1"));
        QVERIFY(QFile::rename(path, path + QStringLiteral(".bak")));
        QVERIFY(QDir().mkdir(path));
        QVERIFY(!file.save(appended).isEmpty());
        QVERIFY(QDir().rmdir(path));
        QVERIFY(QFile::rename(path + QStringLiteral(".bak"), path));
        QCOMPARE(savedSessionBytes(path), savedDraft);
        QVERIFY(file.save(appended).isEmpty());
        QCOMPARE(savedSessionBytes(path), SessionFormat::encode(appended));
        QVERIFY(file.save(loaded).isEmpty());
        QCOMPARE(savedSessionBytes(path), savedDraft);
    }

    void sessionSaveDoesNotTrustUnvalidatedHistory()
    {
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("invalid-history.calctabdd"));
        CalculationSession valid;
        valid.history.calculate(QStringLiteral("1"));
        CalculationSessionFile file;
        QVERIFY(file.create(path, valid).isEmpty());
        const QByteArray before = savedSessionBytes(path);
        for (bool programmer : {false, true})
        {
            CalculationSession invalid = valid;
            if (programmer) invalid.history.calculateProgrammer(QStringLiteral("1"), {7, false});
            else invalid.history.calculate(QString());
            QVERIFY(!file.save(invalid).isEmpty());
            QCOMPARE(savedSessionBytes(path), before);
            QVERIFY(file.save(valid).isEmpty());
        }
    }

    void sessionFilesLockAndResumeWithoutOverwriting()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("本地😀.calctabdd"));
        CalculationSession session;
        session.history.calculate(QStringLiteral("42"));
        {
            CalculationSessionFile first;
            QVERIFY(first.create(path, session).isEmpty());
            CalculationSessionFile other;
            CalculationSession destination;
            QVERIFY(!other.load(path, destination).isEmpty());
            QVERIFY(!other.create(path, destination).isEmpty());
            const QString alias = directory.path() + QStringLiteral("/./本地😀.calctabdd");
            QVERIFY(!other.load(alias, destination).isEmpty());
            session.history.calculate(QStringLiteral("ans+1"));
            QVERIFY(first.save(session).isEmpty());
        }
        CalculationSessionFile reopened;
        CalculationSession restored;
        QVERIFY(reopened.load(path, restored).isEmpty());
        QCOMPARE(SessionFormat::encode(restored), SessionFormat::encode(session));
        QVERIFY(reopened.save(restored).isEmpty());
        QVERIFY(QFileInfo::exists(path + QStringLiteral(".lock")));
    }
    void sessionFailureKeepsOldBytesAndCanRetryOrSaveElsewhere_data()
    {
        QTest::addColumn<bool>("programmer");
        QTest::newRow("math") << false;
        QTest::newRow("mixed") << true;
    }
    void sessionFailureKeepsOldBytesAndCanRetryOrSaveElsewhere()
    {
        QFETCH(bool, programmer);
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("session.calctabdd"));
        CalculationSession session;
        session.history.calculate(QStringLiteral("9"));
        if (programmer)
        {
            session.history.calculateProgrammer(QStringLiteral("0xFFFFFFFFFFFFFFFF"), {64, false});
            session.programmerInput = {QStringLiteral("ans+1"), 3, 1, {}, {}, true, {16, true}};
        }
        CalculationSessionFile file;
        QVERIFY(file.create(path, session).isEmpty());
        QFile saved(path);
        QVERIFY(saved.open(QIODevice::ReadOnly));
        const auto bytes = saved.readAll();
        saved.close();
        // 移走文件并用同名目录阻止提交，不依赖 root 权限或 Windows ACL。
        QVERIFY(QFile::rename(path, path + QStringLiteral(".bak")));
        QVERIFY(QDir().mkdir(path));
        session.history.calculate(QStringLiteral("ans+1"));
        QVERIFY(!file.save(session).isEmpty());
        QVERIFY(QDir().rmdir(path));
        QVERIFY(QFile::rename(path + QStringLiteral(".bak"), path));
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QCOMPARE(saved.readAll(), bytes);
        saved.close();
        QVERIFY(file.save(session).isEmpty());
        QVERIFY(saved.open(QIODevice::WriteOnly));
        saved.write("externally modified");
        saved.close();
        QVERIFY(!file.save(session).isEmpty());
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QCOMPARE(saved.readAll(), QByteArray("externally modified"));
        saved.close();
        CalculationSessionFile rescue;
        QVERIFY(rescue.create(directory.filePath(QStringLiteral("rescue.calctabdd")), session).isEmpty());
        QCOMPARE(session.history.count(), programmer ? 3 : 2);
    }
    void mixedSessionLimitsPreserveLastCompleteFile_data()
    {
        QTest::addColumn<bool>("recordLimit");
        QTest::newRow("16-MiB") << false;
        QTest::newRow("10000-records") << true;
    }
    void mixedSessionLimitsPreserveLastCompleteFile()
    {
        QFETCH(bool, recordLimit);
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("limits.calctabdd"));
        CalculationSession session;
        session.history.calculate(QStringLiteral("-0"));
        session.history.calculateProgrammer(QStringLiteral("0xFFFFFFFFFFFFFFFF"), {64, false});
        if (recordLimit)
            while (session.history.count() < SessionFormat::maximumRecords)
                session.history.calculateProgrammer(QStringLiteral("ans"), {64, false});
        CalculationSessionFile file;
        const QString error = file.create(path, session);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        const auto before = SessionFormat::encode(session);
        if (recordLimit) session.history.calculateProgrammer(QStringLiteral("ans"), {64, false});
        else session.programmerInput.text = QString(SessionFormat::maximumBytes, QLatin1Char('a'));
        QVERIFY(!file.save(session).isEmpty());
        QFile saved(path);
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QCOMPARE(saved.readAll(), before);
        QVERIFY(QFileInfo::exists(path + QStringLiteral(".lock")));
        saved.close();
        session.programmerInput.text.clear();
        if (recordLimit) session.history.clear();
        QVERIFY(file.save(session).isEmpty());
    }
    void existingOrDamagedSessionIsNeverTruncated()
    {
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("existing.calctabdd"));
        QFile original(path);
        QVERIFY(original.open(QIODevice::WriteOnly));
        original.write("broken snapshot");
        original.close();
        CalculationSession session;
        session.history.calculate(QStringLiteral("42"));
        const auto before = SessionFormat::encode(session);
        CalculationSessionFile file;
        QVERIFY(!file.create(path, session).isEmpty());
        QVERIFY(!file.load(path, session).isEmpty());
        QCOMPARE(SessionFormat::encode(session), before);
        QVERIFY(original.open(QIODevice::ReadOnly));
        QCOMPARE(original.readAll(), QByteArray("broken snapshot"));
        original.close();
        QVERIFY(!QFileInfo::exists(path + QStringLiteral(".lock")));
        QVERIFY(!file.create(directory.filePath(QStringLiteral("missing/file.calctabdd")), session).isEmpty());
        QVERIFY(file.create(directory.filePath(QStringLiteral("new.calctabdd")), session).isEmpty());
    }
    void emptyAndClearedSessionsResetAnswerAndNumbering()
    {
        CalculationSession original;
        original.history.calculate(QStringLiteral("-0"));
        original.history.calculate(QStringLiteral("1+"));
        CalculationSession restored;
        QVERIFY(SessionFormat::decode(SessionFormat::encode(original), restored).isEmpty());
        QCOMPARE(bits(restored.history.answer()), bits(-0.0));
        original.history.clear();
        original.input = {QStringLiteral("草稿😀"), 2, 0};
        QVERIFY(SessionFormat::decode(SessionFormat::encode(original), restored).isEmpty());
        QCOMPARE(restored.history.count(), 0);
        QCOMPARE(bits(restored.history.answer()), bits(0.0));
        QCOMPARE(restored.history.calculate(QStringLiteral("ans+1")).id, quint64(1));
        QCOMPARE(asDouble(restored.history.answer()), 1.0);
    }
    void exportKeepsOrderAndHistoricalResults_data()
    {
        QTest::addColumn<bool>("markdown");
        QTest::newRow("txt") << false;
        QTest::newRow("markdown") << true;
    }
    void exportKeepsOrderAndHistoricalResults()
    {
        QFETCH(bool, markdown);
        CalculationHistory history;
        history.calculate(QStringLiteral("6*7"));
        history.calculate(QStringLiteral("ans+1"));
        history.calculate(QStringLiteral("1/0"));
        history.calculate(QStringLiteral("100"));
        const auto snapshot = history.records();
        const QByteArray bytes = CalculationExport::serialize(snapshot, markdown
            ? CalculationExport::Format::Markdown : CalculationExport::Format::Text);
        const QString text = QString::fromUtf8(bytes);
        QVERIFY(text.contains(QStringLiteral("6*7\n= 42")));
        QVERIFY(text.contains(QStringLiteral("ans+1\n= 43")));
        QVERIFY(text.contains(QStringLiteral("1/0\n无法计算：")));
        QVERIFY(text.contains(QStringLiteral("100\n= 100")));
        QVERIFY(text.indexOf(QStringLiteral("6*7\n= 42")) < text.indexOf(QStringLiteral("ans+1\n= 43")));
        QVERIFY(text.indexOf(QStringLiteral("ans+1\n= 43")) < text.indexOf(QStringLiteral("1/0\n无法计算：")));
        QVERIFY(text.indexOf(QStringLiteral("1/0\n无法计算：")) < text.indexOf(QStringLiteral("100\n= 100")));
        QVERIFY(text.contains(snapshot.at(2).result.text));
        QVERIFY(!text.contains(QStringLiteral("= 101"))); // 不按当前 ans 重算历史。
        QVERIFY(text.contains(markdown ? QStringLiteral("## 记录 04") : QStringLiteral("[04]")));
        QCOMPARE(history.count(), 4);
        QCOMPARE(asDouble(history.answer()), 100.0);
        QCOMPARE(asDouble(history.record(2)->result.value), 43.0);
        QCOMPARE(history.calculate(QStringLiteral("ans+1")).id, quint64(5));
        QCOMPARE(CalculationExport::serialize(snapshot, markdown
            ? CalculationExport::Format::Markdown : CalculationExport::Format::Text), bytes);
    }
    void exportKeepsUnicodeAndMarkdownLiteral_data()
    {
        QTest::addColumn<bool>("markdown");
        QTest::newRow("txt") << false;
        QTest::newRow("markdown") << true;
    }
    void exportKeepsUnicodeAndMarkdownLiteral()
    {
        QFETCH(bool, markdown);
        CalculationHistory history;
        const QString expression = QStringLiteral("2×3 ÷ 4 − 1\n中文😀\n```\n# 标题 | [链接](x) <b>& \\\n````");
        auto entry = history.calculate(expression);
        entry.result.text = QStringLiteral("参数错误：中文😀\n`````\n<img src=x> & | * _ `");
        const QByteArray bytes = CalculationExport::serialize({entry}, markdown
            ? CalculationExport::Format::Markdown : CalculationExport::Format::Text);
        const QString text = QString::fromUtf8(bytes);
        QVERIFY(text.contains(expression));
        QVERIFY(text.contains(entry.result.text));
        QVERIFY(!text.contains(QChar::ReplacementCharacter));
        QCOMPARE(text.toUtf8(), bytes);
        QVERIFY(!bytes.startsWith(QByteArray::fromHex("efbbbf")));
        QVERIFY(!bytes.contains('\r'));
        if (markdown)
        {
            QVERIFY(text.contains(QStringLiteral("\n``````text\n") + expression));
            QVERIFY(text.endsWith(QStringLiteral("\n``````\n\n")));
            QCOMPARE(text.count(QStringLiteral("``````")), 2);
        }
        else QVERIFY(text.contains(QStringLiteral("[01]\n") + expression + QStringLiteral("\n无法计算：")));
    }
    void exportProtectsSessionAndLockFiles()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        for (const QString &name : {QStringLiteral("active.txt"), QStringLiteral("saved.CalcTabdd")})
        {
            const QString path = directory.filePath(name);
            const QString lock = path + QStringLiteral(".lock");
            CalculationSession session;
            session.history.calculate(QStringLiteral("6*7"));
            {
                CalculationSessionFile owner;
                QVERIFY(owner.create(path, session).isEmpty());
                const auto saved = savedSessionBytes(path);
                const auto locked = savedSessionBytes(lock);
                QVERIFY(!CalculationExport::writeFile(directory.filePath(QStringLiteral("./") + name), "TXT").isEmpty());
                QVERIFY(!CalculationExport::writeFile(lock, "TXT").isEmpty());
                QCOMPARE(savedSessionBytes(path), saved);
                QCOMPARE(savedSessionBytes(lock), locked);
                QVERIFY(owner.save(session).isEmpty());
            }
            if (name.endsWith(QStringLiteral(".txt")))
                QVERIFY(CalculationExport::writeFile(path, "TXT").isEmpty());
            else
                QVERIFY(!CalculationExport::writeFile(path, "TXT").isEmpty());
        }
    }
    void exportWritesUtf8AndReplacesCompleteFile()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("计算记录 测试.txt"));
        QFile original(path);
        QVERIFY(original.open(QIODevice::WriteOnly));
        QCOMPARE(original.write(QByteArray(2048, 'x')), qint64(2048));
        original.close();
        CalculationHistory history;
        history.calculate(QStringLiteral("1+中"));
        const QByteArray bytes = CalculationExport::serialize(history.records(), CalculationExport::Format::Text);
        const QString error = CalculationExport::writeFile(path, bytes);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY(original.open(QIODevice::ReadOnly));
        QCOMPARE(original.readAll(), bytes);
        original.close();
        QCOMPARE(QDir(directory.path()).entryList(QDir::Files | QDir::Hidden), QStringList{QFileInfo(path).fileName()});
    }
    void exportFailurePreservesFilesAndCanRetry()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString oldPath = directory.filePath(QStringLiteral("原记录.txt"));
        QFile old(oldPath);
        QVERIFY(old.open(QIODevice::WriteOnly));
        const QByteArray original("previous saved calculation");
        QCOMPARE(old.write(original), qint64(original.size()));
        old.close();
        const QByteArray bytes("new export\n");
        QVERIFY(!CalculationExport::writeFile(oldPath + QStringLiteral("/cannot-create.txt"), bytes).isEmpty());
        QVERIFY(!CalculationExport::writeFile(directory.filePath(QStringLiteral("missing/result.txt")), bytes).isEmpty());
        QVERIFY(!CalculationExport::writeFile(directory.path(), bytes).isEmpty());
        QVERIFY(old.open(QIODevice::ReadOnly));
        QCOMPARE(old.readAll(), original);
        old.close();
        QCOMPARE(QDir(directory.path()).entryList(QDir::Files | QDir::Hidden), QStringList{QFileInfo(oldPath).fileName()});
        const QString error = CalculationExport::writeFile(oldPath, bytes);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY(old.open(QIODevice::ReadOnly));
        QCOMPARE(old.readAll(), bytes);
    }
    void clearingHistoryResetsSessionAndPreservesOtherHistories()
    {
        CalculationHistory history;
        CalculationHistory other;
        other.calculate(QStringLiteral("100"));
        const auto first = history.calculate(QStringLiteral("6*7"));
        history.calculate(QStringLiteral("1/0"));
        const auto snapshot = history.records();
        history.clear();
        QCOMPARE(history.count(), 0);
        QVERIFY(history.records().isEmpty());
        QVERIFY(!history.record(first.id));
        QVERIFY(!history.record(2));
        QCOMPARE(bits(history.answer()), bits(0.0));
        QCOMPARE(snapshot.size(), 2);
        QCOMPARE(asDouble(snapshot.first().result.value), 42.0);
        QCOMPARE(other.count(), 1);
        QCOMPARE(asDouble(other.answer()), 100.0);
        const auto next = history.calculate(QStringLiteral("ans+1"));
        QCOMPARE(next.id, quint64(1));
        QCOMPARE(asDouble(next.answerBefore), 0.0);
        QCOMPARE(asDouble(next.result.value), 1.0);
        QVERIFY(!history.record(2));
        history.clear();
        history.clear();
        const auto error = history.calculate(QStringLiteral("1+"));
        QCOMPARE(error.id, quint64(1));
        QVERIFY(!error.result.ok);
        QCOMPARE(asDouble(history.answer()), 0.0);
        history.clear();
        QCOMPARE(asDouble(history.calculate(QStringLiteral("ans")).result.value), 0.0);
        history.calculate(QStringLiteral("-0"));
        QCOMPARE(history.answer(), decimalNumber(QStringLiteral("-0")));
        history.clear();
        QCOMPARE(bits(history.answer()), bits(0.0));
        QCOMPARE(asDouble(other.calculate(QStringLiteral("ans+1")).result.value), 101.0);
    }
    void historyPreservesSuccessFailureAndAnswer()
    {
        CalculationHistory history;
        QVERIFY(history.records().isEmpty());
        QCOMPARE(history.count(), 0);
        QCOMPARE(history.answer(), NumericValue());
        QVERIFY(!history.record(0));
        QVERIFY(!history.record(1));
        const auto first = history.calculate(QStringLiteral("6*7"));
        const auto error = history.calculate(QStringLiteral("12/(3-3)"));
        const auto next = history.calculate(QStringLiteral("ans+1"));
        QCOMPARE(history.count(), 3);
        QCOMPARE(first.id, quint64(1));
        QCOMPARE(first.expression, QStringLiteral("6*7"));
        QVERIFY(first.result.ok);
        QCOMPARE(asDouble(first.result.value), 42.0);
        QCOMPARE(first.result.text, QStringLiteral("42"));
        QCOMPARE(first.result.errorPosition, -1);
        QCOMPARE(asDouble(first.answerBefore), 0.0);
        QCOMPARE(error.id, quint64(2));
        QCOMPARE(error.expression, QStringLiteral("12/(3-3)"));
        QVERIFY(!error.result.ok);
        QCOMPARE(error.result.text, QStringLiteral("除数不能为 0"));
        QCOMPARE(error.result.errorPosition, 3);
        QCOMPARE(error.result.errorLength, 5);
        QCOMPARE(error.result.error, CalculationError::DivisionByZero);
        QCOMPARE(asDouble(error.answerBefore), 42.0);
        QCOMPARE(next.id, quint64(3));
        QCOMPARE(asDouble(next.answerBefore), 42.0);
        QVERIFY(next.result.ok);
        QCOMPARE(asDouble(next.result.value), 43.0);
        QCOMPARE(asDouble(history.answer()), 43.0);
        for (int index = 0; index < history.count(); ++index)
        {
            const auto &entry = history.records().at(index);
            QCOMPARE(entry.id, quint64(index + 1));
            const auto *byId = history.record(entry.id);
            QVERIFY(byId);
            QCOMPARE(byId->expression, entry.expression);
            QCOMPARE(byId->result.ok, entry.result.ok);
            QCOMPARE(byId->result.text, entry.result.text);
            QCOMPARE(byId->result.errorPosition, entry.result.errorPosition);
            QCOMPARE(byId->result.errorLength, entry.result.errorLength);
            QCOMPARE(byId->result.error, entry.result.error);
            QCOMPARE(byId->answerBefore, entry.answerBefore);
        }
        QVERIFY(!history.record(0));
        QVERIFY(!history.record(4));
        QVERIFY(!history.record(quint64(-1)));
    }
    void historyPreservesSubmittedFormulaAndErrors()
    {
        CalculationHistory history;
        const QString expression = QStringLiteral("  2 × 3 ÷ 2 − 1\n");
        const auto first = history.calculate(expression);
        QCOMPARE(first.expression, expression);
        QCOMPARE(asDouble(first.result.value), 2.0);
        for (const auto &formula : {QStringLiteral("1+"), QStringLiteral("sqrt(-1)"),
                                   QStringLiteral("1+中"), QStringLiteral("1e1000")})
        {
            const auto entry = history.calculate(formula);
            const auto expected = ExpressionEngine::evaluate(formula, decimalNumber(QStringLiteral("2")));
            QVERIFY(!entry.result.ok);
            QCOMPARE(entry.expression, formula);
            QCOMPARE(entry.result.text, expected.text);
            QCOMPARE(entry.result.errorPosition, expected.errorPosition);
            QCOMPARE(asDouble(entry.answerBefore), 2.0);
            QCOMPARE(asDouble(history.answer()), 2.0);
        }
    }
    void historyIdsAndSnapshotsSurviveGrowth()
    {
        CalculationHistory history;
        const auto first = history.calculate(QStringLiteral("ans+1"));
        const auto failed = history.calculate(QStringLiteral("1+"));
        const auto snapshot = history.records();
        for (int index = 0; index < 512; ++index)
        {
            const auto entry = history.calculate(QStringLiteral("ans+1"));
            QCOMPARE(entry.id, quint64(index + 3));
            QCOMPARE(asDouble(entry.answerBefore), double(index + 1));
            QCOMPARE(asDouble(entry.result.value), double(index + 2));
        }
        QCOMPARE(history.count(), 514);
        QCOMPARE(snapshot.size(), 2);
        QCOMPARE(asDouble(first.result.value), 1.0);
        QCOMPARE(asDouble(history.record(first.id)->result.value), 1.0);
        QCOMPARE(history.record(failed.id)->result.text, failed.result.text);
        QCOMPARE(asDouble(history.record(failed.id)->answerBefore), 1.0);
        for (int index = 0; index < history.count(); ++index)
            QCOMPARE(history.records().at(index).id, quint64(index + 1));
    }
    void historiesAreIndependent()
    {
        CalculationHistory second;
        {
            CalculationHistory first;
            first.calculate(QStringLiteral("123"));
            first.calculate(QStringLiteral("1/0"));
            const auto entry = second.calculate(QStringLiteral("ans+1"));
            QCOMPARE(entry.id, quint64(1));
            QCOMPARE(asDouble(entry.answerBefore), 0.0);
            QCOMPARE(asDouble(entry.result.value), 1.0);
            QCOMPARE(first.count(), 2);
            QCOMPARE(asDouble(first.answer()), 123.0);
        }
        QCOMPARE(second.count(), 1);
        QCOMPARE(asDouble(second.answer()), 1.0);
        CalculationHistory reopened;
        const auto entry = reopened.calculate(QStringLiteral("ans"));
        QCOMPARE(entry.id, quint64(1));
        QCOMPARE(asDouble(entry.result.value), 0.0);
        QCOMPARE(asDouble(second.calculate(QStringLiteral("ans+1")).result.value), 2.0);
    }
    void reusableValuesAcrossBinaryExponents()
    {
        // 遍历指数边界，再覆盖确定性随机位模式；逐位相等包括负零。
        std::mt19937_64 random(0xCA1C7ABD);
        for (int index = 0; index < 6144; ++index)
        {
            const quint64 raw = index < 4096
                ? (quint64(index / 2) << 52) | (index % 2 ? Q_UINT64_C(0x000fffffffffffff) : 0)
                : random();
            double value;
            std::memcpy(&value, &raw, sizeof(value));
            if (!std::isfinite(value)) continue;
            CalculationRecord entry;
            entry.result.ok = true;
            entry.result.value = binaryNumber(value);
            const auto parsed = ExpressionEngine::evaluate(entry.valueText());
            QVERIFY2(parsed.ok, qPrintable(entry.valueText()));
            QCOMPARE(bits(parsed.value), raw);
        }
    }
    void recordCopyFormatsAndFixedValues()
    {
        CalculationHistory history;
        const auto first = history.calculate(QStringLiteral("0.1+0.2"));
        QCOMPARE(first.result.text, QStringLiteral("0.3"));
        QCOMPARE(first.valueText(), QStringLiteral("0.3"));
        QCOMPARE(first.calculationText(), QStringLiteral("0.1+0.2\n= 0.3"));
        const auto second = history.calculate(QStringLiteral("ans*2"));
        history.calculate(QStringLiteral("100"));
        QCOMPARE(history.record(second.id)->calculationText(), second.calculationText());
        const auto fixed = ExpressionEngine::evaluate(second.insertionText(), history.answer());
        QVERIFY(fixed.ok);
        QCOMPARE(bits(fixed.value), bits(second.result.value));
        QCOMPARE(asDouble(history.answer()), 100.0);
        const auto error = history.calculate(QStringLiteral("1+中"));
        QVERIFY(!error.result.ok);
        QVERIFY(error.valueText().isEmpty());
        QVERIFY(error.insertionText().isEmpty());
        QCOMPARE(error.calculationText(), QStringLiteral("1+中\n无法计算：") + error.result.text);
        QCOMPARE(asDouble(history.answer()), 100.0);
        const auto negative = history.calculate(QStringLiteral("-2"));
        QCOMPARE(negative.valueText(), QStringLiteral("-2"));
        QCOMPARE(negative.insertionText(), QStringLiteral("(-2)"));
        QCOMPARE(asDouble(ExpressionEngine::evaluate(negative.insertionText() + QStringLiteral("^2")).value), 4.0);
    }
    void errors_data()
    {
        QTest::addColumn<QString>("formula");
        const QStringList cases = {QString(), QStringLiteral("2(3)"), QStringLiteral("1..2"), QStringLiteral("1e"),
            QStringLiteral("nan"), QStringLiteral("inf"), QStringLiteral("1e999*10"), QStringLiteral("2^1024"),
            QStringLiteral("<b>1</b>"), QStringLiteral("1,234"), QStringLiteral("１２+１"),
            QString(200, QLatin1Char('(')) + QStringLiteral("1") + QString(200, QLatin1Char(')')),
            QString(5000, QLatin1Char('1'))};
        int index = 0;
        for (const auto &text : cases) QTest::newRow(qPrintable(QString::number(index++))) << text;
    }
    void errors()
    {
        QFETCH(QString, formula);
        const auto result = ExpressionEngine::evaluate(formula);
        QVERIFY(!result.ok);
        QVERIFY(!result.text.isEmpty());
        QVERIFY(result.error != CalculationError::None);
        QVERIFY(result.errorPosition >= 0);
        QVERIFY(result.errorLength >= 0);
        QVERIFY(result.errorPosition + result.errorLength <= formula.size());
    }
    void diagnosticRanges_data()
    {
        QTest::addColumn<QString>("formula");
        QTest::addColumn<int>("kind");
        QTest::addColumn<int>("position");
        QTest::addColumn<int>("length");
        QTest::addColumn<QString>("message");
        const auto row = [](const char *name, const QString &text, CalculationError kind,
                            int position, int length, const QString &message) {
            QTest::newRow(name) << text << int(kind) << position << length << message;
        };
        row("missing-parenthesis", QStringLiteral("(2+3"), CalculationError::Syntax, 4, 0, QStringLiteral("缺少右括号"));
        row("missing-function-parenthesis", QStringLiteral("sqrt(9"), CalculationError::Syntax, 6, 0, QStringLiteral("缺少右括号"));
        row("nested-parenthesis", QStringLiteral("max(1, sqrt(4)"), CalculationError::Syntax, 14, 0, QStringLiteral("缺少右括号"));
        row("extra-parenthesis", QStringLiteral("2+3)"), CalculationError::Syntax, 3, 1, QStringLiteral("多余字符"));
        row("missing-left-parenthesis", QStringLiteral("sqrt 9"), CalculationError::Syntax, 5, 1, QStringLiteral("缺少左括号"));
        row("missing-value", QStringLiteral("1+"), CalculationError::Syntax, 2, 0, QStringLiteral("需要数字"));
        row("illegal-character", QStringLiteral("2+$3"), CalculationError::Syntax, 2, 1, QStringLiteral("需要数字"));
        row("surrogate-pair", QStringLiteral("2+😀"), CalculationError::Syntax, 2, 2, QStringLiteral("需要数字"));
        row("whitespace-and-unicode-operator", QStringLiteral(" \n 2 × $3  "), CalculationError::Syntax, 7, 1, QStringLiteral("需要数字"));
        row("unknown-constant", QStringLiteral("1+未知"), CalculationError::UnknownName, 2, 2, QStringLiteral("未知函数或常量"));
        row("unknown-empty-function", QStringLiteral("what()"), CalculationError::UnknownName, 0, 4, QStringLiteral("未知函数或常量"));
        row("unknown-multiple-arguments", QStringLiteral("what(1,2,3)"), CalculationError::UnknownName, 0, 4, QStringLiteral("未知函数或常量"));
        row("decimal-without-digits", QStringLiteral("1+."), CalculationError::Syntax, 2, 1, QStringLiteral("需要数字"));
        row("missing-exponent", QStringLiteral("1e+"), CalculationError::Syntax, 1, 2, QStringLiteral("缺少指数"));
        row("empty-arguments", QStringLiteral("sqrt()"), CalculationError::ArgumentCount, 5, 1, QStringLiteral("需要 1 个参数"));
        row("too-few-arguments", QStringLiteral("min(1)"), CalculationError::ArgumentCount, 5, 1, QStringLiteral("参数"));
        row("too-many-arguments", QStringLiteral("sqrt(1,2)"), CalculationError::ArgumentCount, 7, 1, QStringLiteral("参数过多"));
        row("third-argument", QStringLiteral("pow(1,2,3)"), CalculationError::ArgumentCount, 8, 1, QStringLiteral("参数过多"));
        row("missing-first-argument", QStringLiteral("pow(,2)"), CalculationError::ArgumentCount, 4, 1, QStringLiteral("缺少第 1 个参数"));
        row("missing-last-argument", QStringLiteral("pow(2, )"), CalculationError::ArgumentCount, 7, 1, QStringLiteral("缺少第 2 个参数"));
        row("incomplete-argument", QStringLiteral("max(2, "), CalculationError::ArgumentCount, 7, 0, QStringLiteral("缺少第 2 个参数"));
        row("division", QStringLiteral("12/(3-3)"), CalculationError::DivisionByZero, 3, 5, QStringLiteral("除数不能为 0"));
        row("spaced-division", QStringLiteral("1 ÷ (2 − 2)   + 4"), CalculationError::DivisionByZero, 4, 7, QStringLiteral("除数不能为 0"));
        row("remainder-zero", QStringLiteral("2 % -0"), CalculationError::DivisionByZero, 4, 2, QStringLiteral("取余的除数"));
        row("ln-zero", QStringLiteral("ln(0)"), CalculationError::Domain, 3, 1, QStringLiteral("参数必须大于 0"));
        row("ln-negative-zero", QStringLiteral("LN(-0)"), CalculationError::Domain, 3, 2, QStringLiteral("参数必须大于 0"));
        row("log-negative", QStringLiteral("log(-2)"), CalculationError::Domain, 4, 2, QStringLiteral("参数必须大于 0"));
        row("nested-domain", QStringLiteral("1+ln( 2-2 )"), CalculationError::Domain, 6, 3, QStringLiteral("没有实数对数"));
        row("sqrt-negative", QStringLiteral("sqrt(-1)"), CalculationError::Domain, 5, 2, QStringLiteral("大于或等于 0"));
        row("power-domain", QStringLiteral("(-8)^(1/3)"), CalculationError::Domain, 5, 5, QStringLiteral("指数必须为整数"));
        row("pow-domain", QStringLiteral("pow(-8,1/3)"), CalculationError::Domain, 7, 3, QStringLiteral("指数必须为整数"));
        row("zero-negative-power", QStringLiteral("0^-1"), CalculationError::Domain, 2, 2, QStringLiteral("指数不能为负数"));
        row("zero-negative-pow", QStringLiteral("pow(0,-2)"), CalculationError::Domain, 6, 2, QStringLiteral("指数不能为负数"));
        row("literal-overflow", QStringLiteral("1e1000"), CalculationError::Overflow, 0, 6, QStringLiteral("字面量过大"));
        row("literal-underflow", QStringLiteral("1e-1000"), CalculationError::Underflow, 0, 7, QStringLiteral("字面量过小"));
        row("literal-near-zero", QStringLiteral("9e-1000"), CalculationError::Underflow, 0, 7, QStringLiteral("下溢"));
        row("arithmetic-overflow", QStringLiteral("1e999 * 10"), CalculationError::Overflow, 6, 1, QStringLiteral("上溢"));
        row("addition-overflow", QStringLiteral("9e999+1e999"), CalculationError::Overflow, 5, 1, QStringLiteral("上溢"));
        row("power-overflow", QStringLiteral("2^1024"), CalculationError::Limit, 1, 1, QStringLiteral("精度超限"));
        row("function-overflow", QStringLiteral("1+exp(1000)"), CalculationError::Overflow, 2, 3, QStringLiteral("上溢"));
        row("input-limit", QString(4097, QLatin1Char('1')), CalculationError::Limit, 4096, 1, QStringLiteral("公式过长"));
        row("surrogate-at-limit", QString(4095, QLatin1Char('1')) + QStringLiteral("😀"), CalculationError::Limit, 4095, 2, QStringLiteral("公式过长"));
        row("nesting-limit", QString(129, QLatin1Char('-')) + QLatin1Char('1'), CalculationError::Limit, 128, 1, QStringLiteral("嵌套过深"));
    }
    void diagnosticRanges()
    {
        QFETCH(QString, formula);
        QFETCH(int, kind);
        QFETCH(int, position);
        QFETCH(int, length);
        QFETCH(QString, message);
        CalculationHistory history;
        history.calculate(QStringLiteral("42"));
        const auto entry = history.calculate(formula);
        QVERIFY(!entry.result.ok);
        QCOMPARE(int(entry.result.error), kind);
        QCOMPARE(entry.result.errorPosition, position);
        QCOMPARE(entry.result.errorLength, length);
        QVERIFY2(entry.result.text.contains(message), qPrintable(entry.result.text));
        QCOMPARE(entry.expression, formula);
        QCOMPARE(asDouble(history.answer()), 42.0);
        QCOMPARE(asDouble(entry.answerBefore), 42.0);
        const auto next = history.calculate(QStringLiteral("ans+1"));
        QCOMPARE(asDouble(next.result.value), 43.0);
        QCOMPARE(next.result.error, CalculationError::None);
        QCOMPARE(next.result.errorPosition, -1);
        QCOMPARE(next.result.errorLength, 0);
        QCOMPARE(history.record(entry.id)->result.errorLength, length);
        // 失败不能把负零 ans 的符号改成正零。
        history.calculate(QStringLiteral("-0"));
        history.calculate(formula);
        QCOMPARE(bits(history.answer()), bits(-0.0));
    }
    void numericBoundaries_data()
    {
        QTest::addColumn<QString>("formula");
        QTest::addColumn<QString>("expected");
        const QVector<QPair<QString, QString>> cases = {
            {"9007199254740991", "9007199254740991"}, {"9007199254740993", "9007199254740993"},
            {"9007199254740994-9007199254740992", "2"}, {"(2^53+1)-2^53", "1"},
            {"-9007199254740993", "-9007199254740993"}, {"(1e16+1)-1e16", "1"},
            {"(1e16-1e16)+1", "1"}, {"(0.1+0.2)-0.3", "0"},
            {"5.5%2", "1.5"}, {"-5.5%2", "-1.5"}, {"5.5%-2", "1.5"}, {"-5.5%-2", "-1.5"},
            {"-4%2", "-0"}, {"0.3%0.1", "0"}, {"round(1.005*100)/100", "1.01"},
            {"1e-200*1e-200", "1e-400"}, {"-1e-200*1e-200", "-1e-400"},
            {"2.2250738585072014e-308/2", "1.1125369292536007e-308"},
            {"4.9406564584124654e-324", "4.9406564584124654e-324"},
            {"4.9406564584124654e-324/2", "2.4703282292062327e-324"},
            {"-4.9406564584124654e-324/2", "-2.4703282292062327e-324"},
            {"0^0", "1"}, {"pow(0,0)", "1"}, {"(-2)^-3", "-0.125"}, {"sqrt(-0)", "-0"},
            {"1e999", "1e+999"}, {"1e-999", "1e-999"}
        };
        for (const auto &entry : cases) QTest::newRow(qPrintable(entry.first)) << entry.first << entry.second;
    }
    void numericBoundaries()
    {
        QFETCH(QString, formula);
        QFETCH(QString, expected);
        CalculationHistory history;
        const auto entry = history.calculate(formula);
        QVERIFY2(entry.result.ok, qPrintable(entry.result.text));
        const auto value = decimalNumber(expected);
        QCOMPARE(entry.result.value, value);
        QCOMPARE(history.answer(), value);
        QCOMPARE(entry.result.text, expected);
        const auto parsed = ExpressionEngine::evaluate(entry.valueText());
        const auto inserted = ExpressionEngine::evaluate(entry.insertionText());
        QVERIFY(parsed.ok && inserted.ok);
        QCOMPARE(parsed.value, value);
        QCOMPARE(inserted.value, value);
    }
    void advertisedCapabilitiesAreExecutable()
    {
        QSet<QString> functions, constants;
        for (const auto &entry : CalculationCatalog::entries())
        {
            if (!entry.isCompletion()) continue;
            QString formula = entry.name;
            if (entry.kind == CalculationCatalog::Kind::Function)
            {
                QVERIFY(!functions.contains(entry.name));
                functions.insert(entry.name);
                formula += entry.insertion().contains(QLatin1Char(',')) ? QStringLiteral("(2,3)") : QStringLiteral("(1)");
            }
            else constants.insert(entry.name);
            const auto result = ExpressionEngine::evaluate(formula, decimalNumber(QStringLiteral("42")));
            QVERIFY2(result.ok, qPrintable(formula + QStringLiteral(": ") + result.text));
        }
        QCOMPARE(functions.size(), 27);
        QCOMPARE(constants, QSet<QString>({QStringLiteral("pi"), QStringLiteral("e"), QStringLiteral("ans")}));
    }
    void advertisedProgrammerCapabilitiesAreExecutable()
    {
        const QMap<QString, QPair<QString, QString>> examples = {
            {QStringLiteral("ans"), {QStringLiteral("ans+1"), QStringLiteral("43")}},
            {QStringLiteral("~"), {QStringLiteral("~0x0F"), QStringLiteral("-16")}},
            {QStringLiteral("&"), {QStringLiteral("0x12 & 0x0F"), QStringLiteral("2")}},
            {QStringLiteral("|"), {QStringLiteral("0x10 | 0x03"), QStringLiteral("19")}},
            {QStringLiteral("^"), {QStringLiteral("2^3"), QStringLiteral("1")}},
            {QStringLiteral("<<"), {QStringLiteral("64<<1"), QStringLiteral("-128")}},
            {QStringLiteral(">>"), {QStringLiteral("0x80>>1"), QStringLiteral("-64")}},
            {QStringLiteral(">>>"), {QStringLiteral("0x80>>>1"), QStringLiteral("64")}}
        };
        const auto answer = ProgrammerEngine::evaluate(QStringLiteral("42"), {8, true}).value;
        QSet<QString> advertised;
        for (const auto &entry : CalculationCatalog::entries(true))
        {
            if (!entry.isCompletion()) continue;
            QVERIFY(!advertised.contains(entry.name));
            advertised.insert(entry.name);
            QVERIFY2(examples.contains(entry.name), qPrintable(entry.name));
            const auto example = examples.value(entry.name);
            const auto result = ProgrammerEngine::evaluate(example.first, {8, true}, answer);
            QVERIFY2(result.ok, qPrintable(example.first + QStringLiteral(": ") + result.text));
            QCOMPARE(result.value.text(), example.second);
            QCOMPARE(result.value.sources(), entry.name == QStringLiteral("<<") ? uint(ProgrammerValue::Wrap8) : 0u);
        }
        QCOMPARE(advertised.size(), examples.size());
        // 帮助中的两种 ^ 语义分别从实际求值入口验证。
        QCOMPARE(ExpressionEngine::evaluate(QStringLiteral("2^3")).value.text(), QStringLiteral("8"));
        QString error;
        CalculationHistory history;
        const auto custom = history.calculateCustom(QStringLiteral("A=x^3"), QStringLiteral("x=2"), error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY(custom.result.ok);
        QCOMPARE(custom.result.value.text(), QStringLiteral("8"));
    }
    void fullwidthPunctuationAndApproximateErrorWording()
    {
        struct Case { bool programmer; QString input; int pos; int len; QString text; };
        const QVector<Case> cases = {
            {false, QStringLiteral("（1+2）"), 0, 1, QStringLiteral("英文左括号")},
            {false, QStringLiteral("(1+2）"), 4, 1, QStringLiteral("英文右括号")},
            {false, QStringLiteral("1+2）"), 3, 1, QStringLiteral("英文右括号")},
            {false, QStringLiteral("sin（1）"), 3, 1, QStringLiteral("英文左括号")},
            {false, QStringLiteral("pow(2，3)"), 5, 1, QStringLiteral("英文逗号")},
            {false, QStringLiteral("pow(2、3)"), 5, 1, QStringLiteral("英文逗号")},
            {false, QStringLiteral("1，2"), 1, 1, QStringLiteral("英文逗号")},
            {true, QStringLiteral("（0xFF）"), 0, 1, QStringLiteral("英文左括号")},
            {true, QStringLiteral("(1+2）"), 4, 1, QStringLiteral("英文右括号")},
            {true, QStringLiteral("1+2）"), 3, 1, QStringLiteral("英文右括号")},
            {true, QStringLiteral("1，2"), 1, 1, QStringLiteral("全角标点")}
        };
        for (const auto &c : cases)
        {
            if (c.programmer)
            {
                const auto r = ProgrammerEngine::evaluate(c.input, {32, false});
                QVERIFY(!r.ok);
                QCOMPARE(r.error, CalculationError::Syntax);
                QCOMPARE(r.errorPosition, c.pos);
                QCOMPARE(r.errorLength, c.len);
                QVERIFY2(r.text.contains(c.text), qPrintable(r.text));
            }
            else
            {
                const auto r = ExpressionEngine::evaluate(c.input);
                QVERIFY(!r.ok);
                QCOMPARE(r.error, CalculationError::Syntax);
                QCOMPARE(r.errorPosition, c.pos);
                QCOMPARE(r.errorLength, c.len);
                QVERIFY2(r.text.contains(c.text), qPrintable(r.text));
            }
        }
        const auto overflow = ExpressionEngine::evaluate(QStringLiteral("ln(1e400)"));
        QVERIFY(!overflow.ok);
        QVERIFY(!overflow.text.contains(QStringLiteral("double"), Qt::CaseInsensitive));
        QVERIFY(overflow.text.contains(QStringLiteral("近似计算")));
        const auto underflow = ExpressionEngine::evaluate(QStringLiteral("sin(1e-400)"));
        QVERIFY(!underflow.ok);
        QVERIFY(!underflow.text.contains(QStringLiteral("double"), Qt::CaseInsensitive));
        QVERIFY(underflow.text.contains(QStringLiteral("近似计算")));
    }
    void customFormulaParameterErrorPositions()
    {
        CustomFormula formula;
        QVERIFY(CustomFormula::parse(QStringLiteral("A=x+y"), formula).isEmpty());
        QString out;
        int pos = -1, len = 0;
        QString err = formula.substitute(QStringLiteral("x=1\ny=abc"), out, &pos, &len);
        QVERIFY(err.contains(QStringLiteral("数字值")));
        QCOMPARE(pos, 6);
        QCOMPARE(len, 3);

        err = formula.substitute(QStringLiteral("x=\ny=2"), out, &pos, &len);
        QVERIFY(err.contains(QStringLiteral("数字值")));
        QCOMPARE(pos, 2);
        QCOMPARE(len, 0);

        err = formula.substitute(QStringLiteral("x=1 y=2"), out, &pos, &len);
        QVERIFY(err.contains(QStringLiteral("每行只能填写一个参数")));
        QCOMPARE(pos, 0);
        QCOMPARE(len, 7);

        err = formula.substitute(QStringLiteral("x=1\nz=2"), out, &pos, &len);
        QVERIFY(err.contains(QStringLiteral("未知参数")));
        QCOMPARE(pos, 4);
        QCOMPARE(len, 3);

        err = formula.substitute(QStringLiteral("x=1\nx=2\ny=3"), out, &pos, &len);
        QVERIFY(err.contains(QStringLiteral("参数重复")));
        QCOMPARE(pos, 4);
        QCOMPARE(len, 3);

        err = formula.substitute(QStringLiteral("x=1\ny=1e1000"), out, &pos, &len);
        QVERIFY(err.contains(QStringLiteral("参数 y")));
        QCOMPARE(pos, 6);
        QCOMPARE(len, 6);

        err = formula.substitute(QStringLiteral("x=1"), out, &pos, &len);
        QVERIFY(err.contains(QStringLiteral("缺少参数：y")));
        QVERIFY(err.contains(QStringLiteral("y=数字")));
        QCOMPARE(pos, -1);
    }
    void catalogSubstringAndProgrammerKeywords()
    {
        const auto matchNames = [](const QString &query, bool programmer) {
            QStringList names;
            for (const auto &entry : CalculationCatalog::entries(programmer))
                if (entry.isCompletion() && entry.matches(query, true))
                    names.append(entry.name);
            return names;
        };
        const QStringList sinMatches = matchNames(QStringLiteral("sin"), false);
        QVERIFY(sinMatches.contains(QStringLiteral("sin")));
        QVERIFY(sinMatches.contains(QStringLiteral("asin")));
        const QStringList tanMatches = matchNames(QStringLiteral("tan"), false);
        QVERIFY(tanMatches.contains(QStringLiteral("tan")));
        QVERIFY(tanMatches.contains(QStringLiteral("atan")));
        QVERIFY(tanMatches.contains(QStringLiteral("atan2")));
        // 单字符不启用子串包含匹配，避免 @p 匹配到 exp/hypot。
        QCOMPARE(matchNames(QStringLiteral("p"), false), QStringList({QStringLiteral("pow"), QStringLiteral("pi")}));
        QVERIFY(matchNames(QStringLiteral("not"), true).contains(QStringLiteral("~")));
        QVERIFY(matchNames(QStringLiteral("非"), true).contains(QStringLiteral("~")));
        QVERIFY(matchNames(QStringLiteral("shl"), true).contains(QStringLiteral("<<")));
        QVERIFY(matchNames(QStringLiteral("sar"), true).contains(QStringLiteral(">>")));
        QVERIFY(matchNames(QStringLiteral("lsr"), true).contains(QStringLiteral(">>>")));
        QVERIFY(matchNames(QStringLiteral("ushr"), true).contains(QStringLiteral(">>>")));
    }
    void appendSessionHistoryMatchesFullEncoding()
    {
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("append.calctabdd"));
        CalculationSession session;
        {
            CalculationSessionFile file;
            QVERIFY(file.create(path, session).isEmpty());
            session.history.calculate(QStringLiteral("-0"));
            QVERIFY(file.save(session).isEmpty());
            QCOMPARE(savedSessionBytes(path), SessionFormat::encode(session));
            QVERIFY(session.history.records().isDetached()); // 文件缓存不能强制下一次追加复制整个 QVector。
            for (int i = 0; i < 12; ++i)
            {
                session.history.calculate(QStringLiteral("ans+1/3"));
                session.history.calculateProgrammer(QStringLiteral("0xFF+1"), {8, false});
                QString error;
                session.history.calculateCustom(QStringLiteral("S=x+ans"), QStringLiteral("x=-2"), error);
                QVERIFY(error.isEmpty());
                session.history.calculate(QStringLiteral("引号\"\n    \"records\": [\n    ]"));
                session.history.calculateProgrammer(QStringLiteral("1/0"), {16, true});
                QVERIFY(file.save(session).isEmpty());
                QCOMPARE(savedSessionBytes(path), SessionFormat::encode(session));
                QVERIFY(session.history.records().isDetached());
            }
        }
        CalculationSessionFile file;
        QVERIFY(file.load(path, session).isEmpty());
        session.history.calculate(QStringLiteral("ans+2"));
        QVERIFY(file.save(session).isEmpty());
        QCOMPARE(savedSessionBytes(path), SessionFormat::encode(session));
        // 保存的分支已销毁，原分支以相同编号和数值、不同公式继续追加。
        {
            CalculationSession branch = session;
            branch.history.calculate(QStringLiteral("6*7"));
            QVERIFY(file.save(branch).isEmpty());
            QCOMPARE(savedSessionBytes(path), SessionFormat::encode(branch));
        }
        session.history.calculate(QStringLiteral("42"));
        session.history.calculate(QStringLiteral("ans+1"));
        QVERIFY(file.save(session).isEmpty());
        QCOMPARE(savedSessionBytes(path), SessionFormat::encode(session));

        auto records = session.history.records();
        records[0].expression = QStringLiteral("0*-1");
        QVERIFY(session.history.restoreRecords(records));
        session.history.calculate(QStringLiteral("1"));
        QVERIFY(file.save(session).isEmpty());
        QCOMPARE(savedSessionBytes(path), SessionFormat::encode(session));
        session.history.clear();
        for (int i = 0; i < records.size() + 2; ++i) session.history.calculate(QString::number(i));
        QVERIFY(file.save(session).isEmpty());
        QCOMPARE(savedSessionBytes(path), SessionFormat::encode(session));
    }
    void rejectedAppendKeepsPreviousSnapshot()
    {
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("retry-append.calctabdd"));
        CalculationSession session;
        session.history.calculate(QStringLiteral("42"));
        CalculationSessionFile file;
        QVERIFY(file.create(path, session).isEmpty());
        const auto original = savedSessionBytes(path);
        session.history.calculate(QStringLiteral("ans+1"));
        session.input.position = 1;
        QVERIFY(!file.save(session).isEmpty());
        QVERIFY(!file.capacityExceeded());
        QCOMPARE(savedSessionBytes(path), original);
        session.input = {};
        QFile external(path);
        QVERIFY(external.open(QIODevice::WriteOnly));
        QCOMPARE(external.write("edited"), qint64(6));
        external.close();
        QVERIFY(!file.save(session).isEmpty());
        QVERIFY(!file.capacityExceeded());
        QCOMPARE(savedSessionBytes(path), QByteArray("edited"));
        QVERIFY(external.open(QIODevice::WriteOnly));
        QCOMPARE(external.write(original), qint64(original.size()));
        external.close();
        session.history.calculate(QStringLiteral("ans+1"));
        QVERIFY(file.save(session).isEmpty());
        const auto valid = SessionFormat::encode(session);
        QCOMPARE(savedSessionBytes(path), valid);
        session.history.calculate(QString());
        session.history.calculate(QStringLiteral("42"));
        QVERIFY(!file.save(session).isEmpty());
        QVERIFY(!file.capacityExceeded());
        QCOMPARE(savedSessionBytes(path), valid);
        // 赋值替换无效历史后可再次保存。即使记录数和末次结果相同也要更新前缀。
        CalculationSession other;
        for (int i = 0; i < 3; ++i) other.history.calculate(QStringLiteral("44"));
        session = other;
        QVERIFY(file.save(session).isEmpty());
        QCOMPARE(savedSessionBytes(path), SessionFormat::encode(session));
        other = {};
        session.history.calculateProgrammer(QStringLiteral("1"), {7, false});
        QVERIFY(!file.save(session).isEmpty());
        QVERIFY(!file.capacityExceeded());
    }
    void sessionCapacityReportsOnlyWriteLimits()
    {
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("capacity.calctabdd"));
        CalculationSession session;
        for (int i = 0; i <= SessionFormat::maximumRecords; ++i) session.history.calculate(QStringLiteral("1"));
        CalculationSessionFile file;
        QVERIFY(!file.create(path, session).isEmpty());
        QVERIFY(file.capacityExceeded());
        QVERIFY(!QFileInfo::exists(path));
        QVERIFY(!file.load(path, session).isEmpty());
        QVERIFY(!file.capacityExceeded());
        session.history.clear();
        session.history.calculate(QStringLiteral("2"));
        QVERIFY(file.create(path, session).isEmpty());
        QVERIFY(!file.capacityExceeded());
        session.history.calculate(QStringLiteral("3"));
        const int available = SessionFormat::maximumBytes - SessionFormat::encode(session).size();
        session.input.text = QString(available + 1, QLatin1Char('a'));
        QVERIFY(!file.save(session).isEmpty());
        QVERIFY(file.capacityExceeded());
        session.input.text.chop(1);
        QVERIFY(file.save(session).isEmpty());
        QVERIFY(!file.capacityExceeded());
        QCOMPARE(savedSessionBytes(path).size(), SessionFormat::maximumBytes);
    }
};
int main(int argc, char **argv)
{
    // 独立子进程持有真实文件锁；同时验证普通退出和进程崩溃后的快照恢复。
    if (argc == 3 && QByteArray(argv[1]) == QByteArray("--hold-session"))
    {
        QCoreApplication app(argc, argv);
        CalculationSession session;
        session.history.calculate(QStringLiteral("42"));
        session.history.calculate(QStringLiteral("1/0"));
        session.history.calculateProgrammer(QStringLiteral("0xFFFFFFFFFFFFFFFF"), {64, false});
        session.history.calculateProgrammer(QStringLiteral("1/0"), {8, true});
        session.input = {QStringLiteral("跨进程草稿😀"), 2, 0};
        session.programmerInput = {QStringLiteral("ans+1"), 4, 2, {}, {}, true, {16, true}};
        CalculationSessionFile file;
        if (!file.create(QString::fromLocal8Bit(argv[2]), session).isEmpty()) return 2;
        std::fputs("LOCKED\n", stdout);
        std::fflush(stdout);
        char buffer[16];
        return std::fgets(buffer, sizeof(buffer), stdin) ? 0 : 3;
    }
    QApplication app(argc, argv);
    EngineTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "engine_tests.moc"
