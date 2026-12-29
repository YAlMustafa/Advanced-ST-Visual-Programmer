#include "LogView.h"
#include "Icons.h"
#include "Theme.h"
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QVBoxLayout>

namespace ast {

LogView::LogView(QWidget *parent) : QWidget(parent) {
    setObjectName("dockBody");
    setAttribute(Qt::WA_StyledBackground);
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 8, 10, 8);
    root->setSpacing(6);
    auto *bar = new QHBoxLayout;
    m_filter = new QComboBox;
    m_filter->addItems({tr("All messages"), tr("Info and above"), tr("Warnings & errors"), tr("Errors only")});
    m_filter->setCurrentIndex(1);
    m_counts = new QLabel;
    m_counts->setObjectName("muted");
    auto mk = [&](const QString &icon, const QString &tip) {
        auto *b = new QPushButton(Icons::get(icon, Theme::colors().textMuted), QString());
        b->setObjectName("ghost");
        b->setToolTip(tip);
        b->setProperty("uiIcon", icon);
        bar->addWidget(b);
        return b;
    };
    bar->addWidget(m_filter);
    bar->addWidget(m_counts);
    bar->addStretch();
    auto *copy = mk("copy", tr("Copy log"));
    auto *save = mk("save", tr("Save log to file"));
    auto *clr = mk("clear", tr("Clear log"));
    root->addLayout(bar);
    m_text = new QPlainTextEdit;
    m_text->setReadOnly(true);
    m_text->setFont(Theme::monoFont(9));
    m_text->setMaximumBlockCount(5000);
    m_text->setFrameShape(QFrame::NoFrame);
    root->addWidget(m_text, 1);

    connect(m_filter, qOverload<int>(&QComboBox::currentIndexChanged), this, &LogView::render);
    connect(copy, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(plainText()); });
    connect(clr, &QPushButton::clicked, this, &LogView::clear);
    connect(save, &QPushButton::clicked, this, [this] {
        const QString p = QFileDialog::getSaveFileName(this, tr("Save log"), QStringLiteral("ast-programmer.log"), tr("Log files (*.log *.txt)"));
        if (p.isEmpty()) return;
        QFile f(p);
        if (f.open(QIODevice::WriteOnly | QIODevice::Text)) f.write(plainText().toUtf8());
    });
}

bool LogView::visible(const Entry &e) const {
    switch (m_filter->currentIndex()) {
    case 1: return e.level != LogLevel::Debug;
    case 2: return e.level == LogLevel::Warning || e.level == LogLevel::Error;
    case 3: return e.level == LogLevel::Error;
    default: return true;
    }
}

QString LogView::html(const Entry &e) const {
    const auto &c = Theme::colors();
    QColor col;
    QString tag;
    switch (e.level) {
    case LogLevel::Debug: col = c.textFaint; tag = "DBG "; break;
    case LogLevel::Info: col = c.info; tag = "INFO"; break;
    case LogLevel::Success: col = c.success; tag = " OK "; break;
    case LogLevel::Warning: col = c.warning; tag = "WARN"; break;
    case LogLevel::Error: col = c.danger; tag = "ERR "; break;
    }
    QColor msgCol = e.level == LogLevel::Debug ? c.textMuted : (e.level == LogLevel::Error ? c.danger : c.text);
    return QStringLiteral("<span style='color:%1'>%2</span>&nbsp;&nbsp;<span style='color:%3;font-weight:600'>%4</span>&nbsp;&nbsp;<span style='color:%5'>%6</span>")
        .arg(c.textFaint.name(), e.time.toString("HH:mm:ss.zzz"), col.name(), tag.replace(' ', "&nbsp;"), msgCol.name(),
             e.msg.toHtmlEscaped());
}

void LogView::append(LogLevel level, const QString &msg) {
    Entry e{QDateTime::currentDateTime(), level, msg};
    m_entries.push_back(e);
    if (m_entries.size() > 5000) m_entries.remove(0, 500);
    if (level == LogLevel::Error) ++m_errors;
    if (level == LogLevel::Warning) ++m_warnings;
    QStringList n;
    if (m_errors) n << (m_errors == 1 ? tr("1 error") : tr("%1 errors").arg(m_errors));
    if (m_warnings) n << (m_warnings == 1 ? tr("1 warning") : tr("%1 warnings").arg(m_warnings));
    m_counts->setText(n.join(QStringLiteral(" · ")));
    if (visible(e)) {
        m_text->appendHtml(html(e));
        m_text->verticalScrollBar()->setValue(m_text->verticalScrollBar()->maximum());
    }
}

void LogView::render() {
    m_text->clear();
    QStringList lines;
    for (const auto &e : m_entries)
        if (visible(e)) lines << html(e);
    m_text->appendHtml(lines.join("<br>"));
    m_text->verticalScrollBar()->setValue(m_text->verticalScrollBar()->maximum());
}

void LogView::clear() {
    m_entries.clear();
    m_errors = m_warnings = 0;
    m_counts->clear();
    m_text->clear();
}

QString LogView::plainText() const {
    static const char *names[] = {"DEBUG", "INFO", "OK", "WARN", "ERROR"};
    QStringList out;
    for (const auto &e : m_entries)
        out << QStringLiteral("%1 %2 %3").arg(e.time.toString(Qt::ISODateWithMs), names[int(e.level)], e.msg);
    return out.join('\n');
}

} // namespace ast
