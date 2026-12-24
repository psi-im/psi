/*
 * Copyright (C) 2008  Remko Troncon
 * Licensed under the GNU GPL license.
 * See COPYING for details.
 */

#include "Certificates/CertificateHelpers.h"

#include "Certificates/CertificateErrorDialog.h"
#include "xmpp.h"

#include <QDebug>
#include <QDir>
#include <QDomDocument>
#include <QFile>
#include <QMessageBox>
#include <QStringList>
#include <QtCrypto>
#include <QtDebug>

using namespace QCA;

/**
 * \class CertificateHelpers
 * \brief A class providing utility functions for Certificates.
 */

/**
 * \brief Returns the collection of all available certificates.
 * This collection includes the system-wide certificates, as well as any
 * custom certificate in the Psi-specific cert dirs.
 */
CertificateCollection CertificateHelpers::allCertificates(const QStringList &storeDirs)
{
    CertificateCollection certs(systemStore());
    for (const auto &s : storeDirs) {
        QDir store(s);

        // Read in PEM certificates
        store.setNameFilters(QStringList("*.crt") + QStringList("*.pem"));
        QStringList cert_files = store.entryList();
        for (const auto &c : std::as_const(cert_files)) {
            // qDebug() << "certutil.cpp: Reading " << store.filePath(*c);
            ConvertResult result;
            Certificate   cert = Certificate::fromPEMFile(store.filePath(c), &result);
            if (result == ConvertGood) {
                certs.addCertificate(cert);
            } else {
                qWarning() << QString("certutil.cpp: Invalid PEM certificate: %1").arg(store.filePath(c));
            }
        }

        // Read in old XML format certificates (DEPRECATED)
        store.setNameFilters(QStringList("*.xml"));
        cert_files = store.entryList();
        for (const auto &cf : std::as_const(cert_files)) {
            qWarning() << "Loading certificate in obsolete XML format: " << store.filePath(cf);
            QFile f(store.filePath(cf));
            if (!f.open(QIODevice::ReadOnly))
                continue;
            QDomDocument doc;
            bool         ok = bool(doc.setContent(&f));
            f.close();
            if (!ok)
                continue;

            QDomElement base = doc.documentElement();
            if (base.tagName() != "store")
                continue;
            QDomNodeList cl = base.elementsByTagName("certificate");

            for (int n = 0; n < int(cl.count()); ++n) {
                QDomElement data = cl.item(n).toElement().elementsByTagName("data").item(0).toElement();
                if (!data.isNull()) {
                    ConvertResult result;
                    Certificate cert = Certificate::fromDER(Base64().stringToArray(data.text()).toByteArray(), &result);
                    if (result == ConvertGood) {
                        certs.addCertificate(cert);
                    } else {
                        qWarning() << "certutil.cpp: Invalid XML certificate: %1" << store.filePath(cf);
                    }
                }
            }
        }
    }
    return certs;
}

QString CertificateHelpers::validityToString(QCA::Validity v)
{
    QString s;
    switch (v) {
    case QCA::ValidityGood:
        s = "Validated";
        break;
    case QCA::ErrorRejected:
        s = "Root CA is marked to reject the specified purpose";
        break;
    case QCA::ErrorUntrusted:
        s = "Certificate not trusted for the required purpose";
        break;
    case QCA::ErrorSignatureFailed:
        s = "Invalid signature";
        break;
    case QCA::ErrorInvalidCA:
        s = "Invalid CA certificate";
        break;
    case QCA::ErrorInvalidPurpose:
        s = "Invalid certificate purpose";
        break;
    case QCA::ErrorSelfSigned:
        s = "Certificate is self-signed";
        break;
    case QCA::ErrorRevoked:
        s = "Certificate has been revoked";
        break;
    case QCA::ErrorPathLengthExceeded:
        s = "Maximum certificate chain length exceeded";
        break;
    case QCA::ErrorExpired:
        s = "Certificate has expired";
        break;
    case QCA::ErrorExpiredCA:
        s = "CA has expired";
        break;
    case QCA::ErrorValidityUnknown:
    default:
        s = "General certificate validation error";
        break;
    }
    return s;
}

QString CertificateHelpers::resultToString(int result, QCA::Validity validity)
{
    QString s;
    switch (result) {
    case QCA::TLS::NoCertificate:
        s = QObject::tr("The server did not present a certificate.");
        break;
    case QCA::TLS::Valid:
        s = QObject::tr("Certificate is valid.");
        break;
    case QCA::TLS::HostMismatch:
        s = QObject::tr("The hostname does not match the one the certificate was issued to.");
        break;
    case QCA::TLS::InvalidCertificate:
        s = validityToString(validity);
        break;

    default:
        s = QObject::tr("General certificate validation error.");
        break;
    }
    return s;
}

// shared by PsiAccount and MiniClient
QCA::TLS::IdentityResult CertificateHelpers::identityResult(QCA::TLS *tls, XMPP::QCATLSHandler *tlsHandler)
{
#ifdef IRIS_HAS_XMPP_TLS_IDENTITY
    Q_UNUSED(tls)
    return tlsHandler->peerIdentityResult();
#else
    const auto result = tls->peerIdentityResult();
    // Passing the service domain for SNI also enables QCA's DNS name check.
    // Iris additionally understands id-on-xmppAddr. Only delegate the name
    // decision after QCA has validated the certificate chain.
    if ((result == QCA::TLS::Valid || result == QCA::TLS::HostMismatch) && tlsHandler->XMPPCertCheck())
        return tlsHandler->certMatchesHostname() ? QCA::TLS::Valid : QCA::TLS::HostMismatch;
    return result;
#endif
}

bool CertificateHelpers::checkCertificate(QCA::TLS *tls, XMPP::QCATLSHandler *tlsHandler, QString &tlsOverrideDomain,
                                          QByteArray &tlsOverrideCert, QObject *canceler, const QString &title,
                                          const QString &host)
{
    auto chain = tls->peerCertificateChain();
    if (chain.isEmpty()) {
        qWarning("Certificate chain is empty");
        return false;
    }
    QCA::Certificate cert   = tls->peerCertificateChain().primary();
    int              result = identityResult(tls, tlsHandler);
    QString          hostnameOverrideable;

    if (result == QCA::TLS::HostMismatch) {
        QList<QString> lst = cert.subjectInfo().values(QCA::CommonName);
        if (lst.size() == 1) {
            hostnameOverrideable = lst[0];
        }
        if (!hostnameOverrideable.isEmpty() && hostnameOverrideable == tlsOverrideDomain)
            result = QCA::TLS::Valid;
    }

    // if this cert equals the user trusted certificate, just trust the user's choice.
    if (result != QCA::TLS::Valid && !tlsOverrideCert.isEmpty()) {
        if (cert.toDER() == tlsOverrideCert) {
            result = QCA::TLS::Valid;
        }
    }

    if (result != QCA::TLS::Valid) {
        CertificateErrorDialog errorDialog(title, host, cert, result, tls->peerCertificateValidity(),
                                           hostnameOverrideable, tlsOverrideDomain, tlsOverrideCert);
        if (canceler) {
            QObject::connect(canceler, SIGNAL(disconnected()), &errorDialog, SLOT(reject()), Qt::AutoConnection);
            QObject::connect(canceler, SIGNAL(reconnecting()), &errorDialog, SLOT(reject()), Qt::AutoConnection);
        }
        return (errorDialog.exec() == QDialog::Accepted);
    } else {
        return true;
    }
}
