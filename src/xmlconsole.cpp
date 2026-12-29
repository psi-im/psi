/*
 * xmlconsole.cpp - dialog for interacting manually with XMPP
 * Copyright (C) 2001-2002  Justin Karneges, Remko Troncon
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 */

#include "xmlconsole.h"

#include "BasicXMLSyntaxHighlighter/BasicXMLSyntaxHighlighter.h"
#include "coloropt.h"
#include "consoleoutput.h"
#include "iconset.h"
#include "psioptions.h"
#include "iris/xmpp_client.h"
#include "psiaccount.h"
#include "psicon.h"
#include "psicontactlist.h"
#include "textutil.h"

#include <QCheckBox>
#include <QCloseEvent>
#include <QEvent>
#include <QFileDialog>
#include <QFontDatabase>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QHBoxLayout>
#include <QLayout>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollBar>
#include <QSyntaxHighlighter>
#include <QTextEdit>
#include <QTextFrame>
#include <QVBoxLayout>

//----------------------------------------------------------------------------
// XmlConsole
//----------------------------------------------------------------------------
namespace {
class CombinedHighlighter final : public QSyntaxHighlighter {
public:
    explicit CombinedHighlighter(QPlainTextEdit *view) : QSyntaxHighlighter(view->document()), view_(view)
    {
        view->installEventFilter(this);
    }

private:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() == QEvent::PaletteChange)
            rehighlight();
        return QSyntaxHighlighter::eventFilter(object, event);
    }

    void highlightBlock(const QString &text) override
    {
        enum { Output, Incoming, Outgoing };
        int source = Output;
        if (text.startsWith(' ')) {
            source = previousBlockState();
        } else if (text.startsWith('[')) {
            // Match the entire header so diagnostics containing XML stay grey.
            const auto label = QStringView(text).mid(text.indexOf(']') + 1);
            if (label == QLatin1String(" XML IN"))
                source = Incoming;
            else if (label == QLatin1String(" XML OUT"))
                source = Outgoing;
        }
        setCurrentBlockState(source);

        const auto palette = view_->palette();
        const auto base = palette.color(QPalette::Base);
        const bool dark = base.lightness() < 128;
        const QColor color = source == Incoming ? (dark ? QColor(111, 224, 151) : QColor(0, 105, 54))
                           : source == Outgoing ? (dark ? QColor(255, 139, 139) : QColor(175, 32, 39))
                                                : (dark ? QColor(190, 190, 190) : QColor(90, 90, 90));
        const auto fallback = palette.color(QPalette::Text);
        setFormat(0, text.size(), ColorOpt::ensureContrast(color, base, fallback));
        if ((source != Incoming && source != Outgoing) || !text.contains('='))
            return;

        // Start at a tag or immediately after the preceding quoted value.
        // Consume the whole value so embedded '=' characters cannot start a match.
        static const QRegularExpression attribute(QStringLiteral(
            R"xml((?:<[^!?/<>\s]+|\G(?!\A))\s+([^=<>/\s]+)\s*=\s*(?:"[^"]*"|'[^']*'))xml"));
        const auto name = ColorOpt::ensureContrast(dark ? QColor(127, 197, 255) : QColor(29, 78, 165), base, fallback);
        auto matches = attribute.globalMatch(text);
        while (matches.hasNext()) {
            const auto match = matches.next();
            setFormat(match.capturedStart(1), match.capturedLength(1), name);
        }
    }

    QPlainTextEdit *view_;
};

void appendLog(QPlainTextEdit *view, const QString &text)
{
    auto *scroll = view->verticalScrollBar();
    const bool follow = scroll->value() == scroll->maximum();
    view->appendPlainText(text);
    if (follow)
        scroll->setValue(scroll->maximum());
}

const QString loginOption = QStringLiteral("options.xml-console.enable-at-login");
const QString includeOption = QStringLiteral("options.xml-console.login-accounts");
const QString excludeOption = QStringLiteral("options.xml-console.skip-login-accounts");
}

bool XmlConsole::openOnLogin(const QString &accountId)
{
    auto *options = PsiOptions::instance();
    const bool all = options->getOption(loginOption).toBool();
    return all != options->getOption(all ? excludeOption : includeOption).toStringList().contains(accountId);
}

XmlConsole::XmlConsole(PsiAccount *_pa) : QWidget()
{
    ui_.setupUi(this);
    setWindowIcon(IconsetFactory::icon("psi/xml").icon());
    pa = _pa;
    pa->dialogRegister(this);
    connect(pa, SIGNAL(updatedAccount()), SLOT(updateCaption()));
    connect(pa->client(), SIGNAL(xmlIncoming(const QString &)), SLOT(client_xmlIncoming(const QString &)));
    connect(pa->client(), SIGNAL(xmlOutgoing(const QString &)), SLOT(client_xmlOutgoing(const QString &)));
    connect(pa->psi(), SIGNAL(accountCountChanged()), this, SLOT(updateCaption()));
    updateCaption();

    prompt = nullptr;

    ui_.te->setUndoRedoEnabled(false);
    ui_.te->setReadOnly(true);
    ui_.te->setAcceptRichText(false);
    BasicXMLSyntaxHighlighter *highlighter = new BasicXMLSyntaxHighlighter(ui_.te);
    Q_UNUSED(highlighter);

    connect(ui_.pb_clear, SIGNAL(clicked()), SLOT(clear()));
    connect(ui_.pb_input, SIGNAL(clicked()), SLOT(insertXml()));
    connect(ui_.pb_close, SIGNAL(clicked()), SLOT(close()));
    connect(ui_.pb_dumpRingbuf, SIGNAL(clicked()), SLOT(dumpRingbuf()));

    const auto fixedFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    ui_.output->setFont(fixedFont);
    ui_.combined->setFont(fixedFont);
    new CombinedHighlighter(ui_.combined);
    ui_.capture->hide();
    ui_.outputNotice->hide();
    connect(ui_.capture, &QCheckBox::toggled, this, &XmlConsole::setCapture);
    connect(ui_.save, &QPushButton::clicked, this, &XmlConsole::save);
    connect(ui_.tabs, &QTabWidget::currentChanged, this, [this] {
        const bool xml = ui_.tabs->currentWidget() != ui_.outputPage;
        const bool output = ui_.tabs->currentWidget() != ui_.xmlPage;
        ui_.capture->setVisible(output);
        ui_.outputNotice->setVisible(output);
        ui_.gb_filter->setVisible(xml);
        ui_.ck_enable->setVisible(xml);
        ui_.pb_input->setVisible(xml);
        ui_.pb_dumpRingbuf->setVisible(xml);
    });
    connect(ui_.onTop, &QCheckBox::toggled, this, [this](bool checked) {
        setWindowFlag(Qt::WindowStaysOnTopHint, checked);
        show();
    });
    ui_.openOnLogin->setChecked(openOnLogin(pa->id()));
    connect(ui_.openOnLogin, &QCheckBox::toggled, this, [this](bool checked) {
        auto *options = PsiOptions::instance();
        const bool all = options->getOption(loginOption).toBool();
        for (const auto &key : { includeOption, excludeOption }) {
            auto ids = options->getOption(key).toStringList();
            ids.removeAll(pa->id());
            if (checked != all && key == (all ? excludeOption : includeOption))
                ids.append(pa->id());
            options->setOption(key, ids);
        }
    });
    resize(720, 480);
}

XmlConsole::~XmlConsole() { pa->dialogUnregister(this); }

void XmlConsole::closeEvent(QCloseEvent *event)
{
    ui_.capture->setChecked(false);
    QWidget::closeEvent(event);
}

void XmlConsole::setCapture(bool enabled)
{
    if (!enabled) {
        if (output_) {
            output_->drain();
            disconnect(output_.get(), nullptr, this, nullptr);
        }
        output_.reset();
        return;
    }
    output_ = ConsoleOutput::acquire();
    if (!output_) {
        const QSignalBlocker guard(ui_.capture);
        ui_.capture->setChecked(false);
        QMessageBox::warning(this, tr("Application output"), tr("Could not redirect the application output."));
        return;
    }
    connect(output_.get(), &ConsoleOutput::lines, this, [this](const QString &text) {
        appendLog(ui_.output, text);
        appendLog(ui_.combined, text);
    });
}

void XmlConsole::clear()
{
    if (output_)
        output_->drain();
    if (ui_.tabs->currentWidget() == ui_.combinedPage)
        ui_.combined->clear();
    else if (ui_.tabs->currentWidget() == ui_.xmlPage)
        ui_.te->clear();
    else
        ui_.output->clear();
}

void XmlConsole::save()
{
    const bool xml = ui_.tabs->currentWidget() == ui_.xmlPage;
    const bool combined = ui_.tabs->currentWidget() == ui_.combinedPage;
    const auto name = combined ? QStringLiteral("psi-combined.log")
                               : xml ? QStringLiteral("xmpp.log") : QStringLiteral("psi.log");
    const auto path = QFileDialog::getSaveFileName(this, tr("Save console log"), name);
    if (path.isEmpty())
        return;
    if (output_)
        output_->drain();
    auto *log = combined ? ui_.combined : ui_.output;
    const auto data = (xml ? ui_.te->toPlainText() : log->toPlainText()).toUtf8();
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
        QMessageBox::warning(this, tr("Save console log"), file.errorString());
}

void XmlConsole::updateCaption()
{
    if (pa->psi()->contactList()->enabledAccounts().count() > 1)
        setWindowTitle(pa->name() + ": " + tr("XMPP Console"));
    else
        setWindowTitle(tr("XMPP Console"));
}

void XmlConsole::enable() { ui_.ck_enable->setChecked(true); }

bool XmlConsole::filtered(const QString &str) const
{
    if (ui_.ck_enable->isChecked()) {
        // Only do parsing if needed
        if (!ui_.le_jid->text().isEmpty() || !ui_.ck_iq->isChecked() || !ui_.ck_message->isChecked()
            || !ui_.ck_presence->isChecked() || !ui_.ck_sm->isChecked()) {
            QDomDocument doc;
            if (!doc.setContent(str))
                return true;

            QDomElement e  = doc.documentElement();
            QString     tn = e.tagName();
            if ((tn == "iq" && !ui_.ck_iq->isChecked()) || (tn == "message" && !ui_.ck_message->isChecked())
                || (tn == "presence" && !ui_.ck_presence->isChecked())
                || ((tn == "a" || tn == "r") && !ui_.ck_sm->isChecked()))
                return true;

            if (!ui_.le_jid->text().isEmpty()) {
                Jid  jid(ui_.le_jid->text());
                bool hasResource = !jid.resource().isEmpty();
                if (!jid.compare(e.attribute("to"), hasResource) && !jid.compare(e.attribute("from"), hasResource))
                    return true;
            }
        }
        return false;
    }
    return true;
}

void XmlConsole::dumpRingbuf()
{
    QList<PsiAccount::xmlRingElem> buf        = pa->dumpRingbuf();
    bool                           enablesave = ui_.ck_enable->isChecked();
    ui_.ck_enable->setChecked(true);
    for (const PsiAccount::xmlRingElem &el : std::as_const(buf))
        addRecord(el.type != PsiAccount::RingXmlOut, el.xml, el.time);
    ui_.ck_enable->setChecked(enablesave);
}

void XmlConsole::addRecord(bool incoming, const QString &str, const QDateTime &recorded)
{
    if (filtered(str))
        return;
    // Account XML stays local to this window. Publish earlier process
    // output first, even if the periodic flush has not run yet.
    if (output_)
        output_->drain();
    const auto time = recorded.isValid() ? recorded.toMSecsSinceEpoch() : QDateTime::currentMSecsSinceEpoch();
    appendLog(ui_.combined, ConsoleOutput::formatXml(time, incoming, str));

    auto *textEdit    = ui_.te;
    auto *scrollBar   = textEdit->verticalScrollBar();
    int   prevSPos    = scrollBar->value();
    bool  wasAtBottom = (prevSPos == scrollBar->maximum());
    auto  prevCur     = textEdit->textCursor();

    QTextFrameFormat f;
    f.setBackground(incoming ? QColorConstants::Svg::lemonchiffon : QColorConstants::Svg::lightpink);
    textEdit->moveCursor(QTextCursor::End);
    textEdit->textCursor().insertFrame(f);
    if (recorded.isValid())
        textEdit->insertPlainText(QStringLiteral("<!-- TS:") + recorded.toString(Qt::ISODateWithMs) + QStringLiteral("-->"));
    textEdit->insertPlainText(str);

    if (!wasAtBottom) {
        textEdit->setTextCursor(prevCur);
        scrollBar->setValue(prevSPos);
    } else {
        scrollBar->setValue(scrollBar->maximum());
    }
}

void XmlConsole::client_xmlIncoming(const QString &str) { addRecord(true, str); }

void XmlConsole::client_xmlOutgoing(const QString &str) { addRecord(false, str); }

void XmlConsole::insertXml()
{
    if (prompt)
        bringToFront(prompt);
    else {
        prompt = new XmlPrompt(this);
        connect(prompt, SIGNAL(textReady(const QString &)), SLOT(xml_textReady(const QString &)));
        prompt->show();
    }
}

void XmlConsole::xml_textReady(const QString &str) { pa->client()->send(str); }

//----------------------------------------------------------------------------
// XmlPrompt
//----------------------------------------------------------------------------
XmlPrompt::XmlPrompt(QWidget *parent) : QDialog(parent)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("XML Input"));

    QVBoxLayout *vb1 = new QVBoxLayout(this);
    vb1->setContentsMargins(8, 8, 8, 8);

    te = new QTextEdit(this);
    te->setAcceptRichText(false);
    vb1->addWidget(te);
    BasicXMLSyntaxHighlighter *highlighter = new BasicXMLSyntaxHighlighter(te);
    Q_UNUSED(highlighter);

    QHBoxLayout *hb1 = new QHBoxLayout;
    vb1->addLayout(hb1);
    QPushButton *pb;

    pb = new QPushButton(tr("&Transmit"), this);
    pb->setDefault(true);
    connect(pb, SIGNAL(clicked()), SLOT(doTransmit()));
    hb1->addWidget(pb);
    hb1->addStretch(1);

    pb = new QPushButton(tr("&Close"), this);
    connect(pb, SIGNAL(clicked()), SLOT(close()));
    hb1->addWidget(pb);

    resize(800, 600);
}

XmlPrompt::~XmlPrompt() { }

void XmlPrompt::doTransmit()
{
    QString str = te->toPlainText();
    // Validate input
    QDomDocument doc;
    if (!doc.setContent(str)) {
        QMessageBox::warning(this, tr("Malformed XML"), tr("You have entered malformed XML input."));
        return;
    }

    emit textReady(str);
    close();
}
