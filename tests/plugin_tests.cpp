#include "numeric_test_helpers.h"
#include "ndd_plugin_api.h"
#include "calculation_session.h"
#include <Qsci/qsciscintilla.h>
#include <plugin.h>
#include <QApplication>
#include <QAbstractItemView>
#include <QCompleter>
#include <QComboBox>
#include <QDialog>
#include <QFileDialog>
#include <QFile>
#include <QDir>
#include <QImage>
#include <QTemporaryDir>
#include <QLineEdit>
#include <QInputMethodEvent>
#include <QToolButton>
#include <QTextBrowser>
#include <QClipboard>
#include <QLabel>
#include <QLibrary>
#include <QMainWindow>
#include <QDialogButtonBox>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QStatusBar>
#include <QTabWidget>
#include <QTabBar>
#include <QToolBar>
#include <QContextMenuEvent>
#include <QTranslator>
#include <QtTest>
#include <cstddef>
#include <type_traits>

static_assert(sizeof(NddProcData) == sizeof(NDD_PROC_DATA), "Host plugin ABI size mismatch");
#define ABI_FIELD(ours, host) static_assert(offsetof(NddProcData, ours) == offsetof(NDD_PROC_DATA, host), "ABI field mismatch")
ABI_FIELD(pluginName, m_strPlugName);
ABI_FIELD(filePath, m_strFilePath);
ABI_FIELD(comment, m_strComment);
ABI_FIELD(version, m_version);
ABI_FIELD(author, m_auther);
ABI_FIELD(menuType, m_menuType);
ABI_FIELD(rootMenu, m_rootMenu);
ABI_FIELD(action, m_pAction);

struct Host : QMainWindow
{
    QTabWidget *tabs;
    QMenu *plugins;
    QMenu *edit;
    QsciScintilla *ordinary;
    int hostEditCalls = 0;
    int creations = 0;
    bool failCreate = false;
    Host()
    {
        tabs = new QTabWidget(this);
        tabs->setObjectName(QStringLiteral("editTabWidget"));
        setCentralWidget(tabs);
        plugins = menuBar()->addMenu(QStringLiteral("CalcTabdd"));
        edit = menuBar()->addMenu(QStringLiteral("编辑"));
        for (const auto &name : {QStringLiteral("actioncopy"), QStringLiteral("actioncut"), QStringLiteral("actionpaste"), QStringLiteral("actionundo"), QStringLiteral("actionredo"), QStringLiteral("actionselect_All"), QStringLiteral("actionSave"), QStringLiteral("actionSave_as"), QStringLiteral("actionFind"), QStringLiteral("actionReplace")})
        {
            auto *action = edit->addAction(name);
            action->setObjectName(name);
            connect(action, &QAction::triggered, this, [this]() { ++hostEditCalls; });
        }
        findChild<QAction *>(QStringLiteral("actionSave"))->setShortcut(QKeySequence::Save);
        findChild<QAction *>(QStringLiteral("actioncopy"))->setShortcut(QKeySequence::Copy);
        ordinary = new QsciScintilla(tabs);
        ordinary->setText(QStringLiteral("普通文档，不得改动"));
        ordinary->setModified(false);
        tabs->addTab(ordinary, QStringLiteral("普通文档"));
        statusBar();
        resize(960, 740);
        show();
    }
    NddGetCurrentEditor getter()
    {
        return [this](QWidget *) { return qobject_cast<QsciScintilla *>(tabs->currentWidget()); };
    }
    NddHostCallback callback()
    {
        return [this](QWidget *window, int command, void *) {
            if (window != this || command != 1 || failCreate) return false;
            auto *editor = new QsciScintilla(tabs);
            editor->setModified(false);
            tabs->setCurrentIndex(tabs->addTab(editor, QStringLiteral("New %1").arg(++creations)));
            return true;
        };
    }
    QPlainTextEdit *input() { return findChild<QPlainTextEdit *>(QStringLiteral("formulaInput")); }
    QAction *openAction() { return findChild<QAction *>(QStringLiteral("calctabddOpen")); }
    QWidget *page() { return findChild<QWidget *>(QStringLiteral("calctabddPage")); }
    void closeCurrent()
    {
        auto *widget = tabs->currentWidget();
        tabs->removeTab(tabs->currentIndex());
        widget->deleteLater();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
};

class PluginTests : public QObject
{
    Q_OBJECT
    using Identify = bool (*)(NddProcData *);
    using Main = int (*)(QWidget *, const QString &, NddGetCurrentEditor, NddHostCallback, NddProcData *);
    QLibrary m_library;
    Identify m_identify = nullptr;
    Main m_main = nullptr;
    int initialize(Host &host)
    {
        NddProcData data;
        if (!m_identify(&data)) return -99;
        data.rootMenu = host.plugins;
        return m_main(&host, QStringLiteral(CALCTABDD_PLUGIN_PATH), host.getter(), host.callback(), &data);
    }
    bool selectSession(Host &host, const QString &path, bool restore)
    {
        host.page()->findChild<QAction *>(restore ? QStringLiteral("restoreSession") : QStringLiteral("saveSessionAs"))->trigger();
        auto *dialog = host.page()->findChild<QFileDialog *>(QStringLiteral("sessionFileDialog"));
        if (!dialog || !dialog->isVisible()) return false;
        dialog->setDirectory(QFileInfo(path).absolutePath());
        dialog->findChild<QLineEdit *>(QStringLiteral("fileNameEdit"))->setText(QFileInfo(path).fileName());
        auto *button = dialog->findChild<QDialogButtonBox *>()->button(restore ? QDialogButtonBox::Open : QDialogButtonBox::Save);
        if (!button || !button->isEnabled()) return false;
        button->click();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        return !host.page()->findChild<QFileDialog *>(QStringLiteral("sessionFileDialog"));
    }
    CalculationSession readSession(const QString &path)
    {
        QFile file(path);
        CalculationSession session;
        if (!file.open(QIODevice::ReadOnly)) qFatal("Saved session cannot be read");
        const auto error = SessionFormat::decode(file.readAll(), session);
        if (!error.isEmpty()) qFatal("%s", qPrintable(error));
        return session;
    }
    bool defineFormula(Host &host, const QString &definition)
    {
        auto *edit = host.page()->findChild<QPlainTextEdit *>(QStringLiteral("currentCustomDefinition"));
        if (!edit) return false;
        if (!edit->isVisible())
            host.page()->findChild<QAction *>(QStringLiteral("customCalculationMode"))->trigger();
        if (!edit->isVisible()) return false;
        edit->setFocus();
        edit->setPlainText(definition);
        QTest::keyClick(edit, Qt::Key_Return);
        return host.input()->isVisible() && host.page()->findChild<QLabel *>(QStringLiteral("customDefinitionError"))->text().isEmpty();
    }
private slots:
    void toolShortcutsAndLifetimeStayInsideCalculator()
    {
        Host host, other;
        auto *action = new QAction(QStringLiteral("HostAlt4"), &host);
        action->setShortcut(QKeySequence(Qt::ALT + Qt::Key_4));
        QSignalSpy called(action, &QAction::triggered);
        host.addAction(action);
        auto *find = new QAction(QStringLiteral("HostCtrlK"), &host);
        find->setShortcut(QKeySequence(Qt::CTRL + Qt::Key_K));
        QSignalSpy searched(find, &QAction::triggered);
        host.addAction(find);
        QCOMPARE(initialize(host), 0);
        QCOMPARE(initialize(other), 0);
        host.openAction()->trigger();
        other.openAction()->trigger();
        other.input()->setPlainText(QStringLiteral("other draft"));
        auto *native = qobject_cast<QsciScintilla *>(host.tabs->currentWidget());
        QVERIFY(native);
        host.activateWindow();
        host.input()->setPlainText(QStringLiteral("2*"));
        host.input()->moveCursor(QTextCursor::End);
        host.input()->setFocus();
        QTRY_VERIFY(host.input()->hasFocus());
        QTest::keyClick(host.input(), Qt::Key_4, Qt::AltModifier);
        QPointer<QDialog> tool = host.page()->findChild<QDialog *>(QStringLiteral("statisticsDialog"));
        QVERIFY(tool && tool->isVisible());
        QCOMPARE(called.count(), 0);
        auto *input = tool->findChild<QPlainTextEdit *>(QStringLiteral("seriesInput"));
        input->setPlainText(QStringLiteral("0.1\n0.2"));
        QTest::keyClick(input, Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("2*"));
        tool->findChild<QPushButton *>(QStringLiteral("insertToolResult"))->click();
        QTRY_VERIFY(tool.isNull());
        QTRY_VERIFY(host.input()->hasFocus());
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("2*sum(0.1,0.2)"));
        QTest::keyClick(host.input(), Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(host.page()->findChild<QTextBrowser *>(QStringLiteral("recordResult"))->toPlainText(), QStringLiteral("= 0.6"));
        QTest::keyClick(host.input(), Qt::Key_K, Qt::ControlModifier);
        tool = host.page()->findChild<QDialog *>(QStringLiteral("historyFinder"));
        QVERIFY(tool && tool->isVisible());
        QCOMPARE(searched.count(), 0);
        QTest::keyClick(tool, Qt::Key_Escape);
        QTRY_VERIFY(tool.isNull());
        QTRY_VERIFY(host.input()->hasFocus());
        QTest::keyClick(host.input(), Qt::Key_4, Qt::AltModifier);
        tool = host.page()->findChild<QDialog *>(QStringLiteral("statisticsDialog"));
        QVERIFY(tool);
        host.tabs->setCurrentWidget(host.ordinary);
        QTRY_VERIFY(tool.isNull());
        host.activateWindow();
        host.ordinary->setFocus();
        QTRY_VERIFY(host.ordinary->hasFocus());
        QTest::keyClick(host.ordinary, Qt::Key_4, Qt::AltModifier);
        QCOMPARE(called.count(), 1);
        QTest::keyClick(host.ordinary, Qt::Key_K, Qt::ControlModifier);
        QCOMPARE(searched.count(), 1);
        host.tabs->setCurrentWidget(native);
        QTRY_VERIFY(host.input()->hasFocus());
        QTest::keyClick(host.input(), Qt::Key_3, Qt::AltModifier);
        QTest::keyClick(host.input(), Qt::Key_4, Qt::AltModifier);
        tool = host.page()->findChild<QDialog *>(QStringLiteral("bitEditorDialog"));
        QVERIFY(tool);
        tool->findChild<QAbstractButton *>(QStringLiteral("bit31"))->click();
        tool->findChild<QPushButton *>(QStringLiteral("insertToolResult"))->click();
        QTRY_VERIFY(tool.isNull());
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("0x80000000"));
        QVERIFY(defineFormula(host, QStringLiteral("S=x*x")));
        host.page()->findChild<QPushButton *>(QStringLiteral("openCalculatorTool"))->click();
        tool = host.page()->findChild<QDialog *>(QStringLiteral("trialDialog"));
        QVERIFY(tool);
        tool->findChild<QPlainTextEdit *>(QStringLiteral("seriesInput"))->setPlainText(QStringLiteral("1\n").repeated(256));
        tool->findChild<QPushButton *>(QStringLiteral("runSeries"))->click();
        QVERIFY(native->text().isEmpty() && !native->isModified());
        host.closeCurrent();
        QTRY_VERIFY(tool.isNull());
        QCOMPARE(host.ordinary->text(), QStringLiteral("普通文档，不得改动"));
        QVERIFY(!host.ordinary->isModified());
        QCOMPARE(other.input()->toPlainText(), QStringLiteral("other draft"));
        other.page()->findChild<QPushButton *>(QStringLiteral("openCalculatorTool"))->click();
        tool = other.page()->findChild<QDialog *>(QStringLiteral("statisticsDialog"));
        QVERIFY(tool && tool->findChild<QPlainTextEdit *>(QStringLiteral("seriesInput"))->document()->isEmpty());
        tool->reject();
    }
    void programmerNativeInputAndWindowIsolation()
    {
        Host host, other;
        QCOMPARE(initialize(host), 0);
        QCOMPARE(initialize(other), 0);
        host.openAction()->trigger();
        other.openAction()->trigger();
        host.activateWindow();
        host.input()->setFocus();
        host.page()->findChild<QToolButton *>(QStringLiteral("programmerModeButton"))->click();
        auto *width = host.page()->findChild<QComboBox *>(QStringLiteral("programmerBitWidth"));
        auto *type = host.page()->findChild<QComboBox *>(QStringLiteral("programmerIntegerType"));
        QVERIFY(width && type);
        width->setCurrentIndex(0);
        type->setCurrentIndex(1);
        auto *native = qobject_cast<QsciScintilla *>(host.tabs->currentWidget());
        QVERIFY(native);
        host.input()->setPlainText(QStringLiteral("0x80>>>1"));
        QTest::keyClick(host.input(), Qt::Key_Return);
        QVERIFY(host.page()->findChildren<QFrame *>(QStringLiteral("calculationRecord")).isEmpty());
        QTest::keyClick(host.input(), Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(host.page()->findChild<QTextBrowser *>(QStringLiteral("recordResult"))->toPlainText(), QStringLiteral("= 64"));
        QCOMPARE(host.page()->findChild<QTextBrowser *>(QStringLiteral("recordHex"))->toPlainText(), QStringLiteral("HEX  0x40"));
        QVERIFY(other.page()->findChildren<QFrame *>(QStringLiteral("calculationRecord")).isEmpty());
        QVERIFY(!other.page()->findChild<QWidget *>(QStringLiteral("programmerPanel"))->isVisible());
        host.input()->setPlainText(QStringLiteral("123+"));
        host.tabs->setCurrentIndex(0);
        QCoreApplication::processEvents();
        host.openAction()->trigger();
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("123+"));
        QVERIFY(host.page()->findChild<QWidget *>(QStringLiteral("programmerPanel"))->isVisible());
        QCOMPARE(width->currentData().toInt(), 8);
        QTest::keyClick(host.input(), Qt::Key_Up, Qt::AltModifier);
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("0x80>>>1"));
        QTest::keyClick(host.input(), Qt::Key_Down, Qt::AltModifier);
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("123+"));
        host.findChild<QAction *>(QStringLiteral("calctabddHelp"))->trigger();
        auto *help = host.findChild<QDialog *>(QStringLiteral("calctabddHelpDialog"));
        QVERIFY(help);
        QCOMPARE(help->findChild<QComboBox *>(QStringLiteral("helpMode"))->currentIndex(), 1);
        help->close();
        host.activateWindow();
        host.input()->setFocus();
        host.input()->setPlainText(QStringLiteral("@取反"));
        host.input()->moveCursor(QTextCursor::End);
        auto *popup = host.input()->findChild<QCompleter *>()->popup();
        QTRY_VERIFY(popup->isVisible());
        QTest::keyClick(host.input(), Qt::Key_Tab);
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("~()"));
        QCOMPARE(host.input()->textCursor().position(), 2);
        QCOMPARE(native->text(), QString());
        QVERIFY(!native->isModified());
        QCOMPARE(host.ordinary->text(), QStringLiteral("普通文档，不得改动"));
        QVERIFY(!host.ordinary->isModified());
        QPointer<QWidget> oldPage = host.page();
        host.closeCurrent();
        QVERIFY(oldPage.isNull());
        host.openAction()->trigger();
        QVERIFY(!host.page()->findChild<QWidget *>(QStringLiteral("programmerPanel"))->isVisible());
        QVERIFY(host.page()->findChildren<QFrame *>(QStringLiteral("calculationRecord")).isEmpty());
        host.page()->findChild<QToolButton *>(QStringLiteral("programmerModeButton"))->click();
        QCOMPARE(host.page()->findChild<QComboBox *>(QStringLiteral("programmerBitWidth"))->currentData().toInt(), 32);
        QCOMPARE(host.page()->findChild<QLabel *>(QStringLiteral("answerBadge"))->text(), QStringLiteral("ans = 0"));
    }
    void mixedModeClearAndCloseKeepOtherWindowIndependent()
    {
        Host first, second;
        QCOMPARE(initialize(first), 0);
        QCOMPARE(initialize(second), 0);
        first.openAction()->trigger();
        second.openAction()->trigger();
        auto *firstNative = qobject_cast<QsciScintilla *>(first.tabs->currentWidget());
        auto *secondNative = qobject_cast<QsciScintilla *>(second.tabs->currentWidget());
        QVERIFY(firstNative && secondNative);
        const auto calculate = [](Host &host, const QString &text) {
            host.input()->setPlainText(text);
            host.page()->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        };
        calculate(first, QStringLiteral("10"));
        first.activateWindow();
        QVERIFY(defineFormula(first, QStringLiteral("A=x+ans")));
        calculate(first, QStringLiteral("x=2"));
        first.page()->findChild<QAction *>(QStringLiteral("programmerCalculationMode"))->trigger();
        auto *bits = first.page()->findChild<QComboBox *>(QStringLiteral("programmerBitWidth"));
        auto *type = first.page()->findChild<QComboBox *>(QStringLiteral("programmerIntegerType"));
        bits->setCurrentIndex(0);
        calculate(first, QStringLiteral("255+1"));
        calculate(first, QStringLiteral("ans+1"));
        bits->setCurrentIndex(3);
        type->setCurrentIndex(1);
        first.input()->setPlainText(QStringLiteral("ans+5"));
        QTextCursor cursor = first.input()->textCursor();
        cursor.setPosition(5);
        cursor.setPosition(2, QTextCursor::KeepAnchor);
        first.input()->setTextCursor(cursor);
        calculate(second, QStringLiteral("99"));
        second.page()->findChild<QAction *>(QStringLiteral("programmerCalculationMode"))->trigger();
        second.page()->findChild<QComboBox *>(QStringLiteral("programmerBitWidth"))->setCurrentIndex(3);
        calculate(second, QStringLiteral("9007199254740993"));
        first.page()->findChildren<QPushButton *>(QStringLiteral("reuseFormula")).last()->click();
        QCOMPARE(bits->currentData().toInt(), 8);
        bits->setCurrentIndex(1);
        first.input()->setPlainText(QStringLiteral("ans+999"));
        first.page()->findChild<QPushButton *>(QStringLiteral("clearSessionButton"))->click();
        auto *dialog = first.page()->findChild<QDialog *>(QStringLiteral("clearSessionConfirmation"));
        QVERIFY(dialog && dialog->isVisible());
        // 当前窗口的确认框不挂起另一窗口的整数计算。
        second.activateWindow();
        second.input()->setFocus();
        QTRY_VERIFY(second.input()->hasFocus());
        second.input()->setPlainText(QStringLiteral("ans+2"));
        QTest::keyClick(second.input(), Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(second.page()->findChildren<QTextBrowser *>(QStringLiteral("recordResult")).last()->toPlainText(),
                 QStringLiteral("= 9007199254740995"));
        second.input()->setPlainText(QStringLiteral("second draft"));
        dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        QVERIFY(first.page()->findChildren<QTextBrowser *>(QStringLiteral("recordResult")).isEmpty());
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("ans+5"));
        QCOMPARE(first.input()->textCursor().position(), 2);
        QCOMPARE(first.input()->textCursor().anchor(), 5);
        QCOMPARE(bits->currentData().toInt(), 64);
        QCOMPARE(type->currentData().toBool(), true);
        calculate(first, QStringLiteral("ans+5"));
        QCOMPARE(first.page()->findChild<QTextBrowser *>(QStringLiteral("recordResult"))->toPlainText(), QStringLiteral("= 5"));
        QVERIFY(first.page()->findChildren<QTextBrowser *>(QStringLiteral("recordSources")).isEmpty());
        QCOMPARE(first.page()->findChild<QLabel *>(QStringLiteral("recordNumber"))->text(), QStringLiteral("01"));
        first.page()->findChild<QAction *>(QStringLiteral("customCalculationMode"))->trigger();
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("x=2"));
        calculate(first, QStringLiteral("x=2"));
        QCOMPARE(first.page()->findChildren<QTextBrowser *>(QStringLiteral("recordResult")).last()->toPlainText(), QStringLiteral("= 2"));
        QCOMPARE(second.input()->toPlainText(), QStringLiteral("second draft"));
        QCOMPARE(second.page()->findChildren<QTextBrowser *>(QStringLiteral("recordResult")).size(), 3);
        QVERIFY(firstNative->text().isEmpty());
        QVERIFY(!firstNative->isModified());
        first.closeCurrent();
        first.openAction()->trigger();
        QVERIFY(first.input()->toPlainText().isEmpty());
        QVERIFY(first.page()->findChildren<QTextBrowser *>(QStringLiteral("recordResult")).isEmpty());
        first.page()->findChild<QAction *>(QStringLiteral("programmerCalculationMode"))->trigger();
        QCOMPARE(first.page()->findChild<QComboBox *>(QStringLiteral("programmerBitWidth"))->currentData().toInt(), 32);
        QCOMPARE(first.page()->findChild<QComboBox *>(QStringLiteral("programmerIntegerType"))->currentData().toBool(), false);
        calculate(first, QStringLiteral("ans+1"));
        QCOMPARE(first.page()->findChild<QTextBrowser *>(QStringLiteral("recordResult"))->toPlainText(), QStringLiteral("= 1"));
        QCOMPARE(second.input()->toPlainText(), QStringLiteral("second draft"));
        const QString secondTip = second.page()->findChild<QLabel *>(QStringLiteral("answerBadge"))->toolTip();
        QVERIFY(secondTip.startsWith(QStringLiteral("上次成功结果：ans = 9007199254740995\n")));
        QVERIFY(secondTip.contains(QStringLiteral("HEX  0x0020000000000003")));
        second.page()->findChild<QAction *>(QStringLiteral("normalCalculationMode"))->trigger();
        calculate(second, QStringLiteral("ans+1"));
        QCOMPARE(second.page()->findChildren<QTextBrowser *>(QStringLiteral("recordResult")).last()->toPlainText(), QStringLiteral("= 100"));
        QVERIFY(secondNative->text().isEmpty());
        QVERIFY(!secondNative->isModified());
        QCOMPARE(first.ordinary->text(), QStringLiteral("普通文档，不得改动"));
        QCOMPARE(second.ordinary->text(), QStringLiteral("普通文档，不得改动"));
        QVERIFY(!first.ordinary->isModified());
        QVERIFY(!second.ordinary->isModified());
    }
    void nativeToolbarRoutingAndRestoration_data()
    {
        QTest::addColumn<bool>("translated");
        QTest::newRow("english") << false;
        QTest::newRow("translated") << true;
    }
    void nativeToolbarRoutingAndRestoration()
    {
        QFETCH(bool, translated);
        class HostTranslation : public QTranslator
        {
        public:
            bool isEmpty() const override { return false; }
            QString translate(const char *context, const char *source, const char *, int) const override
            {
                return qstrcmp(context, "CCNotePad") == 0 ? QStringLiteral("宿主：") + QString::fromUtf8(source) : QString();
            }
        } translation;
        if (translated) QVERIFY(qApp->installTranslator(&translation));
        Host host, other;
        auto *toolbar = host.addToolBar(QStringLiteral("main"));
        toolbar->setObjectName(QStringLiteral("mainToolBar"));
        QMap<QString, QToolButton *> buttons;
        QMap<QString, QAction *> originals;
        for (const char *tip : {"New File", "Cut", "Copy", "Paste", "Undo", "Redo", "Save File", "Save All File", "Cycle Auto Save", "Find", "Replace", "Mark"})
        {
            auto *button = new QToolButton(toolbar);
            button->setFixedSize(24, 24);
            button->setToolTip(translated ? QCoreApplication::translate("CCNotePad", tip) : QString::fromUtf8(tip));
            connect(button, &QToolButton::clicked, &host, [&host]() { ++host.hostEditCalls; });
            const QString key = QString::fromUtf8(tip);
            buttons.insert(key, button);
            originals.insert(key, toolbar->addWidget(button));
        }
        buttons.value(QStringLiteral("Copy"))->setEnabled(false);
        const auto originalOrder = toolbar->actions();
        auto *otherToolbar = other.addToolBar(QStringLiteral("other"));
        otherToolbar->setObjectName(QStringLiteral("mainToolBar"));
        auto *otherPaste = new QToolButton(otherToolbar);
        otherPaste->setToolTip(translated ? QCoreApplication::translate("CCNotePad", "Paste") : QStringLiteral("Paste"));
        connect(otherPaste, &QToolButton::clicked, &other, [&other]() { ++other.hostEditCalls; });
        otherToolbar->addWidget(otherPaste);
        QCOMPARE(initialize(host), 0);
        QCOMPARE(initialize(other), 0);
        host.openAction()->trigger();
        auto *native = qobject_cast<QsciScintilla *>(host.tabs->currentWidget());
        QTRY_VERIFY(!buttons.value(QStringLiteral("Paste"))->isVisible());
        QVERIFY(!toolbar->actions().contains(originals.value(QStringLiteral("Paste"))));
        QVERIFY(toolbar->actions().contains(originals.value(QStringLiteral("New File"))));
        auto *paste = host.findChild<QAction *>(QStringLiteral("calctabddToolbar_actionpaste"));
        QVERIFY(paste && paste->isEnabled());
        host.activateWindow();
        host.input()->setPlainText(QStringLiteral("12+"));
        host.input()->moveCursor(QTextCursor::End);
        host.input()->setFocus();
        QTRY_VERIFY(host.input()->hasFocus());
        QApplication::clipboard()->setText(QStringLiteral("30"));
        QTest::mouseClick(toolbar->widgetForAction(paste), Qt::LeftButton);
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("12+30"));
        host.findChild<QAction *>(QStringLiteral("calctabddToolbar_actionundo"))->trigger();
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("12+"));
        host.findChild<QAction *>(QStringLiteral("calctabddToolbar_actionredo"))->trigger();
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("12+30"));
        host.input()->selectAll();
        host.findChild<QAction *>(QStringLiteral("calctabddToolbar_actioncopy"))->trigger();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("12+30"));
        host.findChild<QAction *>(QStringLiteral("calctabddToolbar_actioncut"))->trigger();
        QVERIFY(host.input()->toPlainText().isEmpty());
        for (const char *name : {"actionSave", "actionSaveAll", "actionAutoSave", "actionFind", "actionReplace", "actionMark"})
        {
            auto *proxy = host.findChild<QAction *>(QStringLiteral("calctabddToolbar_") + QString::fromLatin1(name));
            QVERIFY(proxy && !proxy->isEnabled());
            proxy->trigger();
        }
        QCOMPARE(host.hostEditCalls, 0);
        QVERIFY(native->text().isEmpty());
        QVERIFY(native->isReadOnly());
        otherPaste->click();
        QCOMPARE(other.hostEditCalls, 1);
        // 隐藏按钮仍接收宿主状态更新，恢复时不能用旧快照覆盖。
        buttons.value(QStringLiteral("Copy"))->setEnabled(true);
        buttons.value(QStringLiteral("Save File"))->setEnabled(false);
        host.tabs->setCurrentWidget(host.ordinary);
        QCOMPARE(toolbar->actions(), originalOrder);
        QVERIFY(buttons.value(QStringLiteral("Copy"))->isEnabled());
        QVERIFY(!buttons.value(QStringLiteral("Save File"))->isEnabled());
        buttons.value(QStringLiteral("Paste"))->click();
        QCOMPARE(host.hostEditCalls, 1);
        host.tabs->setCurrentWidget(native);
        QCOMPARE(toolbar->actions().size(), originalOrder.size());
        host.closeCurrent();
        QCOMPARE(toolbar->actions(), originalOrder);
        for (auto *button : buttons) QVERIFY(button);
        if (translated) qApp->removeTranslator(&translation);
    }
    void pluginCloseProtectsUnsavedSession()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath(QStringLiteral("close.calctabdd"));
        Host host;
        QCOMPARE(initialize(host), 0);
        host.openAction()->trigger();
        QVERIFY(selectSession(host, path, false));
        auto *bar = host.tabs->tabBar();
        QSignalSpy requests(bar, &QTabBar::tabCloseRequested);
        QTest::mouseClick(bar, Qt::RightButton, Qt::NoModifier, bar->tabRect(host.tabs->currentIndex()).center());
        auto *menu = host.findChild<QMenu *>(QStringLiteral("calctabddTabMenu"));
        QVERIFY(menu);
        menu->hide();
        auto *close = menu->findChild<QAction *>(QStringLiteral("calctabddCloseTab"));
        QVERIFY(close);
        QFile file(path);
        QVERIFY(file.open(QIODevice::Append));
        QCOMPARE(file.write(" "), qint64(1));
        file.close();
        host.input()->setPlainText(QStringLiteral("42+"));
        close->trigger();
        QCOMPARE(requests.count(), 0);
        auto *confirm = host.page()->findChild<QDialog *>(QStringLiteral("unsavedCloseConfirmation"));
        QVERIFY(confirm && confirm->isVisible());
        QTest::keyClick(confirm, Qt::Key_Escape);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCOMPARE(requests.count(), 0);
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("42+"));
        QVERIFY(QFileInfo::exists(path + QStringLiteral(".lock")));
        close->trigger();
        auto *saveAs = host.page()->findChild<QPushButton *>(QStringLiteral("saveBeforeCloseAs"));
        QVERIFY(saveAs);
        saveAs->click();
        auto *fileDialog = host.page()->findChild<QFileDialog *>(QStringLiteral("sessionFileDialog"));
        QVERIFY(fileDialog && fileDialog->isVisible());
        QTest::keyClick(fileDialog, Qt::Key_Escape);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCOMPARE(requests.count(), 0);
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("42+"));
        close->trigger();
        confirm = host.page()->findChild<QDialog *>(QStringLiteral("unsavedCloseConfirmation"));
        QVERIFY(confirm);
        confirm->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        QCOMPARE(requests.count(), 1);
        QCOMPARE(readSession(path).input.text, QString());
    }
    void calculatorTabContextMenuStaysIsolated_data()
    {
        QTest::addColumn<bool>("keyboard");
        QTest::newRow("mouse") << false;
        QTest::newRow("keyboard") << true;
    }
    void calculatorTabContextMenuStaysIsolated()
    {
        QFETCH(bool, keyboard);
        Host host;
        int nativeMenuCalls = 0;
        connect(host.tabs->tabBar(), &QTabBar::tabBarClicked, &host, [&host, &nativeMenuCalls](int index) {
            if (QGuiApplication::mouseButtons() != Qt::RightButton) return;
            ++nativeMenuCalls;
            host.tabs->setCurrentIndex(index);
            // 与固定宿主一致：右击时才创建没有 objectName 的文档另存为动作。
            auto *menu = new QMenu(&host);
            menu->setObjectName(QStringLiteral("nativeDocumentMenu"));
            menu->addAction(QStringLiteral("Current Document Sava as..."), &host, [&host]() { ++host.hostEditCalls; });
        });
        connect(host.tabs->tabBar(), &QTabBar::tabCloseRequested, &host, [&host](int index) {
            QWidget *widget = host.tabs->widget(index);
            host.tabs->removeTab(index);
            widget->deleteLater();
        });
        QCOMPARE(initialize(host), 0);
        host.openAction()->trigger();
        auto *bar = host.tabs->tabBar();
        const int calculatorIndex = host.tabs->currentIndex();
        if (keyboard)
        {
            const QPoint point = bar->tabRect(calculatorIndex).center();
            QContextMenuEvent event(QContextMenuEvent::Keyboard, point, bar->mapToGlobal(point));
            QApplication::sendEvent(bar, &event);
        }
        else
        {
            // 不活动的计算器标签右击也必须先被拦截，再选中计算器。
            host.tabs->setCurrentWidget(host.ordinary);
            QTest::mouseClick(bar, Qt::RightButton, Qt::NoModifier, bar->tabRect(calculatorIndex).center());
        }
        auto *menu = host.findChild<QMenu *>(QStringLiteral("calctabddTabMenu"));
        QVERIFY(menu && menu->isVisible());
        QCOMPARE(nativeMenuCalls, 0);
        QVERIFY(!host.findChild<QMenu *>(QStringLiteral("nativeDocumentMenu")));
        QVERIFY(menu->actions().first()->text().contains(QStringLiteral("本地会话")));
        menu->hide();
        // 普通标签仍保留宿主菜单，不受计算器入口影响。
        QTest::mouseClick(bar, Qt::RightButton, Qt::NoModifier, bar->tabRect(0).center());
        QCOMPARE(nativeMenuCalls, 1);
        auto *nativeMenu = host.findChild<QMenu *>(QStringLiteral("nativeDocumentMenu"));
        QVERIFY(nativeMenu);
        nativeMenu->actions().first()->trigger();
        QCOMPARE(host.hostEditCalls, 1);
        host.openAction()->trigger();
        QTest::mouseClick(bar, Qt::RightButton, Qt::NoModifier, bar->tabRect(calculatorIndex).center());
        QTRY_VERIFY(menu->isVisible());
        menu->findChild<QAction *>(QStringLiteral("calctabddCloseTab"))->trigger();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(!host.page());
        QCOMPARE(host.tabs->currentWidget(), static_cast<QWidget *>(host.ordinary));
        QCOMPARE(host.ordinary->text(), QStringLiteral("普通文档，不得改动"));
        host.openAction()->trigger();
        QTest::mouseClick(bar, Qt::RightButton, Qt::NoModifier, bar->tabRect(host.tabs->currentIndex()).center());
        auto *reopened = host.findChild<QMenu *>(QStringLiteral("calctabddTabMenu"));
        QVERIFY(reopened && reopened->isVisible());
        host.tabs->setCurrentWidget(host.ordinary);
        QVERIFY(!reopened->isVisible());
    }
    void typedResultsSurviveNativeHostCloseAndRestore()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath(QStringLiteral("numeric.calctabdd"));
        Host first, second;
        QCOMPARE(initialize(first), 0);
        QCOMPARE(initialize(second), 0);
        first.openAction()->trigger();
        second.openAction()->trigger();
        auto submit = [](Host &host, const QString &formula) {
            host.input()->setPlainText(formula);
            host.page()->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        };
        submit(first, QStringLiteral("0.1+0.2"));
        QVERIFY(first.input());
        QVERIFY(first.findChild<QTextBrowser *>(QStringLiteral("recordResult")));
        QCOMPARE(first.findChild<QTextBrowser *>(QStringLiteral("recordResult"))->toPlainText(), QStringLiteral("= 0.3"));
        submit(first, QStringLiteral("ans-0.3"));
        QCOMPARE(first.findChildren<QTextBrowser *>(QStringLiteral("recordResult")).last()->toPlainText(), QStringLiteral("= 0"));
        QVERIFY(defineFormula(first, QStringLiteral("A=sin(x/y)")));
        submit(first, QStringLiteral("x=1\ny=3"));
        auto *sources = first.page()->findChild<QTextBrowser *>(QStringLiteral("recordSources"));
        QVERIFY(sources);
        QCOMPARE(sources->toPlainText(), QStringLiteral("来源：含除法舍入；含近似计算；含转换损失"));
        QVERIFY(selectSession(first, path, false));
        const auto saved = readSession(path).history.answer();
        QVERIFY(saved.isBinary());
        QCOMPARE(saved.sources(), unsigned(NumericValue::Rounded | NumericValue::Approximate | NumericValue::ConversionLoss));
        first.closeCurrent();
        first.openAction()->trigger();
        QVERIFY(selectSession(first, path, true));
        QCOMPARE(first.page()->findChild<QTextBrowser *>(QStringLiteral("recordSources"))->toPlainText(), saved.sourceText());
        first.page()->findChild<QAction *>(QStringLiteral("normalCalculationMode"))->trigger();
        submit(first, QStringLiteral("ans"));
        QCOMPARE(readSession(path).history.answer(), saved);
        submit(second, QStringLiteral("ans"));
        QCOMPARE(second.findChild<QTextBrowser *>(QStringLiteral("recordResult"))->toPlainText(), QStringLiteral("= 0"));
        for (Host *host : {&first, &second})
        {
            const auto *native = qobject_cast<QsciScintilla *>(host->tabs->currentWidget());
            QVERIFY(native && native->isReadOnly() && native->text().isEmpty() && !native->isModified());
            QCOMPARE(host->ordinary->text(), QStringLiteral("普通文档，不得改动"));
            QCOMPARE(host->hostEditCalls, 0);
        }
    }
    void customFormulaModesAndFilesStayWithinTheirHostWindow()
    {
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("custom.calctabdd"));
        Host first;
        Host second;
        QCOMPARE(initialize(first), 0);
        QCOMPARE(initialize(second), 0);
        first.openAction()->trigger();
        second.openAction()->trigger();
        first.input()->setPlainText(QStringLiteral("99+"));
        QVERIFY(defineFormula(first, QStringLiteral("A=x^2+y")));
        first.input()->setPlainText(QStringLiteral("x=-2 y=3"));
        first.page()->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        QVERIFY(first.page()->findChildren<QTextBrowser *>(QStringLiteral("recordResult")).isEmpty());
        QVERIFY(first.page()->findChild<QLabel *>(QStringLiteral("calculationStatus"))->text().contains(QStringLiteral("每行只能填写一个参数")));
        first.input()->setPlainText(QStringLiteral("x=-2\ny=3"));
        first.page()->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        auto *formula = first.page()->findChild<QTextBrowser *>(QStringLiteral("recordFormula"));
        QVERIFY(formula);
        QCOMPARE(formula->toPlainText(), QStringLiteral("A=(-2)^2+3"));
        QCOMPARE(first.page()->findChild<QTextBrowser *>(QStringLiteral("recordResult"))->toPlainText(), QStringLiteral("= 7"));
        QVERIFY(defineFormula(second, QStringLiteral("B=t*3")));
        second.input()->setPlainText(QStringLiteral("t=10"));
        second.page()->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        QVERIFY(selectSession(first, path, false));
        first.input()->setPlainText(QStringLiteral("x=4\ny=5"));
        first.page()->findChild<QAction *>(QStringLiteral("normalCalculationMode"))->trigger();
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("99+"));
        first.closeCurrent();
        QCOMPARE(readSession(path).input.customDefinition, QString());
        QCOMPARE(readSession(path).customInput.text, QStringLiteral("x=4\ny=5"));
        first.openAction()->trigger();
        QVERIFY(first.input()->toPlainText().isEmpty());
        QVERIFY(!first.page()->findChild<QPlainTextEdit *>(QStringLiteral("currentCustomDefinition"))->isVisible());
        QVERIFY(selectSession(first, path, true));
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("99+"));
        first.page()->findChild<QAction *>(QStringLiteral("customCalculationMode"))->trigger();
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("x=4\ny=5"));
        auto *native = qobject_cast<QsciScintilla *>(first.tabs->currentWidget());
        first.tabs->setCurrentWidget(first.ordinary);
        first.tabs->setCurrentWidget(native);
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("x=4\ny=5"));
        first.activateWindow();
        first.input()->setFocus();
        first.input()->moveCursor(QTextCursor::End);
        QTest::keyClick(first.input(), Qt::Key_Return);
        QTest::keyClick(first.input(), Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(asDouble(readSession(path).history.answer()), 21.0);
        QCOMPARE(second.page()->findChild<QPlainTextEdit *>(QStringLiteral("currentCustomDefinition"))->toPlainText(), QStringLiteral("B=t*3"));
        QCOMPARE(second.page()->findChild<QTextBrowser *>(QStringLiteral("recordResult"))->toPlainText(), QStringLiteral("= 30"));
        for (Host *host : {&first, &second})
        {
            const auto *editor = qobject_cast<QsciScintilla *>(host->tabs->currentWidget());
            QVERIFY(editor->text().isEmpty());
            QVERIFY(!editor->isModified());
            QVERIFY(editor->isReadOnly());
            QCOMPARE(host->ordinary->text(), QStringLiteral("普通文档，不得改动"));
            QCOMPARE(host->hostEditCalls, 0);
        }
        second.closeCurrent();
        second.openAction()->trigger();
        QVERIFY(!second.page()->findChild<QPlainTextEdit *>(QStringLiteral("currentCustomDefinition"))->isVisible());
        QVERIFY(second.input()->toPlainText().isEmpty());
        QVERIFY(second.page()->findChildren<QTextBrowser *>(QStringLiteral("recordResult")).isEmpty());
    }
    void inlineDefinitionCompletionAndHostEditRouting()
    {
        Host host;
        QCOMPARE(initialize(host), 0);
        host.openAction()->trigger();
        int hostEnterCalls = 0;
        auto *hostEnter = new QAction(&host);
        hostEnter->setShortcut(QKeySequence(Qt::Key_Return));
        host.addAction(hostEnter);
        connect(hostEnter, &QAction::triggered, &host, [&]() { ++hostEnterCalls; });
        auto *native = qobject_cast<QsciScintilla *>(host.tabs->currentWidget());
        host.page()->findChild<QAction *>(QStringLiteral("customCalculationMode"))->trigger();
        auto *edit = host.page()->findChild<QPlainTextEdit *>(QStringLiteral("currentCustomDefinition"));
        QVERIFY(edit && edit->isVisible());
        edit->window()->activateWindow();
        edit->setFocus();
        QCoreApplication::processEvents();
        QVERIFY(edit->hasFocus());
        QTest::keyClicks(edit, "A=@sq");
        auto *popup = edit->findChild<QCompleter *>()->popup();
        QTRY_VERIFY(popup->isVisible());
        QTest::keyClick(edit, Qt::Key_Return);
        QCOMPARE(edit->toPlainText(), QStringLiteral("A=sqrt()"));
        QTest::keyClicks(edit, "x");
        QTest::mouseClick(edit->viewport(), Qt::LeftButton);
        host.findChild<QAction *>(QStringLiteral("calctabddRoute_actionselect_All"))->trigger();
        host.findChild<QAction *>(QStringLiteral("calctabddRoute_actioncopy"))->trigger();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("A=sqrt(x)"));
        QCOMPARE(host.input()->toPlainText(), QString());
        QTest::keyClick(edit, Qt::Key_Return);
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("x="));
        QVERIFY(host.page()->findChildren<QTextBrowser *>(QStringLiteral("recordResult")).isEmpty());
        host.input()->setPlainText(QStringLiteral("x=9"));
        QTest::keyClick(host.input(), Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(host.page()->findChild<QTextBrowser *>(QStringLiteral("recordResult"))->toPlainText(), QStringLiteral("= 3"));
        QVERIFY(native->text().isEmpty());
        QVERIFY(native->isReadOnly() && !native->isModified());
        QCOMPARE(host.ordinary->text(), QStringLiteral("普通文档，不得改动"));
        QCOMPARE(host.hostEditCalls, 0);
        QCOMPARE(hostEnterCalls, 0);
    }
    void customDefinitionInlineLifetime_data()
    {
        QTest::addColumn<int>("closeMode");
        QTest::newRow("switch") << 0;
        QTest::newRow("close-tab") << 1;
        QTest::newRow("close-window") << 2;
    }
    void customDefinitionInlineLifetime()
    {
        QFETCH(int, closeMode);
        auto *host = new Host;
        QCOMPARE(initialize(*host), 0);
        host->openAction()->trigger();
        host->input()->setPlainText(QStringLiteral("old draft"));
        auto *native = host->tabs->currentWidget();
        host->page()->findChild<QAction *>(QStringLiteral("customCalculationMode"))->trigger();
        QPointer<QPlainTextEdit> edit = host->page()->findChild<QPlainTextEdit *>(QStringLiteral("currentCustomDefinition"));
        QVERIFY(edit && edit->isVisible());
        edit->window()->activateWindow();
        edit->setFocus();
        QCoreApplication::processEvents();
        QVERIFY(edit->hasFocus());
        edit->setPlainText(QStringLiteral("A=@sq"));
        edit->moveCursor(QTextCursor::End);
        auto *popup = edit->findChild<QCompleter *>()->popup();
        QTRY_VERIFY(popup->isVisible());
        QPointer<QAbstractItemView> guardedPopup = popup;
        if (closeMode == 0) host->tabs->setCurrentWidget(host->ordinary);
        else if (closeMode == 1) host->closeCurrent();
        else { delete host; host = nullptr; }
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        if (closeMode == 0)
        {
            QVERIFY(edit && !edit->isVisible());
            QVERIFY(!guardedPopup->isVisible());
            host->tabs->setCurrentWidget(native);
            QCOMPARE(edit->toPlainText(), QStringLiteral("A=@sq"));
            QCOMPARE(host->input()->toPlainText(), QStringLiteral("old draft"));
        }
        else
        {
            QVERIFY(edit.isNull());
            QVERIFY(guardedPopup.isNull());
            if (host)
            {
                host->openAction()->trigger();
                QVERIFY(!host->page()->findChild<QPlainTextEdit *>(QStringLiteral("currentCustomDefinition"))->isVisible());
            }
        }
        delete host;
    }

    void mixedSessionsSurviveNativePageLifetime_data()
    {
        QTest::addColumn<bool>("destroyWindow");
        QTest::newRow("close-tab") << false;
        QTest::newRow("destroy-window") << true;
    }
    void mixedSessionsSurviveNativePageLifetime()
    {
        QFETCH(bool, destroyWindow);
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("mixed.calctabdd"));
        const QString otherPath = directory.filePath(QStringLiteral("other.calctabdd"));
        std::unique_ptr<Host> first(new Host);
        Host other;
        QCOMPARE(initialize(*first), 0);
        QCOMPARE(initialize(other), 0);
        first->openAction()->trigger();
        other.openAction()->trigger();
        first->input()->setPlainText(QStringLiteral("2^3"));
        first->page()->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        QVERIFY(selectSession(*first, path, false));
        other.input()->setPlainText(QStringLiteral("sin(1/3)"));
        other.page()->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        QVERIFY(selectSession(other, otherPath, false));
        first->page()->findChild<QAction *>(QStringLiteral("programmerCalculationMode"))->trigger();
        auto *width = first->page()->findChild<QComboBox *>(QStringLiteral("programmerBitWidth"));
        auto *type = first->page()->findChild<QComboBox *>(QStringLiteral("programmerIntegerType"));
        width->setCurrentIndex(width->findData(64));
        first->input()->setPlainText(QStringLiteral("0xFFFFFFFFFFFFFFFF"));
        first->page()->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        width->setCurrentIndex(width->findData(8));
        first->input()->setPlainText(QStringLiteral("255+1"));
        first->page()->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        type->setCurrentIndex(1);
        width->setCurrentIndex(width->findData(16));
        first->input()->setPlainText(QStringLiteral("  ans+2  "));
        QTextCursor cursor = first->input()->textCursor();
        cursor.setPosition(7);
        cursor.setPosition(2, QTextCursor::KeepAnchor);
        first->input()->setTextCursor(cursor);
        auto *native = first->tabs->currentWidget();
        first->tabs->setCurrentWidget(first->ordinary);
        const auto saved = readSession(path);
        QCOMPARE(saved.history.count(), 3);
        QCOMPARE(saved.history.records().at(1).valueText(), QStringLiteral("18446744073709551615"));
        QCOMPARE(saved.history.programmerAnswer().sources(), 1u);
        QCOMPARE(saved.input.programmerConfig, (ProgrammerConfig{16, true}));
        QCOMPARE(saved.input.position, 2);
        QCOMPARE(saved.input.anchor, 7);
        QVERIFY(QFileInfo::exists(path + QStringLiteral(".lock")));
        const auto otherBefore = SessionFormat::encode(readSession(otherPath));
        first->tabs->setCurrentWidget(native);
        if (destroyWindow)
        {
            first.reset(new Host);
            QCOMPARE(initialize(*first), 0);
        }
        else first->closeCurrent();
        QVERIFY(!QFileInfo::exists(path + QStringLiteral(".lock")));
        first->openAction()->trigger();
        QVERIFY(first->input()->toPlainText().isEmpty());
        QVERIFY(selectSession(*first, path, true));
        QCOMPARE(first->input()->toPlainText(), saved.input.text);
        QCOMPARE(first->input()->textCursor().position(), 2);
        QCOMPARE(first->input()->textCursor().anchor(), 7);
        QCOMPARE(first->page()->findChild<QComboBox *>(QStringLiteral("programmerBitWidth"))->currentData().toInt(), 16);
        QCOMPARE(first->page()->findChild<QComboBox *>(QStringLiteral("programmerIntegerType"))->currentIndex(), 1);
        first->input()->setPlainText(QStringLiteral("ans+1"));
        first->page()->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        QCOMPARE(readSession(path).history.programmerAnswer().text(), QStringLiteral("1"));
        QCOMPARE(readSession(path).history.programmerAnswer().sources(), 1u);
        first->page()->findChild<QAction *>(QStringLiteral("normalCalculationMode"))->trigger();
        first->input()->setPlainText(QStringLiteral("ans+1"));
        first->page()->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        QCOMPARE(readSession(path).history.answer().text(), QStringLiteral("9"));
        QCOMPARE(readSession(path).history.count(), 5);
        QCOMPARE(SessionFormat::encode(readSession(otherPath)), otherBefore);
        for (Host *host : {first.get(), &other})
        {
            auto *editor = qobject_cast<QsciScintilla *>(host->tabs->currentWidget());
            QVERIFY(editor && editor->text().isEmpty() && editor->isReadOnly() && !editor->isModified());
            QCOMPARE(host->ordinary->text(), QStringLiteral("普通文档，不得改动"));
            QCOMPARE(host->hostEditCalls, 0);
        }
    }
    void savedSessionsSurviveTabAndWindowLifetimeIndependently()
    {
        QTemporaryDir directory;
        const QString firstPath = directory.filePath(QStringLiteral("first.calctabdd"));
        const QString secondPath = directory.filePath(QStringLiteral("second.calctabdd"));
        {
            Host first;
            Host second;
            QCOMPARE(initialize(first), 0);
            QCOMPARE(initialize(second), 0);
            first.openAction()->trigger();
            second.openAction()->trigger();
            first.input()->setPlainText(QStringLiteral("0.1+0.2"));
            first.page()->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
            QVERIFY(selectSession(first, firstPath, false));
            // 第二窗口不能恢复正在使用的会话，也不能覆盖它。
            QVERIFY(selectSession(second, firstPath, true));
            QVERIFY(second.page()->findChild<QLabel *>(QStringLiteral("sessionSaveStatus"))->text().contains(QStringLiteral("其他窗口或进程")));
            QVERIFY(second.page()->findChildren<QTextBrowser *>(QStringLiteral("recordResult")).isEmpty());
            second.input()->setPlainText(QStringLiteral("21"));
            second.page()->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
            QVERIFY(selectSession(second, secondPath, false));
            first.input()->setPlainText(QStringLiteral("原草稿😀"));
            first.input()->selectAll();
            first.activateWindow();
            first.input()->setFocus();
            QTest::keyClick(first.input(), Qt::Key_Up, Qt::AltModifier);
            first.input()->setPlainText(QStringLiteral("ans+2"));
            first.closeCurrent();
            const auto saved = readSession(firstPath);
            QCOMPARE(saved.history.count(), 1);
            QCOMPARE(asDouble(saved.history.answer()), 0.3);
            QCOMPARE(saved.input.text, QStringLiteral("ans+2"));
            QCOMPARE(saved.draft.text, QStringLiteral("原草稿😀"));
            QCOMPARE(asDouble(readSession(secondPath).history.answer()), 21.0);
            first.openAction()->trigger();
            QVERIFY(first.page()->findChildren<QTextBrowser *>(QStringLiteral("recordResult")).isEmpty());
            QVERIFY(first.input()->toPlainText().isEmpty());
            QVERIFY(selectSession(first, firstPath, true));
            QCOMPARE(first.input()->toPlainText(), QStringLiteral("ans+2"));
            first.page()->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
            QCOMPARE(first.input()->toPlainText(), QStringLiteral("原草稿😀"));
            QCOMPARE(asDouble(readSession(firstPath).history.answer()), 2.3);
            QCOMPARE(asDouble(readSession(secondPath).history.answer()), 21.0);
            for (Host *host : {&first, &second})
            {
                auto *native = qobject_cast<QsciScintilla *>(host->tabs->currentWidget());
                QVERIFY(native->text().isEmpty());
                QVERIFY(!native->isModified());
                QVERIFY(native->isReadOnly());
                QCOMPARE(host->ordinary->text(), QStringLiteral("普通文档，不得改动"));
                QCOMPARE(host->hostEditCalls, 0);
            }
            second.input()->setPlainText(QStringLiteral("窗口退出前草稿"));
        }
        QVERIFY(!QFileInfo::exists(firstPath + QStringLiteral(".lock")));
        QVERIFY(!QFileInfo::exists(secondPath + QStringLiteral(".lock")));
        Host reopened;
        QCOMPARE(initialize(reopened), 0);
        reopened.openAction()->trigger();
        QVERIFY(selectSession(reopened, secondPath, true));
        QCOMPARE(reopened.input()->toPlainText(), QStringLiteral("窗口退出前草稿"));
        QCOMPARE(reopened.page()->findChild<QTextBrowser *>(QStringLiteral("recordResult"))->toPlainText(), QStringLiteral("= 21"));
    }
    void sessionFileDialogsFollowPageLifetime_data()
    {
        QTest::addColumn<bool>("restore");
        QTest::addColumn<int>("closeMode");
        for (const bool restore : {false, true})
        {
            QTest::newRow(restore ? "restore-switch" : "save-switch") << restore << 0;
            QTest::newRow(restore ? "restore-close-tab" : "save-close-tab") << restore << 1;
            QTest::newRow(restore ? "restore-close-window" : "save-close-window") << restore << 2;
        }
    }
    void sessionFileDialogsFollowPageLifetime()
    {
        QFETCH(bool, restore);
        QFETCH(int, closeMode);
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("session.calctabdd"));
        CalculationSession original;
        original.history.calculate(QStringLiteral("19"));
        if (restore)
        {
            CalculationSessionFile file;
            QVERIFY(file.create(path, original).isEmpty());
        }
        auto *host = new Host;
        QCOMPARE(initialize(*host), 0);
        host->openAction()->trigger();
        QWidget *native = host->tabs->currentWidget();
        host->page()->findChild<QAction *>(restore ? QStringLiteral("restoreSession") : QStringLiteral("saveSessionAs"))->trigger();
        QPointer<QFileDialog> dialog = host->page()->findChild<QFileDialog *>(QStringLiteral("sessionFileDialog"));
        QVERIFY(dialog && dialog->isVisible());
        dialog->setDirectory(directory.path());
        dialog->findChild<QLineEdit *>(QStringLiteral("fileNameEdit"))->setText(QFileInfo(path).fileName());
        if (closeMode == 0) host->tabs->setCurrentWidget(host->ordinary);
        else if (closeMode == 1) host->closeCurrent();
        else { delete host; host = nullptr; }
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(dialog.isNull());
        QVERIFY(!QFileInfo::exists(path + QStringLiteral(".lock")));
        if (restore) QCOMPARE(SessionFormat::encode(readSession(path)), SessionFormat::encode(original));
        else QVERIFY(!QFileInfo::exists(path));
        if (host)
        {
            if (closeMode == 0) host->tabs->setCurrentWidget(native);
            else host->openAction()->trigger();
            QVERIFY(host->page()->findChildren<QTextBrowser *>(QStringLiteral("recordResult")).isEmpty());
            delete host;
        }
    }
    void initTestCase()
    {
        m_library.setFileName(QStringLiteral(CALCTABDD_PLUGIN_PATH));
        m_library.setLoadHints(QLibrary::PreventUnloadHint);
        QVERIFY2(m_library.load(), qPrintable(m_library.errorString()));
        m_identify = reinterpret_cast<Identify>(m_library.resolve("NDD_PROC_IDENTIFY"));
        m_main = reinterpret_cast<Main>(m_library.resolve("NDD_PROC_MAIN"));
        QVERIFY(m_identify);
        QVERIFY(m_main);
    }
    void exportsAndAbi()
    {
        QVERIFY(!m_identify(nullptr));
        NddProcData data;
        QVERIFY(m_identify(&data));
        QCOMPARE(data.version, QStringLiteral(CALCTABDD_VERSION));
        QCOMPARE(data.menuType, 1);
        QCOMPARE(m_main(nullptr, QString(), {}, {}, &data), -1);
        Host host;
        QCOMPARE(initialize(host), 0);
        QCOMPARE(initialize(host), 0);
        QCOMPARE(host.findChildren<QAction *>(QStringLiteral("calctabddOpen")).size(), 1);
    }
    void helpAboutMenusAndSharedWindow()
    {
        Host host;
        QCOMPARE(initialize(host), 0);
        QCOMPARE(initialize(host), 0);
        QCOMPARE(host.findChildren<QAction *>(QStringLiteral("calctabddHelp")).size(), 1);
        QCOMPARE(host.findChildren<QAction *>(QStringLiteral("calctabddAbout")).size(), 1);
        QCOMPARE(host.plugins->actions().size(), 3);
        host.findChild<QAction *>(QStringLiteral("calctabddHelp"))->trigger();
        QPointer<QDialog> help = host.findChild<QDialog *>(QStringLiteral("calctabddHelpDialog"));
        QVERIFY(help && help->isVisible());
        QCOMPARE(host.creations, 0);
        help->hide();
        host.openAction()->trigger();
        host.page()->findChild<QPushButton *>(QStringLiteral("helpButton"))->click();
        QCOMPARE(host.findChildren<QDialog *>(QStringLiteral("calctabddHelpDialog")).size(), 1);
        QVERIFY(help->isVisible());
        auto *search = help->findChild<QLineEdit *>();
        search->setText(QStringLiteral("精度"));
        help->activateWindow();
        search->setFocus();
        QTRY_VERIFY(search->hasFocus());
        search->selectAll();
        host.findChild<QAction *>(QStringLiteral("calctabddRoute_actioncopy"))->trigger();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("精度"));
        QApplication::clipboard()->setText(QStringLiteral("平方根"));
        host.findChild<QAction *>(QStringLiteral("calctabddRoute_actionpaste"))->trigger();
        QCOMPARE(search->text(), QStringLiteral("平方根"));
        QVERIFY(host.input()->toPlainText().isEmpty());
        host.findChild<QAction *>(QStringLiteral("calctabddAbout"))->trigger();
        auto *about = host.findChild<QDialog *>(QStringLiteral("calctabddAboutDialog"));
        QVERIFY(about && about->isVisible());
        NddProcData data;
        QVERIFY(m_identify(&data));
        QVERIFY(about->findChild<QTextBrowser *>()->toPlainText().contains(data.version));
        QCOMPARE(host.ordinary->text(), QStringLiteral("普通文档，不得改动"));
    }
    void completionKeepsNativeDocumentClean()
    {
        Host host;
        QCOMPARE(initialize(host), 0);
        host.openAction()->trigger();
        host.activateWindow();
        host.input()->setFocus();
        QTRY_VERIFY(host.input()->hasFocus());
        auto *native = qobject_cast<QsciScintilla *>(host.tabs->currentWidget());
        QTest::keyClicks(host.input(), "2+@sq");
        auto *popup = host.input()->findChild<QCompleter *>()->popup();
        QTRY_VERIFY(popup->isVisible());
        QTest::keyClick(host.input(), Qt::Key_Tab);
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("2+sqrt()"));
        QTest::keyClicks(host.input(), "9");
        QTest::keyClick(host.input(), Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(host.findChild<QTextBrowser *>(QStringLiteral("recordResult"))->toPlainText(), QStringLiteral("= 5"));
        QCOMPARE(native->text(), QString());
        QVERIFY(!native->isModified());
        QTest::keyClicks(host.input(), "@");
        QTRY_VERIFY(popup->isVisible());
        host.tabs->setCurrentWidget(host.ordinary);
        QVERIFY(!popup->isVisible());
        host.tabs->setCurrentWidget(native);
        QPointer<QAbstractItemView> popupGuard = popup;
        host.closeCurrent();
        QVERIFY(popupGuard.isNull());
    }
    void nativeEmbeddingAndKeyIsolation()
    {
        Host host;
        QCOMPARE(initialize(host), 0);
        host.openAction()->trigger();
        QCOMPARE(host.tabs->count(), 2);
        auto *native = qobject_cast<QsciScintilla *>(host.tabs->currentWidget());
        QVERIFY(native);
        QVERIFY(native->isReadOnly());
        QVERIFY(host.page()->parentWidget() == native);
        QTRY_COMPARE(host.page()->geometry(), native->rect());
        QVERIFY(host.input());
        host.input()->setFocus();
        QTest::keyClicks(host.input(), "1+2*3");
        QTest::keyClick(host.input(), Qt::Key_Return);
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("1+2*3"));
        QVERIFY(host.findChildren<QTextBrowser *>(QStringLiteral("recordResult")).isEmpty());
        QTest::keyClick(host.input(), Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(host.findChild<QTextBrowser *>(QStringLiteral("recordResult"))->toPlainText(), QStringLiteral("= 7"));
        QTest::keyClicks(host.input(), "2+3");
        QTest::keyClick(host.input(), Qt::Key_Enter, Qt::ControlModifier | Qt::KeypadModifier);
        QCOMPARE(host.findChildren<QTextBrowser *>(QStringLiteral("recordResult")).size(), 2);
        QTest::keyClick(native->viewport(), Qt::Key_Return);
        QCOMPARE(native->text(), QString());
        QVERIFY(!native->isModified());
        QCOMPARE(host.ordinary->text(), QStringLiteral("普通文档，不得改动"));
        host.resize(650, 530);
        QTRY_COMPARE(host.page()->geometry(), native->rect());
        host.openAction()->trigger();
        QCOMPARE(host.creations, 1);
    }
    void pageBackgroundCoversNativeEditor()
    {
        QTemporaryDir directory;
        Host host;
        QCOMPARE(initialize(host), 0);
        host.openAction()->trigger();
        auto *native = qobject_cast<QsciScintilla *>(host.tabs->currentWidget());
        QVERIFY(native);
        // 鲜明的底层颜色让行号栏、当前行和正文的任何透出都可被像素检查发现。
        native->setMarginLineNumbers(0, true);
        native->setMarginWidth(0, 68);
        native->setMarginsBackgroundColor(QColor("#fd0099"));
        native->setPaper(QColor("#00a8fc"));
        native->setCaretLineVisible(true);
        native->setCaretLineBackgroundColor(QColor("#e800e8"));
        native->SendScintilla(QsciScintillaBase::SCI_SETCARETLINEVISIBLEALWAYS, 1);
        for (const auto &formula : {QStringLiteral("1+2"), QStringLiteral("2+3")})
        {
            host.input()->setPlainText(formula);
            host.page()->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        }
        QCOMPARE(host.page()->findChild<QLabel *>(QStringLiteral("recordCount"))->text(), QStringLiteral("2 条记录"));
        QVERIFY(selectSession(host, directory.filePath(QStringLiteral("background.calctabdd")), false));
        QWidget *page = host.page();
        auto *header = page->findChild<QWidget *>(QStringLiteral("calculatorHeader"));
        auto *composer = page->findChild<QWidget *>(QStringLiteral("formulaComposer"));
        auto *status = page->findChild<QLabel *>(QStringLiteral("sessionSaveStatus"));
        QVERIFY(header && composer && status && status->isVisible());
        const QString screenshots = qEnvironmentVariable("CALCTABDD_SCREENSHOT_DIR");
        if (!screenshots.isEmpty()) QVERIFY(QDir().mkpath(screenshots));
        for (bool dark : {false, true, false})
        {
            QPalette colors = host.palette();
            const QColor background(dark ? "#202329" : "#f0f0f0");
            const QColor base(dark ? "#292d34" : "#ffffff");
            colors.setColor(QPalette::Window, background);
            colors.setColor(QPalette::Base, base);
            colors.setColor(QPalette::Text, QColor(dark ? "#e4e8ef" : "#202329"));
            page->setPalette(colors);
            for (int width : {960, 560})
            {
                host.resize(width, 740);
                host.tabs->setCurrentWidget(host.ordinary);
                host.tabs->setCurrentWidget(native);
                QCoreApplication::processEvents();
                QTRY_COMPARE(page->geometry(), native->rect());
                const QImage image = native->grab().toImage();
                const auto colorAt = [&image, native](QWidget *widget, const QPoint &point) {
                    const QPoint position = widget->mapTo(native, point);
                    return image.pixelColor(qRound(position.x() * image.devicePixelRatio()),
                                            qRound(position.y() * image.devicePixelRatio()));
                };
                if (!screenshots.isEmpty())
                    QVERIFY(image.save(screenshots + QStringLiteral("/native-background-%1-%2.png")
                        .arg(dark ? QStringLiteral("dark") : QStringLiteral("light")).arg(width)));
                // 标题与输入区覆盖整行；透明状态标签下必须由页面绘制连续背景。
                QCOMPARE(colorAt(header, QPoint(8, 8)), base);
                QCOMPARE(colorAt(composer, QPoint(8, 8)), base);
                QCOMPARE(colorAt(status, QPoint(8, 4)), background);
                QCOMPARE(colorAt(status, QPoint(status->width() - 8, 4)), background);
            }
        }
        QVERIFY(native->isReadOnly());
        QCOMPARE(native->text(), QString());
        QVERIFY(!native->isModified());
        QCOMPARE(host.ordinary->text(), QStringLiteral("普通文档，不得改动"));
    }
    void switchingAndMenuRouting()
    {
        Host host;
        QCOMPARE(initialize(host), 0);
        auto *save = host.findChild<QAction *>(QStringLiteral("actionSave"));
        host.openAction()->trigger();
        auto *native = qobject_cast<QsciScintilla *>(host.tabs->currentWidget());
        QVERIFY(!save->isEnabled());
        QVERIFY(!host.edit->actions().contains(save));
        QApplication::clipboard()->setText(QStringLiteral("42+1"));
        host.findChild<QAction *>(QStringLiteral("calctabddRoute_actionpaste"))->trigger();
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("42+1"));
        QCOMPARE(host.hostEditCalls, 0);
        QTest::keyClick(host.input(), Qt::Key_S, Qt::ControlModifier);
        QCOMPARE(host.hostEditCalls, 0);
        QTest::keyClick(host.input(), Qt::Key_Return, Qt::ControlModifier);
        host.tabs->setCurrentWidget(host.ordinary);
        QVERIFY(!host.page()->isVisible());
        QVERIFY(save->isEnabled());
        QVERIFY(host.edit->actions().contains(save));
        save->trigger();
        QCOMPARE(host.hostEditCalls, 1);
        host.tabs->setCurrentWidget(native);
        QTRY_VERIFY(host.page()->isVisible());
        native->viewport()->setFocus();
        QTRY_VERIFY(host.input()->hasFocus());
        QCOMPARE(host.findChild<QTextBrowser *>(QStringLiteral("recordResult"))->toPlainText(), QStringLiteral("= 43"));
        QVERIFY(!native->isModified());
    }
    void lifecycleAndWindowsAreIndependent()
    {
        Host first;
        Host second;
        QCOMPARE(initialize(first), 0);
        QCOMPARE(initialize(second), 0);
        first.openAction()->trigger();
        second.openAction()->trigger();
        first.input()->setPlainText(QStringLiteral("123"));
        first.findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        QCOMPARE(first.findChildren<QTextBrowser *>(QStringLiteral("recordResult")).size(), 1);
        QCOMPARE(second.findChildren<QTextBrowser *>(QStringLiteral("recordResult")).size(), 0);
        QPointer<QWidget> page = first.page();
        QPointer<QWidget> editor = first.tabs->currentWidget();
        first.closeCurrent();
        QVERIFY(page.isNull());
        QVERIFY(editor.isNull());
        QVERIFY(second.page()->isVisible());
        first.openAction()->trigger();
        QVERIFY(first.page());
        QCOMPARE(first.findChildren<QTextBrowser *>(QStringLiteral("recordResult")).size(), 0);
    }
    void recordSessionsSurviveSwitchingAndResetOnReopen()
    {
        Host first;
        Host second;
        QCOMPARE(initialize(first), 0);
        QCOMPARE(initialize(second), 0);
        first.openAction()->trigger();
        second.openAction()->trigger();
        auto submit = [](Host &host, const QString &formula) {
            host.input()->setPlainText(formula);
            host.findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        };
        submit(first, QStringLiteral("6*7"));
        submit(first, QStringLiteral("1/0"));
        submit(second, QStringLiteral("ans+5"));
        auto *native = qobject_cast<QsciScintilla *>(first.tabs->currentWidget());
        first.tabs->setCurrentWidget(first.ordinary);
        first.tabs->setCurrentWidget(native);
        submit(first, QStringLiteral("ans+1"));
        QCOMPARE(first.findChildren<QTextBrowser *>(QStringLiteral("recordResult")).last()->toPlainText(), QStringLiteral("= 43"));
        QCOMPARE(second.findChildren<QTextBrowser *>(QStringLiteral("recordResult")).last()->toPlainText(), QStringLiteral("= 5"));
        QCOMPARE(first.findChildren<QLabel *>(QStringLiteral("recordNumber")).last()->text(), QStringLiteral("03"));
        first.findChildren<QPushButton *>(QStringLiteral("reuseFormula")).last()->click();
        QTest::keyClick(first.input(), Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(first.findChildren<QTextBrowser *>(QStringLiteral("recordResult")).last()->toPlainText(), QStringLiteral("= 44"));
        QVERIFY(native->text().isEmpty());
        QVERIFY(!native->isModified());
        first.closeCurrent();
        first.openAction()->trigger();
        submit(first, QStringLiteral("ans"));
        QCOMPARE(first.findChildren<QTextBrowser *>(QStringLiteral("recordResult")).size(), 1);
        QCOMPARE(first.findChild<QTextBrowser *>(QStringLiteral("recordResult"))->toPlainText(), QStringLiteral("= 0"));
        QCOMPARE(first.findChild<QLabel *>(QStringLiteral("recordNumber"))->text(), QStringLiteral("01"));
        submit(second, QStringLiteral("ans+1"));
        QCOMPARE(second.findChildren<QTextBrowser *>(QStringLiteral("recordResult")).last()->toPlainText(), QStringLiteral("= 6"));
        QCOMPARE(second.findChildren<QLabel *>(QStringLiteral("recordNumber")).last()->text(), QStringLiteral("02"));
        QCOMPARE(first.ordinary->text(), QStringLiteral("普通文档，不得改动"));
        QCOMPARE(second.ordinary->text(), QStringLiteral("普通文档，不得改动"));
    }
    void historyActionsKeepHostAndOtherWindowsIsolated()
    {
        Host first;
        Host second;
        QCOMPARE(initialize(first), 0);
        QCOMPARE(initialize(second), 0);
        first.openAction()->trigger();
        second.openAction()->trigger();
        first.activateWindow();
        first.input()->setFocus();
        QTRY_VERIFY(first.input()->hasFocus());
        first.input()->setPlainText(QStringLiteral("0.1+0.2"));
        QTest::keyClick(first.input(), Qt::Key_Return, Qt::ControlModifier);
        first.page()->findChild<QAction *>(QStringLiteral("copyValue"))->trigger();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("0.3"));
        first.page()->findChild<QAction *>(QStringLiteral("copyCalculation"))->trigger();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("0.1+0.2\n= 0.3"));
        first.input()->setPlainText(QStringLiteral("-2"));
        QTest::keyClick(first.input(), Qt::Key_Return, Qt::ControlModifier);
        first.input()->setPlainText(QStringLiteral("99^2"));
        QTextCursor cursor = first.input()->textCursor();
        cursor.setPosition(0);
        cursor.setPosition(2, QTextCursor::KeepAnchor);
        first.input()->setTextCursor(cursor);
        first.page()->findChildren<QAction *>(QStringLiteral("insertResult")).last()->trigger();
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("(-2)^2"));
        first.findChild<QAction *>(QStringLiteral("calctabddRoute_actionundo"))->trigger();
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("99^2"));
        first.findChild<QAction *>(QStringLiteral("calctabddRoute_actionredo"))->trigger();
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("(-2)^2"));
        QTest::keyClick(first.input(), Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(first.findChildren<QTextBrowser *>(QStringLiteral("recordResult")).last()->toPlainText(), QStringLiteral("= 4"));
        auto *native = qobject_cast<QsciScintilla *>(first.tabs->currentWidget());
        QVERIFY(native->text().isEmpty());
        QVERIFY(!native->isModified());
        QCOMPARE(first.hostEditCalls, 0);
        QVERIFY(second.input()->toPlainText().isEmpty());
        QVERIFY(second.page()->findChildren<QToolButton *>(QStringLiteral("recordActions")).isEmpty());
        first.tabs->setCurrentWidget(first.ordinary);
        QVERIFY(first.findChild<QAction *>(QStringLiteral("actioncopy"))->isEnabled());
        first.tabs->setCurrentWidget(native);
        first.page()->findChild<QAction *>(QStringLiteral("copyValue"))->trigger();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("0.3"));
        QPointer<QToolButton> menuOwner = first.page()->findChild<QToolButton *>(QStringLiteral("recordActions"));
        first.closeCurrent();
        QVERIFY(menuOwner.isNull());
        first.openAction()->trigger();
        QVERIFY(first.page()->findChildren<QToolButton *>(QStringLiteral("recordActions")).isEmpty());
        QCOMPARE(first.ordinary->text(), QStringLiteral("普通文档，不得改动"));
        QCOMPARE(second.ordinary->text(), QStringLiteral("普通文档，不得改动"));
    }
    void programmerCopyAndCrossModeInsertionStayInsideCalculator()
    {
        Host first, second;
        QCOMPARE(initialize(first), 0);
        QCOMPARE(initialize(second), 0);
        first.openAction()->trigger();
        second.openAction()->trigger();
        first.activateWindow();
        first.input()->setFocus();
        QTRY_VERIFY(first.input()->hasFocus());
        const auto submit = [&first](const QString &text) {
            first.input()->setPlainText(text);
            first.page()->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        };
        submit(QStringLiteral("18446744073709549568+sin(0)"));
        auto *mathInsert = first.page()->findChild<QAction *>(QStringLiteral("insertResult"));
        QVERIFY(mathInsert);
        first.page()->findChild<QAction *>(QStringLiteral("programmerCalculationMode"))->trigger();
        auto *width = first.page()->findChild<QComboBox *>(QStringLiteral("programmerBitWidth"));
        auto *type = first.page()->findChild<QComboBox *>(QStringLiteral("programmerIntegerType"));
        width->setCurrentIndex(width->findData(64));
        first.input()->setPlainText(QStringLiteral("0+"));
        first.input()->moveCursor(QTextCursor::End);
        mathInsert->trigger();
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("0+18446744073709549568"));
        first.findChild<QAction *>(QStringLiteral("calctabddRoute_actionundo"))->trigger();
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("0+"));
        first.findChild<QAction *>(QStringLiteral("calctabddRoute_actionredo"))->trigger();
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("0+18446744073709549568"));
        first.page()->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        QCOMPARE(first.page()->findChildren<QTextBrowser *>(QStringLiteral("recordResult")).last()->toPlainText(),
                 QStringLiteral("= 18446744073709549568"));
        width->setCurrentIndex(width->findData(8));
        type->setCurrentIndex(1);
        submit(QStringLiteral("127+1"));
        auto *more = first.page()->findChildren<QToolButton *>(QStringLiteral("recordActions")).last();
        QVERIFY(more && more->isVisible());
        more->findChild<QAction *>(QStringLiteral("copyValue"))->trigger();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("-128"));
        more->findChild<QAction *>(QStringLiteral("copyHex"))->trigger();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("0x80"));
        more->findChild<QAction *>(QStringLiteral("copyBin"))->trigger();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("0b10000000"));
        more->findChild<QAction *>(QStringLiteral("copyOct"))->trigger();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("0o200"));
        more->findChild<QAction *>(QStringLiteral("copyCalculation"))->trigger();
        QCOMPARE(QApplication::clipboard()->text(),
                 QStringLiteral("程序员 · 8 位 · 有符号\n127+1\nDEC  -128\nHEX  0x80\nBIN  1000 0000\nOCT  0o200\n含 8 位回绕"));
        auto *insert = more->findChild<QAction *>(QStringLiteral("insertResult"));
        QVERIFY(insert);
        first.page()->findChild<QAction *>(QStringLiteral("normalCalculationMode"))->trigger();
        first.input()->setPlainText(QStringLiteral("99^2"));
        QTextCursor cursor = first.input()->textCursor();
        cursor.setPosition(2);
        cursor.setPosition(0, QTextCursor::KeepAnchor);
        first.input()->setTextCursor(cursor);
        insert->trigger();
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("(-128)^2"));
        first.findChild<QAction *>(QStringLiteral("calctabddRoute_actionundo"))->trigger();
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("99^2"));
        first.findChild<QAction *>(QStringLiteral("calctabddRoute_actionredo"))->trigger();
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("(-128)^2"));
        first.page()->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        QCOMPARE(first.page()->findChildren<QTextBrowser *>(QStringLiteral("recordResult")).last()->toPlainText(), QStringLiteral("= 16384"));
        first.page()->findChild<QAction *>(QStringLiteral("programmerCalculationMode"))->trigger();
        width->setCurrentIndex(width->findData(16));
        type->setCurrentIndex(0);
        first.input()->setPlainText(QStringLiteral("123"));
        first.input()->selectAll();
        insert->trigger();
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("123"));
        QCOMPARE(first.input()->textCursor().selectedText(), QStringLiteral("123"));
        QCOMPARE(first.page()->findChildren<QTextBrowser *>(QStringLiteral("recordResult")).size(), 4);
        QVERIFY(first.page()->findChild<QLabel *>(QStringLiteral("calculationStatus"))->text().contains(QStringLiteral("无法插入")));
        QVERIFY(second.input()->toPlainText().isEmpty());
        QVERIFY(second.page()->findChildren<QTextBrowser *>(QStringLiteral("recordResult")).isEmpty());
        auto *native = qobject_cast<QsciScintilla *>(first.tabs->currentWidget());
        QVERIFY(native->text().isEmpty());
        QVERIFY(!native->isModified());
        QCOMPARE(first.hostEditCalls, 0);
        QCOMPARE(first.ordinary->text(), QStringLiteral("普通文档，不得改动"));
        QCOMPARE(second.ordinary->text(), QStringLiteral("普通文档，不得改动"));
        QPointer<QToolButton> owner = more;
        first.closeCurrent();
        QVERIFY(owner.isNull());
        first.openAction()->trigger();
        QVERIFY(first.page()->findChildren<QToolButton *>(QStringLiteral("recordActions")).isEmpty());
    }
    void diagnosticRangesStayInsideCalculatorInput()
    {
        Host first;
        Host second;
        QCOMPARE(initialize(first), 0);
        QCOMPARE(initialize(second), 0);
        first.openAction()->trigger();
        second.openAction()->trigger();
        first.input()->setPlainText(QStringLiteral("42"));
        first.findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        second.input()->setPlainText(QStringLiteral("第二窗口草稿"));
        first.activateWindow();
        first.input()->setFocus();
        QTRY_VERIFY(first.input()->hasFocus());
        first.input()->setPlainText(QStringLiteral(" \n ln(0) "));
        QTest::keyClick(first.input(), Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(first.input()->extraSelections().size(), 1);
        QCOMPARE(first.input()->extraSelections().first().cursor.selectedText(), QStringLiteral("0"));
        QCOMPARE(first.input()->textCursor().position(), 6);
        QVERIFY(first.page()->findChild<QLabel *>(QStringLiteral("calculationStatus"))->text().contains(QStringLiteral("第 2 行，第 5 列")));
        QVERIFY(second.input()->extraSelections().isEmpty());
        QCOMPARE(second.input()->toPlainText(), QStringLiteral("第二窗口草稿"));
        auto *native = qobject_cast<QsciScintilla *>(first.tabs->currentWidget());
        QVERIFY(native);
        first.tabs->setCurrentWidget(first.ordinary);
        first.tabs->setCurrentWidget(native);
        QTRY_VERIFY(first.input()->hasFocus());
        QCOMPARE(first.input()->extraSelections().size(), 1);
        QTest::keyClick(first.input(), Qt::Key_Delete);
        QTest::keyClicks(first.input(), "1");
        QVERIFY(first.input()->extraSelections().isEmpty());
        QCOMPARE(first.input()->toPlainText(), QStringLiteral(" \n ln(1) "));
        first.findChild<QAction *>(QStringLiteral("calctabddRoute_actionundo"))->trigger();
        QVERIFY(first.input()->extraSelections().isEmpty());
        first.input()->setPlainText(QStringLiteral("ans+1"));
        QTest::keyClick(first.input(), Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(first.findChildren<QTextBrowser *>(QStringLiteral("recordResult")).last()->toPlainText(), QStringLiteral("= 43"));
        QVERIFY(native->text().isEmpty());
        QVERIFY(!native->isModified());
        QCOMPARE(first.hostEditCalls, 0);
        first.closeCurrent();
        first.openAction()->trigger();
        QVERIFY(first.input()->extraSelections().isEmpty());
        QVERIFY(first.input()->accessibleDescription().isEmpty());
        QCOMPARE(second.input()->toPlainText(), QStringLiteral("第二窗口草稿"));
        QCOMPARE(first.ordinary->text(), QStringLiteral("普通文档，不得改动"));
        QCOMPARE(second.ordinary->text(), QStringLiteral("普通文档，不得改动"));
    }
    void historyRecallKeepsWindowDraftsAndNativeBuffersIndependent()
    {
        Host first;
        Host second;
        QCOMPARE(initialize(first), 0);
        QCOMPARE(initialize(second), 0);
        first.openAction()->trigger();
        second.openAction()->trigger();
        first.input()->setPlainText(QStringLiteral("6*7"));
        first.findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        second.input()->setPlainText(QStringLiteral("100"));
        second.findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        first.input()->setPlainText(QStringLiteral("第一份草稿"));
        second.input()->setPlainText(QStringLiteral("第二份草稿"));
        first.activateWindow();
        first.input()->setFocus();
        QTRY_VERIFY(first.input()->hasFocus());
        QTest::keyClick(first.input(), Qt::Key_Up, Qt::AltModifier);
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("6*7"));
        QCOMPARE(second.input()->toPlainText(), QStringLiteral("第二份草稿"));
        auto *native = qobject_cast<QsciScintilla *>(first.tabs->currentWidget());
        first.tabs->setCurrentWidget(first.ordinary);
        first.tabs->setCurrentWidget(native);
        QTRY_VERIFY(first.input()->hasFocus());
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("6*7"));
        QTest::keyClicks(first.input(), "+1");
        QTest::keyClick(first.input(), Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(first.findChildren<QTextBrowser *>(QStringLiteral("recordResult")).last()->toPlainText(), QStringLiteral("= 43"));
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("第一份草稿"));
        second.activateWindow();
        second.input()->setFocus();
        QTRY_VERIFY(second.input()->hasFocus());
        QTest::keyClick(second.input(), Qt::Key_Up, Qt::AltModifier);
        QCOMPARE(second.input()->toPlainText(), QStringLiteral("100"));
        QVERIFY(native->text().isEmpty());
        QVERIFY(!native->isModified());
        first.closeCurrent();
        first.openAction()->trigger();
        first.activateWindow();
        first.input()->setFocus();
        QTRY_VERIFY(first.input()->hasFocus());
        QTest::keyClick(first.input(), Qt::Key_Up, Qt::AltModifier);
        QVERIFY(first.input()->toPlainText().isEmpty());
        second.activateWindow();
        second.input()->setFocus();
        QTRY_VERIFY(second.input()->hasFocus());
        QTest::keyClick(second.input(), Qt::Key_Down, Qt::AltModifier);
        QCOMPARE(second.input()->toPlainText(), QStringLiteral("第二份草稿"));
        QCOMPARE(first.ordinary->text(), QStringLiteral("普通文档，不得改动"));
        QCOMPARE(second.ordinary->text(), QStringLiteral("普通文档，不得改动"));
    }
    void historyShortcutOverridesHostOnlyInInput()
    {
        Host host;
        auto *conflict = host.edit->addAction(QStringLiteral("宿主 Alt+Up 命令"));
        conflict->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Up));
        connect(conflict, &QAction::triggered, &host, [&host]() { ++host.hostEditCalls; });
        QCOMPARE(initialize(host), 0);
        host.openAction()->trigger();
        host.activateWindow();
        host.input()->setFocus();
        QTRY_VERIFY(host.input()->hasFocus());
        host.input()->setPlainText(QStringLiteral("42"));
        QTest::keyClick(host.input(), Qt::Key_Return, Qt::ControlModifier);
        host.input()->setPlainText(QStringLiteral("draft"));
        QTest::keyClick(host.input(), Qt::Key_Up, Qt::AltModifier);
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("42"));
        QCOMPARE(host.hostEditCalls, 0);
        QTest::keyClick(host.input(), Qt::Key_Down, Qt::AltModifier);
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("draft"));
        host.input()->setPlainText(QStringLiteral("@p"));
        host.input()->moveCursor(QTextCursor::End);
        auto *popup = host.input()->findChild<QCompleter *>()->popup();
        QTRY_VERIFY(popup->isVisible());
        QTest::keyClick(popup, Qt::Key_Up, Qt::AltModifier);
        QCOMPARE(host.hostEditCalls, 0);
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("@p"));
        QTest::keyClick(popup, Qt::Key_Escape);
        host.input()->setPlainText(QStringLiteral("9+"));
        host.input()->moveCursor(QTextCursor::End);
        QInputMethodEvent preedit(QStringLiteral("中"), {});
        QApplication::sendEvent(host.input(), &preedit);
        QTest::keyClick(host.input(), Qt::Key_Up, Qt::AltModifier);
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("9+"));
        QCOMPARE(host.hostEditCalls, 0);
        QInputMethodEvent finish;
        QApplication::sendEvent(host.input(), &finish);
        QTest::keyClick(host.input(), Qt::Key_Up, Qt::AltModifier);
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("42"));
        host.tabs->setCurrentWidget(host.ordinary);
        host.ordinary->setFocus();
        QTRY_VERIFY(host.ordinary->hasFocus());
        QTest::keyClick(host.ordinary, Qt::Key_Up, Qt::AltModifier);
        QCOMPARE(host.hostEditCalls, 1);
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("42"));
        QCOMPARE(host.ordinary->text(), QStringLiteral("普通文档，不得改动"));
    }
    void clearSessionKeepsOtherWindowAndNativeBuffersIndependent()
    {
        Host first;
        Host second;
        QCOMPARE(initialize(first), 0);
        QCOMPARE(initialize(second), 0);
        first.openAction()->trigger();
        second.openAction()->trigger();
        first.input()->setPlainText(QStringLiteral("42"));
        first.findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        second.input()->setPlainText(QStringLiteral("100"));
        second.findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        first.input()->setPlainText(QStringLiteral("ans+1"));
        second.input()->setPlainText(QStringLiteral("second draft"));
        first.activateWindow();
        first.input()->setFocus();
        QTRY_VERIFY(first.input()->hasFocus());
        QTest::keyClick(first.input(), Qt::Key_Up, Qt::AltModifier);
        QTest::keyClicks(first.input(), "+9");
        auto *native = qobject_cast<QsciScintilla *>(first.tabs->currentWidget());
        auto *clear = first.page()->findChild<QPushButton *>(QStringLiteral("clearSessionButton"));
        QTest::mouseClick(clear, Qt::LeftButton);
        auto *dialog = first.page()->findChild<QDialog *>(QStringLiteral("clearSessionConfirmation"));
        QVERIFY(dialog && dialog->isVisible());
        QCOMPARE(dialog->windowModality(), Qt::WindowModal);
        // 当前窗口确认期间，另一个宿主仍可正常接收键盘并计算。
        second.activateWindow();
        second.input()->setFocus();
        QTRY_VERIFY(second.input()->hasFocus());
        second.input()->setPlainText(QStringLiteral("ans+2"));
        QTest::keyClick(second.input(), Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(second.findChildren<QTextBrowser *>(QStringLiteral("recordResult")).last()->toPlainText(), QStringLiteral("= 102"));
        second.input()->setPlainText(QStringLiteral("second draft"));
        first.findChild<QAction *>(QStringLiteral("calctabddRoute_actioncut"))->trigger();
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("42+9"));
        dialog->activateWindow();
        QTest::mouseClick(dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok), Qt::LeftButton);
        QVERIFY(first.page()->findChildren<QTextBrowser *>(QStringLiteral("recordResult")).isEmpty());
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("ans+1"));
        QCOMPARE(second.input()->toPlainText(), QStringLiteral("second draft"));
        QCOMPARE(second.findChildren<QTextBrowser *>(QStringLiteral("recordResult")).size(), 2);
        first.activateWindow();
        first.input()->setFocus();
        QTRY_VERIFY(first.input()->hasFocus());
        QTest::keyClick(first.input(), Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(first.findChild<QTextBrowser *>(QStringLiteral("recordResult"))->toPlainText(), QStringLiteral("= 1"));
        QCOMPARE(first.findChild<QLabel *>(QStringLiteral("recordNumber"))->text(), QStringLiteral("01"));
        QVERIFY(native->text().isEmpty());
        QVERIFY(!native->isModified());
        QCOMPARE(first.hostEditCalls, 0);
        first.tabs->setCurrentWidget(first.ordinary);
        QVERIFY(first.findChild<QAction *>(QStringLiteral("actionSave"))->isEnabled());
        first.tabs->setCurrentWidget(native);
        first.closeCurrent();
        first.openAction()->trigger();
        QVERIFY(first.page()->findChildren<QTextBrowser *>(QStringLiteral("recordResult")).isEmpty());
        QVERIFY(!first.page()->findChild<QPushButton *>(QStringLiteral("clearSessionButton"))->isEnabled());
        QCOMPARE(first.ordinary->text(), QStringLiteral("普通文档，不得改动"));
        QCOMPARE(second.ordinary->text(), QStringLiteral("普通文档，不得改动"));
        auto *secondNative = qobject_cast<QsciScintilla *>(second.tabs->currentWidget());
        QVERIFY(secondNative->text().isEmpty());
        QVERIFY(!secondNative->isModified());
    }
    void hidingPageCancelsClearConfirmation()
    {
        Host host;
        QCOMPARE(initialize(host), 0);
        host.openAction()->trigger();
        host.input()->setPlainText(QStringLiteral("42"));
        host.findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        host.input()->setPlainText(QStringLiteral("ans+1"));
        auto *native = host.tabs->currentWidget();
        host.page()->findChild<QPushButton *>(QStringLiteral("clearSessionButton"))->click();
        QPointer<QDialog> dialog = host.page()->findChild<QDialog *>(QStringLiteral("clearSessionConfirmation"));
        QVERIFY(dialog && dialog->isVisible());
        host.tabs->setCurrentWidget(host.ordinary);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(dialog.isNull());
        host.tabs->setCurrentWidget(native);
        QCOMPARE(host.findChild<QTextBrowser *>(QStringLiteral("recordResult"))->toPlainText(), QStringLiteral("= 42"));
        QCOMPARE(host.input()->toPlainText(), QStringLiteral("ans+1"));
        host.findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        QCOMPARE(host.findChildren<QTextBrowser *>(QStringLiteral("recordResult")).last()->toPlainText(), QStringLiteral("= 43"));
    }
    void destroyingPageWithClearConfirmationIsSafe()
    {
        auto *host = new Host;
        QCOMPARE(initialize(*host), 0);
        host->openAction()->trigger();
        host->input()->setPlainText(QStringLiteral("42"));
        host->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        host->page()->findChild<QPushButton *>(QStringLiteral("clearSessionButton"))->click();
        QPointer<QDialog> dialog = host->page()->findChild<QDialog *>(QStringLiteral("clearSessionConfirmation"));
        QVERIFY(dialog);
        host->closeCurrent();
        QVERIFY(dialog.isNull());
        host->openAction()->trigger();
        host->input()->setPlainText(QStringLiteral("ans+1"));
        host->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        QCOMPARE(host->findChild<QTextBrowser *>(QStringLiteral("recordResult"))->toPlainText(), QStringLiteral("= 1"));
        host->page()->findChild<QPushButton *>(QStringLiteral("clearSessionButton"))->click();
        dialog = host->page()->findChild<QDialog *>(QStringLiteral("clearSessionConfirmation"));
        QVERIFY(dialog);
        delete host;
        QCoreApplication::processEvents();
        QVERIFY(dialog.isNull());
    }
    void exportUsesCurrentWindowAndKeepsNativeBuffersClean_data()
    {
        QTest::addColumn<bool>("programmer");
        QTest::newRow("math") << false;
        QTest::newRow("mixed") << true;
    }
    void exportUsesCurrentWindowAndKeepsNativeBuffersClean()
    {
        QFETCH(bool, programmer);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        Host first;
        Host second;
        QCOMPARE(initialize(first), 0);
        QCOMPARE(initialize(second), 0);
        first.openAction()->trigger();
        second.openAction()->trigger();
        first.input()->setPlainText(QStringLiteral("42"));
        first.findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        if (programmer)
        {
            first.page()->findChild<QAction *>(QStringLiteral("programmerCalculationMode"))->trigger();
            auto *width = first.page()->findChild<QComboBox *>(QStringLiteral("programmerBitWidth"));
            width->setCurrentIndex(width->findData(8));
            first.page()->findChild<QComboBox *>(QStringLiteral("programmerIntegerType"))->setCurrentIndex(1);
            first.input()->setPlainText(QStringLiteral("0xFF"));
            first.page()->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
            width->setCurrentIndex(width->findData(64));
            first.page()->findChild<QComboBox *>(QStringLiteral("programmerIntegerType"))->setCurrentIndex(0);
        }
        second.input()->setPlainText(QStringLiteral("100"));
        second.findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        first.input()->setPlainText(QStringLiteral("ans+1"));
        auto *native = qobject_cast<QsciScintilla *>(first.tabs->currentWidget());
        first.page()->findChild<QAction *>(QStringLiteral("exportMarkdown"))->trigger();
        QPointer<QFileDialog> dialog = first.page()->findChild<QFileDialog *>(QStringLiteral("exportHistoryDialog"));
        QVERIFY(dialog && dialog->isVisible());
        QCOMPARE(dialog->windowModality(), Qt::WindowModal);
        second.activateWindow();
        second.input()->setFocus();
        QTRY_VERIFY(second.input()->hasFocus());
        second.input()->setPlainText(QStringLiteral("ans+2"));
        QTest::keyClick(second.input(), Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(second.findChildren<QTextBrowser *>(QStringLiteral("recordResult")).last()->toPlainText(), QStringLiteral("= 102"));
        second.input()->setPlainText(QStringLiteral("第二窗口草稿"));
        first.findChild<QAction *>(QStringLiteral("calctabddRoute_actioncut"))->trigger();
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("ans+1"));
        dialog->setDirectory(directory.path());
        dialog->findChild<QLineEdit *>(QStringLiteral("fileNameEdit"))->setText(QStringLiteral("第一窗口.md"));
        dialog->activateWindow();
        QTest::mouseClick(dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save), Qt::LeftButton);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(dialog.isNull());
        QFile file(directory.filePath(QStringLiteral("第一窗口.md")));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray contents = file.readAll();
        QVERIFY(contents.startsWith("# CalcTabdd"));
        QVERIFY(contents.contains("42\n= 42"));
        if (programmer)
            QVERIFY(QString::fromUtf8(contents).contains(QStringLiteral("程序员 · 8 位 · 有符号\n0xFF\nDEC  -1\nHEX  0xFF\nBIN  1111 1111\nOCT  0o377")));
        QVERIFY(!contents.contains("100"));
        QVERIFY(!contents.contains("102"));
        QVERIFY(!contents.contains("ans+1"));
        QCOMPARE(first.input()->toPlainText(), QStringLiteral("ans+1"));
        if (programmer)
        {
            first.page()->findChild<QAction *>(QStringLiteral("normalCalculationMode"))->trigger();
            first.input()->setPlainText(QStringLiteral("ans+1"));
        }
        first.findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        QCOMPARE(first.findChildren<QTextBrowser *>(QStringLiteral("recordResult")).last()->toPlainText(), QStringLiteral("= 43"));
        QCOMPARE(second.input()->toPlainText(), QStringLiteral("第二窗口草稿"));
        QCOMPARE(second.findChildren<QTextBrowser *>(QStringLiteral("recordResult")).size(), 2);
        QVERIFY(native->text().isEmpty());
        QVERIFY(!native->isModified());
        QCOMPARE(first.hostEditCalls, 0);
        first.tabs->setCurrentWidget(first.ordinary);
        QVERIFY(first.findChild<QAction *>(QStringLiteral("actionSave"))->isEnabled());
        QCOMPARE(first.ordinary->text(), QStringLiteral("普通文档，不得改动"));
        QCOMPARE(second.ordinary->text(), QStringLiteral("普通文档，不得改动"));
        auto *secondNative = qobject_cast<QsciScintilla *>(second.tabs->currentWidget());
        QVERIFY(secondNative->text().isEmpty());
        QVERIFY(!secondNative->isModified());
    }
    void exportDialogsFollowPageLifetime_data()
    {
        QTest::addColumn<bool>("overwrite");
        QTest::addColumn<int>("closeMode");
        for (const bool overwrite : {false, true})
        {
            QTest::newRow(overwrite ? "overwrite-switch" : "file-switch") << overwrite << 0;
            QTest::newRow(overwrite ? "overwrite-close-tab" : "file-close-tab") << overwrite << 1;
            QTest::newRow(overwrite ? "overwrite-close-window" : "file-close-window") << overwrite << 2;
        }
    }
    void exportDialogsFollowPageLifetime()
    {
        QFETCH(bool, overwrite);
        QFETCH(int, closeMode);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("result.txt"));
        QFile original(path);
        QVERIFY(original.open(QIODevice::WriteOnly));
        original.write("old file");
        original.close();
        auto *host = new Host;
        QCOMPARE(initialize(*host), 0);
        host->openAction()->trigger();
        host->input()->setPlainText(QStringLiteral("42"));
        host->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        host->input()->setPlainText(QStringLiteral("ans+1"));
        auto *native = host->tabs->currentWidget();
        host->page()->findChild<QAction *>(QStringLiteral("exportText"))->trigger();
        auto *fileDialog = host->page()->findChild<QFileDialog *>(QStringLiteral("exportHistoryDialog"));
        QVERIFY(fileDialog);
        QPointer<QDialog> dialog = fileDialog;
        if (overwrite)
        {
            fileDialog->setDirectory(directory.path());
            fileDialog->findChild<QLineEdit *>(QStringLiteral("fileNameEdit"))->setText(QStringLiteral("result.txt"));
            fileDialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
            dialog = host->page()->findChild<QDialog *>(QStringLiteral("exportOverwriteConfirmation"));
            QVERIFY(dialog);
        }
        if (closeMode == 0) host->tabs->setCurrentWidget(host->ordinary);
        else if (closeMode == 1) host->closeCurrent();
        else { delete host; host = nullptr; }
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(dialog.isNull());
        QVERIFY(original.open(QIODevice::ReadOnly));
        QCOMPARE(original.readAll(), QByteArray("old file"));
        if (host)
        {
            if (closeMode == 0) host->tabs->setCurrentWidget(native);
            else host->openAction()->trigger();
            QVERIFY(!host->page()->findChild<QFileDialog *>());
            if (closeMode == 0)
            {
                QCOMPARE(host->input()->toPlainText(), QStringLiteral("ans+1"));
                host->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
                QCOMPARE(host->findChildren<QTextBrowser *>(QStringLiteral("recordResult")).last()->toPlainText(), QStringLiteral("= 43"));
            }
            else
            {
                QVERIFY(host->page()->findChildren<QTextBrowser *>(QStringLiteral("recordResult")).isEmpty());
                QVERIFY(!host->page()->findChild<QToolButton *>(QStringLiteral("exportHistoryButton"))->isEnabled());
            }
            delete host;
        }
    }
    void failedCreationPreservesExistingDocument()
    {
        Host host;
        host.failCreate = true;
        QCOMPARE(initialize(host), 0);
        host.openAction()->trigger();
        QCOMPARE(host.tabs->count(), 1);
        QVERIFY(!host.page());
        QVERIFY(!host.ordinary->isReadOnly());
        QCOMPARE(host.ordinary->text(), QStringLiteral("普通文档，不得改动"));
    }
    void reopenBeforeOldEditorIsDeleted()
    {
        Host host;
        QCOMPARE(initialize(host), 0);
        host.openAction()->trigger();
        QPointer<QWidget> previous = host.tabs->currentWidget();
        host.tabs->removeTab(host.tabs->currentIndex());
        previous->deleteLater();
        host.openAction()->trigger();
        auto *current = host.tabs->currentWidget();
        QVERIFY(current != previous);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(previous.isNull());
        auto *input = current->findChild<QPlainTextEdit *>(QStringLiteral("formulaInput"));
        QVERIFY(input);
        input->setPlainText(QStringLiteral("6*7"));
        QTest::keyClick(input, Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(current->findChild<QTextBrowser *>(QStringLiteral("recordResult"))->toPlainText(), QStringLiteral("= 42"));
        host.openAction()->trigger();
        QCOMPARE(host.creations, 2);
    }
    void windowDestructionWithPendingCallbacks()
    {
        auto *host = new Host;
        QCOMPARE(initialize(*host), 0);
        host->openAction()->trigger();
        host->input()->setPlainText(QStringLiteral("123"));
        host->findChild<QPushButton *>(QStringLiteral("calculateButton"))->click();
        QPointer<QWidget> page = host->page();
        delete host;
        QCoreApplication::processEvents();
        QVERIFY(page.isNull());
    }
    void pageModeAndHelpShortcutsOverrideHostBindings()
    {
        Host host;
        auto *hostAlt1 = new QAction(QStringLiteral("HostFold1"), &host);
        hostAlt1->setShortcut(QKeySequence(Qt::ALT + Qt::Key_1));
        int hostAlt1Calls = 0;
        connect(hostAlt1, &QAction::triggered, &host, [&]() { ++hostAlt1Calls; });
        host.addAction(hostAlt1);

        QCOMPARE(initialize(host), 0);
        host.openAction()->trigger();
        auto *native = qobject_cast<QsciScintilla *>(host.tabs->currentWidget());
        QVERIFY(native);
        host.resize(420, 580);
        auto *overflow = host.page()->findChild<QToolButton *>(QStringLiteral("headerMoreButton"));
        QVERIFY(overflow);
        QTRY_VERIFY(overflow->isVisible());
        QTRY_COMPARE(host.page()->geometry(), native->rect());
        host.activateWindow();
        host.input()->setFocus();
        QTRY_VERIFY(host.input()->hasFocus());

        QTest::keyClick(host.input(), Qt::Key_3, Qt::AltModifier);
        QCOMPARE(hostAlt1Calls, 0);
        QVERIFY(host.page()->findChild<QToolButton *>(QStringLiteral("programmerModeButton"))->isChecked());

        QTest::keyClick(host.input(), Qt::Key_1, Qt::AltModifier);
        QCOMPARE(hostAlt1Calls, 0);
        QVERIFY(host.page()->findChild<QToolButton *>(QStringLiteral("normalModeButton"))->isChecked());

        QTest::keyClick(host.input(), Qt::Key_F1);
        QPointer<QDialog> help = host.findChild<QDialog *>(QStringLiteral("calctabddHelpDialog"));
        QVERIFY(help && help->isVisible());
        help->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

        host.tabs->setCurrentWidget(host.ordinary);
        host.ordinary->setFocus();
        QTRY_VERIFY(host.ordinary->hasFocus());
        QTest::keyClick(host.ordinary, Qt::Key_1, Qt::AltModifier);
        QCOMPARE(hostAlt1Calls, 1);
        host.tabs->setCurrentWidget(native);
        QTRY_VERIFY(host.input()->hasFocus());
        host.resize(960, 740);
        QTRY_VERIFY(!overflow->isVisible());
        QTRY_COMPARE(host.page()->geometry(), native->rect());
        QVERIFY(host.page()->findChild<QPushButton *>(QStringLiteral("helpButton"))->isVisible());
        QCOMPARE(host.ordinary->text(), QStringLiteral("普通文档，不得改动"));
    }
};
QTEST_MAIN(PluginTests)
#include "plugin_tests.moc"
