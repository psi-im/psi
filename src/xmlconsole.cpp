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
#include "applicationinfo.h"
#include "coloropt.h"
#include "diagnosticlog.h"
#include <QApplication>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QLabel>
#include <QTimer>
#include <QUrl>
#include "consoleoutput.h"
#include "iconset.h"
#include "psioptions.h"
#include "widgets/EditorSelectionCopy.h"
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
#include <QTextBlock>
#include <QVBoxLayout>

//----------------------------------------------------------------------------
// XmlConsole
//----------------------------------------------------------------------------
namespace {
class ConsoleHighlighter final : public QSyntaxHighlighter {
public:
    explicit ConsoleHighlighter(QPlainTextEdit *view) : QSyntaxHighlighter(view->document()), view_(view)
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

void appendLog(QPlainTextEdit *view, const QStringList &records)
{
    auto *scroll = view->verticalScrollBar();
    const bool follow = scroll->value() == scroll->maximum();
    const bool previousLineHasText = view->document()->lastBlock().length() > 1;
    view->appendPlainText(ConsoleOutput::formatBatch(records, previousLineHasText));
    if (follow)
        scroll->setValue(scroll->maximum());
}

const QString loginOption = QStringLiteral("options.xml-console.enable-at-login");
const QString includeOption = QStringLiteral("options.xml-console.login-accounts");
const QString excludeOption = QStringLiteral("options.xml-console.skip-login-accounts");
const QString appLogOption = QStringLiteral("options.xml-console.log-application");
const QString xmlLogOption = QStringLiteral("options.xml-console.log-accounts");

// Process-only overrides. Never put these in the autosaved options tree.
bool debugRequested = false;
QString xmlTarget;
QString directoryOverride;

QString logDirectory(bool application = false)
{
    if (!directoryOverride.isEmpty())
        return directoryOverride;
    if (application && debugRequested)
        return QDir(ApplicationInfo::homeDir(ApplicationInfo::CacheLocation)).filePath("diagnostics");
    return QDir(ApplicationInfo::currentProfileDir(ApplicationInfo::CacheLocation)).filePath("diagnostics");
}

bool loggingEnabled(PsiAccount *account)
{
    if (!account)
        return debugRequested || PsiOptions::instance()->getOption(appLogOption).toBool();
    if (account->id().isEmpty())
        return false;
    if (!xmlTarget.isEmpty())
        return xmlTarget == "all" || account->jid().bare() == xmlTarget;
    return PsiOptions::instance()->getOption(xmlLogOption).toStringList().contains(account->id());
}

void setXmlLogging(const QString &id, bool enabled)
{
    auto *options = PsiOptions::instance();
    auto ids = options->getOption(xmlLogOption).toStringList();
    ids.removeAll(id);
    if (enabled)
        ids.append(id);
    options->setOption(xmlLogOption, ids);
}

// Lifetime follows the profile or client, independently of any console window.
class FileCapture final : public QObject {
public:
    FileCapture(QObject *owner, PsiAccount *account) : QObject(owner), account_(account)
    {
        if (account_)
            connect(account_, &PsiAccount::updatedAccount, this, &FileCapture::update);
        const bool controlledByCli = account_ ? !xmlTarget.isEmpty() : debugRequested;
        if (!controlledByCli) {
            connect(PsiOptions::instance(), &PsiOptions::optionChanged, this, [this](const QString &key) {
                if (key == (account_ ? xmlLogOption : appLogOption))
                    update();
            });
        }
        update();
    }

    void flush()
    {
        if (output_)
            output_->drain();
    }

    bool active() const { return log_ && !failed_; }

private:
    void update()
    {
        const bool enabled = loggingEnabled(account_);
        if (enabled == bool(log_))
            return;
        failed_ = false;
        if (!enabled) {
            disconnect(incoming_);
            disconnect(outgoing_);
            output_.reset();
            log_.reset();
            return;
        }
        const auto name = account_ ? DiagnosticLog::accountFile(account_->id()) : QStringLiteral("application.log");
        log_ = std::make_unique<DiagnosticLog>(QDir(logDirectory(!account_)).filePath(name));
        if (!log_->open()) {
            failed();
            return;
        }
        if (account_) {
            incoming_ = connect(account_->client(), &XMPP::Client::xmlIncoming, this,
                                [this](const QString &xml) { recordXml(true, xml); });
            outgoing_ = connect(account_->client(), &XMPP::Client::xmlOutgoing, this,
                                [this](const QString &xml) { recordXml(false, xml); });
        } else {
            output_ = ConsoleOutput::acquire();
            if (!output_) {
                failed();
                return;
            }
            if (!debugRequested)
                output_->drain();
            incoming_ = connect(output_.get(), &ConsoleOutput::records, this, [this](const QStringList &records) {
                for (const auto &record : records) {
                    if (!log_->append(DiagnosticLog::applicationLine(record))) {
                        failed();
                        break;
                    }
                }
            });
        }
    }

    void recordXml(bool incoming, const QString &xml)
    {
        if (!log_->append(ConsoleOutput::formatXml(QDateTime::currentMSecsSinceEpoch(), incoming,
                                                    DiagnosticLog::xmlSummary(xml))))
            failed();
    }

    void failed()
    {
        disconnect(incoming_);
        disconnect(outgoing_);
        failed_ = true;
        // Do not release the last capture while ConsoleOutput is emitting records.
        QTimer::singleShot(0, this, [this] {
            if (!failed_)
                return;
            if (!directoryOverride.isEmpty() || (account_ ? !xmlTarget.isEmpty() : debugRequested)) {
                output_.reset();
                log_.reset();
                qWarning("Could not write diagnostic log in %s", qPrintable(logDirectory(!account_)));
                return;
            }
            if (account_)
                setXmlLogging(account_->id(), false);
            else
                PsiOptions::instance()->setOption(appLogOption, false);
            QMessageBox::warning(nullptr, XmlConsole::tr("File logging"),
                                 XmlConsole::tr("Could not capture or write diagnostics in %1. Logging for this source has been disabled.").arg(logDirectory()));
        });
    }

    bool failed_ = false;
    PsiAccount *account_;
    std::unique_ptr<DiagnosticLog> log_;
    std::shared_ptr<ConsoleOutput> output_;
    QMetaObject::Connection incoming_, outgoing_;
};
}

bool XmlConsole::startCommandLineLogging(QObject *owner, const QHash<QByteArray, QByteArray> &args)
{
    if (args.contains("xml-log")) {
        const auto value = QString::fromLocal8Bit(args.value("xml-log")).trimmed();
        if (value == "all") {
            xmlTarget = value;
        } else {
            const XMPP::Jid jid(value);
            if (!jid.isValid() || jid.node().isEmpty() || value.contains('/')) {
                qWarning("--xml-log requires a bare account JID or all");
                return false;
            }
            xmlTarget = jid.bare();
        }
    }
    if (args.contains("log-dir")) {
        const auto path = QString::fromLocal8Bit(args.value("log-dir"));
        if (path.trimmed().isEmpty() || path.startsWith("--")) {
            qWarning("--log-dir requires a directory");
            return false;
        }
        directoryOverride = QDir(path).absolutePath();
    }
    debugRequested = args.contains("debug-log");
    if (debugRequested) {
        // The selected profile is not known yet. Use the application cache for this run.
        auto *capture = new FileCapture(owner, nullptr);
        if (!capture->active()) {
            qWarning("Could not start application logging in %s", qPrintable(logDirectory(true)));
            return false;
        }
        connect(qApp, &QCoreApplication::aboutToQuit, capture, [capture] { capture->flush(); });
    }
    return true;
}

void XmlConsole::startProfileLogging(QObject *profile)
{
    if (!debugRequested)
        new FileCapture(profile, nullptr);
}
void XmlConsole::startAccountLogging(PsiAccount *account) { new FileCapture(account->client(), account); }

void XmlConsole::configureLogging()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Diagnostic file logging"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *options = PsiOptions::instance();
    auto *app = new QCheckBox(tr("Application output for this profile (all accounts)"), &dialog);
    auto *xml = new QCheckBox(tr("XMPP traffic for %1").arg(pa->nameWithJid()), &dialog);
    app->setEnabled(!debugRequested);
    app->setChecked(loggingEnabled(nullptr));
    xml->setEnabled(!pa->id().isEmpty() && xmlTarget.isEmpty());
    xml->setChecked(loggingEnabled(pa));
    layout->addWidget(app);
    layout->addWidget(xml);
    if (debugRequested || !xmlTarget.isEmpty() || !directoryOverride.isEmpty()) {
        auto *hint = new QLabel(tr("Command-line overrides apply only to this run. Locked choices cannot be changed here."), &dialog);
        hint->setWordWrap(true);
        layout->addWidget(hint);
    }
    auto *notice = new QLabel(tr("Logging continues after closing the console. Saved settings resume on startup. "
                                 "XML text and most attribute values are hidden. Application output may contain private data. "
                                 "Review logs before sharing. Each file keeps one backup at 5 MiB. "
                                 "Turning logging off leaves existing files on disk."), &dialog);
    notice->setWordWrap(true);
    layout->addWidget(notice);
    const QString appPath = QDir(logDirectory(true)).filePath("application.log");
    const QString xmlPath = QDir(logDirectory()).filePath(DiagnosticLog::accountFile(pa->id()));
    auto *path = new QLabel(QDir::toNativeSeparators(appPath + "\n" + xmlPath), &dialog);
    path->setTextFormat(Qt::PlainText);
    path->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(path);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    auto addFolder = [&](const QString &caption, const QString &dir) {
        auto *folder = buttons->addButton(caption, QDialogButtonBox::ActionRole);
        connect(folder, &QPushButton::clicked, &dialog, [&dialog, dir] {
            if (!QDir().mkpath(dir) || !QDesktopServices::openUrl(QUrl::fromLocalFile(dir)))
                QMessageBox::warning(&dialog, tr("File logging"), tr("Could not open the log folder."));
        });
    };
    if (logDirectory(true) != logDirectory()) {
        addFolder(tr("Application folder"), logDirectory(true));
        addFolder(tr("XMPP folder"), logDirectory());
    } else {
        addFolder(tr("Open folder"), logDirectory());
    }
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() == QDialog::Accepted) {
        if (app->isEnabled() && app->isChecked() != loggingEnabled(nullptr))
            options->setOption(appLogOption, app->isChecked());
        if (xml->isEnabled() && xml->isChecked() != loggingEnabled(pa))
            setXmlLogging(pa->id(), xml->isChecked());
    }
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

    connect(ui_.pb_clear, SIGNAL(clicked()), SLOT(clear()));
    connect(ui_.pb_input, SIGNAL(clicked()), SLOT(insertXml()));
    connect(ui_.pb_close, SIGNAL(clicked()), SLOT(close()));
    connect(ui_.pb_dumpRingbuf, SIGNAL(clicked()), SLOT(dumpRingbuf()));

    ui_.log->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    new EditorSelectionCopy(ui_.log, [] {
        return PsiOptions::instance()->getOption(QStringLiteral("options.ui.automatically-copy-selected-text")).toBool();
    });
    new ConsoleHighlighter(ui_.log);
    ui_.outputNotice->hide();
    connect(ui_.capture, &QCheckBox::toggled, this, &XmlConsole::setCapture);
    auto refreshLogging = [this] {
        const bool active = loggingEnabled(nullptr) || loggingEnabled(pa);
        ui_.fileLogging->setText(active ? tr("File logging: on...") : tr("File logging..."));
    };
    refreshLogging();
    connect(pa, &PsiAccount::updatedAccount, this, refreshLogging);
    connect(PsiOptions::instance(), &PsiOptions::optionChanged, this, [refreshLogging](const QString &key) {
        if (key == appLogOption || key == xmlLogOption)
            refreshLogging();
    });
    connect(ui_.fileLogging, &QPushButton::clicked, this, &XmlConsole::configureLogging);
    connect(ui_.save, &QPushButton::clicked, this, &XmlConsole::save);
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
        ui_.outputNotice->hide();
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
    ui_.outputNotice->show();
    connect(output_.get(), &ConsoleOutput::records, this,
            [this](const QStringList &records) { appendLog(ui_.log, records); });
}

void XmlConsole::clear()
{
    if (output_)
        output_->drain();
    ui_.log->clear();
}

void XmlConsole::save()
{
    const auto path = QFileDialog::getSaveFileName(this, tr("Save console log"), QStringLiteral("psi-console.log"));
    if (path.isEmpty())
        return;
    if (output_)
        output_->drain();
    const auto data = ui_.log->toPlainText().toUtf8();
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

void XmlConsole::showForJid(const QString &jid)
{
    ui_.le_jid->setText(jid);
    enable();
    // Seed a fresh view without erasing an existing trace or replaying it twice.
    if (ui_.log->document()->isEmpty())
        dumpRingbuf();
}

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
    appendLog(ui_.log, { ConsoleOutput::formatXml(time, incoming, str) });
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
