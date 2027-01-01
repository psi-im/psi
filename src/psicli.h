#ifndef PSICLI_H
#define PSICLI_H

#include "applicationinfo.h"
#include "simplecli/simplecli.h"

#include <QApplication>
#include <QFileInfo>
#include <QMessageBox>
#ifdef Q_OS_MACOS
#include <QSslSocket>
#endif

class PsiCli : public SimpleCli {
    Q_OBJECT
public:
    PsiCli()
    {
        defineParam("profile", tr("PROFILE", "translate in UPPER_CASE with no spaces"),
                    tr("Activate program instance running specified profile. "
                       "Otherwise, open new instance using this profile "
                       "(unless used together with --remote).",
                       "do not translate --remote"));

        defineSwitch("debug-log", tr("Log application output to application.log from startup for this run only. "
                                     "May contain private data. Start a new instance."));
        defineParam("xml-log", tr("JID|all"), tr("Log redacted XMPP traffic for one bare account JID or all accounts, "
                                               "overriding the saved account selection for this run only."));
        defineParam("log-dir", tr("DIR"), tr("Use DIR for diagnostic files for this run only. "
                                            "Does not enable logging by itself. Place logging options before --uri."));

        defineSwitch("receive-next-event", tr("Receive next pending event."));

        defineSwitch("remote",
                     tr("Force remote-control mode. "
                        "If there is no running instance, "
                        "or --profile was specified but there is no instance using it, "
                        "exit without doing anything. "
                        "Cannot be used with --choose-profile.",
                        "do not translate --profile, --choose-profile"));

        defineSwitch("choose-profile",
                     tr("Display Choose Profile dialog on startup. "
                        "Cannot be used together with --remote.",
                        "do not translate --remote"));

        defineParam("account", tr("JID"), tr("Use this account's bare JID for --uri. Place before --uri. "
                                               "With ?join, enter the room immediately when online."));
        defineParam("uri", tr("URI", "translate in UPPER_CASE with no spaces"),
                    tr("Open XMPP URI. (e.g. xmpp:someone@example.org?chat) "
                       "For security reasons, this must be the last option."));

        defineParam("status", tr("STATUS", "translate in UPPER_CASE with no spaces"),
                    tr("Set status. STATUS must be one of `online', `chat', `away', `xa', `dnd', `offline'.",
                       "do not translate `online', `chat', etc; STATUS is the same as in previous string"));

        defineParam("status-message", tr("MSG", "translate in UPPER_CASE with no spaces"),
                    tr("Set status message. Must be used together with --status.", "do not translate --status"));

        defineSwitch("quit", tr("Quit the application"));

        defineSwitch("help", tr("Show this help message and exit."));
        defineAlias("h", "help");
        defineAlias("?", "help");

        defineSwitch("version", tr("Show version information and exit."));
        defineAlias("v", "version");
    }

    void showHelp(int textWidth = 78)
    {
        QString u1 = tr("Usage:") + " " + QFileInfo(QApplication::applicationFilePath()).fileName();
        QString u2 = "%1 [--profile=%2] [--remote|--choose-profile] [--debug-log] [--xml-log=%7] [--log-dir=%8] [--status=%3\t[--status-message=%4]] [[--account=%5] --uri=%6]";
        QString output
            = wrap(u2.arg(u1, tr("PROFILE"), tr("STATUS"), tr("MSG"), tr("JID"), tr("URI"), tr("JID|all"), tr("DIR")), textWidth, u1.length() + 1, 0)
                  .replace('\t', ' '); // non-breakable space ;)

        output += '\n';
        output += tr("Psi is a cross-platform XMPP client designed for experienced users.");
        output += "\n\n";
        output += tr("Options:");
        output += '\n';
        output += optionsHelp(textWidth);
        output += '\n';
        output += tr("Go to <https://psi-im.org/> for more information about Psi.");
        show(output);
    }

    void showVersion()
    {
        QString info = QString("%1 %2\nQt %3\n").arg(ApplicationInfo::name()).arg(ApplicationInfo::version(), qVersion())
            + QString(tr("Compiled with Qt %1", "%1 will contain Qt version number")).arg(QT_VERSION_STR);
#ifdef Q_OS_MACOS
        info += QStringLiteral("\nQt TLS backend: %1\nQt TLS runtime: %2\nQt TLS 1.3 supported: %3")
                    .arg(QSslSocket::activeBackend(), QSslSocket::sslLibraryVersionString(),
                         QSslSocket::isProtocolSupported(QSsl::TlsV1_3) ? QStringLiteral("yes") : QStringLiteral("no"));
#endif
        show(info);
    }

    void show(const QString &text)
    {
#ifdef Q_OS_WIN
        QMessageBox::information(0, ApplicationInfo::name(), text);
#else
        puts(qPrintable(text));
#endif
    }

    virtual ~PsiCli() { }
};

#endif // PSICLI_H
