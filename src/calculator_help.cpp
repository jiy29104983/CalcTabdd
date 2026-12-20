#include "calculator_help.h"
#include "calculator_style.h"
#include "calculation_catalog.h"

#include <QDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QFontMetrics>
#include <QScopedValueRollback>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTextDocument>
#include <QVBoxLayout>
#include <functional>

namespace {
class InformationDialog : public QDialog
{
public:
    explicit InformationDialog(QWidget *owner) : QDialog(owner)
    {
        setAttribute(Qt::WA_WindowPropagation, true);
        setPalette(owner->palette());
        applyPalette();
    }
    void fitToScreen(const QSize &preferred)
    {
        const QSize available = screen() ? screen()->availableGeometry().size() : QSize(1024, 768);
        resize(preferred.boundedTo(available - QSize(40, 60)));
    }
    void setRefreshCallback(std::function<void()> callback)
    {
        m_refresh = std::move(callback);
        if (m_refresh) m_refresh();
    }
protected:
    void changeEvent(QEvent *event) override
    {
        QDialog::changeEvent(event);
        if (event->type() == QEvent::PaletteChange || event->type() == QEvent::ApplicationPaletteChange)
            applyPalette();
    }
private:
    void applyPalette()
    {
        if (m_applying) return;
        QScopedValueRollback<bool> applying(m_applying, true);
        CalculatorStyle::applyDialog(this, palette());
        if (m_refresh) m_refresh();
    }
    std::function<void()> m_refresh;
    bool m_applying = false;
};

void present(QDialog *dialog)
{
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}
}

void showCalculatorHelp(QWidget *owner, bool programmer)
{
    if (!owner) return;
    auto *existing = owner->findChild<QDialog *>(QStringLiteral("calctabddHelpDialog"), Qt::FindDirectChildrenOnly);
    if (existing)
    {
        existing->findChild<QComboBox *>(QStringLiteral("helpMode"))->setCurrentIndex(programmer ? 1 : 0);
        present(existing);
        return;
    }
    auto *dialog = new InformationDialog(owner);
    dialog->setObjectName(QStringLiteral("calctabddHelpDialog"));
    dialog->setWindowTitle(QStringLiteral("CalcTabdd · 运算与精度帮助"));
    dialog->setModal(false);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    const int line = dialog->fontMetrics().height();
    dialog->fitToScreen(QSize(qMax(760, 42 * line), qMax(560, 32 * line)));
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(16, 16, 16, 12);
    layout->setSpacing(10);
    auto *mode = new QComboBox(dialog);
    mode->setObjectName(QStringLiteral("helpMode"));
    mode->setAccessibleName(QStringLiteral("帮助模式"));
    mode->addItem(QStringLiteral("普通／自定义计算"));
    mode->addItem(QStringLiteral("程序员"));
    mode->setCurrentIndex(programmer ? 1 : 0);
    auto *searchRow = new QHBoxLayout;
    searchRow->addWidget(mode);
    auto *search = new QLineEdit(dialog);
    search->setObjectName(QStringLiteral("helpSearch"));
    search->setAccessibleName(QStringLiteral("搜索运算与精度"));
    search->setClearButtonEnabled(true);
    searchRow->addWidget(search, 1);
    layout->addLayout(searchRow);
    auto *tabs = new QTabWidget(dialog);
    tabs->setObjectName(QStringLiteral("helpTabs"));
    auto *operations = new QTextBrowser(tabs);
    operations->setObjectName(QStringLiteral("operationsHelp"));
    auto *precision = new QTextBrowser(tabs);
    precision->setObjectName(QStringLiteral("precisionHelp"));
    for (auto *browser : {operations, precision})
    {
        browser->setStyleSheet(QStringLiteral("QTextBrowser { border: none; padding: 0; }"));
        browser->document()->setDocumentMargin(16);
        browser->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    }
    tabs->addTab(operations, QStringLiteral("运算速查"));
    tabs->addTab(precision, QStringLiteral("精度与限制"));
    layout->addWidget(tabs, 1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    buttons->button(QDialogButtonBox::Close)->setText(QStringLiteral("关闭"));
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    auto *footer = new QHBoxLayout;
    auto *count = new QLabel(dialog);
    count->setObjectName(QStringLiteral("helpMatchCount"));
    count->setWordWrap(true);
    footer->addWidget(count, 1);
    footer->addWidget(buttons);
    layout->addLayout(footer);
    CalculatorStyle::prepareButton(buttons->button(QDialogButtonBox::Close));
    const auto filter = [dialog, mode, search, operations, precision, tabs, count](const QString &query) {
        const bool integerMode = mode->currentIndex() == 1;
        search->setPlaceholderText(integerMode
            ? QStringLiteral("搜索位运算、进制或会话")
            : QStringLiteral("搜索函数或规则，如 sqrt、平方根"));
        tabs->setTabText(0, integerMode ? QStringLiteral("整数与位运算") : QStringLiteral("运算速查"));
        tabs->setTabText(1, integerMode ? QStringLiteral("范围与回绕") : QStringLiteral("精度与限制"));
        const QPalette pal = CalculatorStyle::palette(dialog->palette());
        const QColor base = pal.color(QPalette::Base);
        const QColor text = pal.color(QPalette::Text);
        const QColor accent = pal.color(QPalette::Highlight);
        const QString heading = CalculatorStyle::blend(text, accent, 40).name();
        const QString muted = CalculatorStyle::blend(base, text, 76).name();
        const QString style = QStringLiteral(
            "<style>h3 { margin-top: 18px; margin-bottom: 8px; color: %1; }"
            "p { margin-top: 3px; margin-bottom: 3px; }"
            "p.example { color: %2; margin-bottom: 14px; }</style>").arg(heading, muted);

        QString html[2];
        QString category[2];
        int matches[2] = {0, 0};
        for (const auto &entry : CalculationCatalog::entries(integerMode))
        {
            if (!entry.matches(query)) continue;
            const int page = entry.kind == CalculationCatalog::Kind::Precision ? 1 : 0;
            if (category[page] != entry.category)
            {
                category[page] = entry.category;
                html[page] += QStringLiteral("<h3>%1</h3>").arg(entry.category.toHtmlEscaped());
            }
            html[page] += QStringLiteral(
                "<p><b><code>%1</code></b> &nbsp; %2</p>"
                "<p>%3</p>"
                "<p class=\"example\">示例 &nbsp; <code>%4</code></p>")
                .arg(entry.signature.toHtmlEscaped(), entry.title.toHtmlEscaped(),
                     entry.description.toHtmlEscaped(), entry.example.toHtmlEscaped());
            ++matches[page];
        }
        const QString empty = integerMode
            ? QStringLiteral("<p>没有匹配项。可尝试位运算名称、进制、回绕或会话，或清空搜索查看全部内容。</p>")
            : QStringLiteral("<p>没有匹配项。可尝试英文函数名、中文关键词，或清空搜索查看全部内容。</p>");
        operations->setHtml(style + (matches[0] ? html[0] : empty));
        precision->setHtml(style + (matches[1] ? html[1] : empty));
        count->setText((integerMode ? QStringLiteral("运算 %1 项 · 范围 %2 项")
                                   : QStringLiteral("运算 %1 项 · 精度 %2 项"))
            .arg(matches[0]).arg(matches[1]));
        if (!matches[tabs->currentIndex()] && matches[1 - tabs->currentIndex()])
            tabs->setCurrentIndex(1 - tabs->currentIndex());
    };
    QObject::connect(search, &QLineEdit::textChanged, dialog, filter);
    QObject::connect(mode, QOverload<int>::of(&QComboBox::currentIndexChanged), dialog, [search, filter]() {
        if (search->text().isEmpty()) filter(QString());
        else search->clear();
    });
    dialog->setRefreshCallback([search, filter]() { filter(search->text()); });
    present(dialog);
    search->setFocus();
}

void showCalculatorAbout(QWidget *owner)
{
    if (!owner) return;
    auto *existing = owner->findChild<QDialog *>(QStringLiteral("calctabddAboutDialog"), Qt::FindDirectChildrenOnly);
    if (existing)
    {
        present(existing);
        return;
    }
    auto *dialog = new InformationDialog(owner);
    dialog->setObjectName(QStringLiteral("calctabddAboutDialog"));
    dialog->setWindowTitle(QStringLiteral("关于 CalcTabdd"));
    dialog->setModal(false);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    const int line = dialog->fontMetrics().height();
    dialog->fitToScreen(QSize(qMax(380, line * 21), qMax(232, line * 12)));
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(24, 20, 24, 20);
    layout->setSpacing(12);
    auto *text = new QTextBrowser(dialog);
    text->setObjectName(QStringLiteral("aboutDetails"));
    text->setStyleSheet(QStringLiteral(
        "QTextBrowser#aboutDetails { background: transparent; border: none; padding: 0; }"));
    dialog->setRefreshCallback([dialog, text]() {
        const QPalette pal = CalculatorStyle::palette(dialog->palette());
        const QColor fg = pal.color(QPalette::Text);
        const QString muted = CalculatorStyle::blend(pal.color(QPalette::Window), fg, 76).name();
        text->setHtml(QStringLiteral(
            "<h1 align=\"center\" style=\"margin: 8px 0 3px 0;\">CalcTabdd</h1>"
            "<p align=\"center\" style=\"margin-top: 0;\">notepad-- 标签页计算器</p>"
            "<p align=\"center\" style=\"color: %1; margin-top: 16px;\">版本 %2<br>"
            "MIT + NO CLAUDE (MITNC-1.0)</p>")
            .arg(muted, QStringLiteral(CALCTABDD_VERSION)));
    });
    layout->addWidget(text);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    buttons->button(QDialogButtonBox::Close)->setText(QStringLiteral("关闭"));
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    layout->addWidget(buttons);
    CalculatorStyle::prepareButton(buttons->button(QDialogButtonBox::Close));
    present(dialog);
}
