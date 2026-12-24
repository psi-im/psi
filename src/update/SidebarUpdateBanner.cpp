// Ported from MatterLeast Windows auto-update (with author permission).
#include "SidebarUpdateBanner.h"

#include <QMenu>
#include <QAction>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

namespace PsiUpdater {

SidebarUpdateBanner::SidebarUpdateBanner(QWidget* parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("sidebarUpdateBanner"));
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 6, 8, 8);
    layout->setSpacing(0);

    _button = new QPushButton(this);
    _button->setObjectName(QStringLiteral("sidebarUpdateButton"));
    _button->setCursor(Qt::PointingHandCursor);
    _button->setMinimumHeight(43);
    _button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    _button->setAccessibleName(tr("Install Psi update"));
    // Small, permanent call-to-action: no toast, modal dialog or animation.
    _button->setStyleSheet(QStringLiteral(
        "QPushButton#sidebarUpdateButton {"
        " background-color: #218b52; color: white; border: 0;"
        " border-top-left-radius: 7px; border-bottom-left-radius: 7px; padding: 7px 5px; font-weight: 600;"
        " text-align: center; }"
        "QPushButton#sidebarUpdateButton:hover { background-color: #187443; }"
        "QPushButton#sidebarUpdateButton:pressed { background-color: #126038; }"));
    auto* row = new QHBoxLayout;
    row->setSpacing(0);
    row->addWidget(_button, 1);
    auto* more = new QPushButton(QStringLiteral("\u25BE"), this);
    more->setObjectName(QStringLiteral("sidebarUpdateMenuButton"));
    more->setAccessibleName(tr("Update options"));
    more->setCursor(Qt::PointingHandCursor);
    more->setFixedWidth(28);
    more->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    more->setStyleSheet(QStringLiteral(
        "QPushButton { background-color: #218b52; color: white; border: 0;"
        " border-left: 1px solid #52a679; border-top-right-radius: 7px; border-bottom-right-radius: 7px; }"
        "QPushButton:hover { background-color: #187443; }"
        "QPushButton:pressed { background-color: #126038; }"));
    row->addWidget(more);
    layout->addLayout(row);
    _menu = new QMenu(this);
    _primary = _menu->addAction(tr("Restart to install"), this, &SidebarUpdateBanner::activated);
    _menu->addSeparator();
    _menu->addAction(tr("Later"), this, &SidebarUpdateBanner::laterRequested);
    _menu->addAction(tr("Skip this build"), this, &SidebarUpdateBanner::skipRequested);
    connect(more, &QPushButton::clicked, this, [this, more] {
        _menu->popup(more->mapToGlobal(QPoint(more->width() - _menu->sizeHint().width(), more->height())));
    });
    for (QWidget* child : { _button, more })
        child->setContextMenuPolicy(Qt::NoContextMenu);
    setContextMenuPolicy(Qt::CustomContextMenu);
    connect(this, &QWidget::customContextMenuRequested, this,
            [this](const QPoint& pos) { _menu->popup(mapToGlobal(pos)); });

    _progress = new QProgressBar(this);
    _progress->setObjectName(QStringLiteral("sidebarUpdateProgress"));
    _progress->setFixedHeight(3);
    _progress->setTextVisible(false);
    _progress->setStyleSheet(QStringLiteral(
        "QProgressBar { border: 0; background-color: transparent; }"
        "QProgressBar::chunk { background-color: #79d9a5; }"));
    layout->addWidget(_progress);
    _progress->hide();
    connect(_button, &QPushButton::clicked,
            this, &SidebarUpdateBanner::activated);
    hide();
}

void SidebarUpdateBanner::showUpdate(Phase phase, const QString& buildId,
                                     int progressPercent, bool restartQueued,
                                     const QString& error)
{
    QString caption;
    switch (phase) {
    case Phase::Available:
        caption = tr("Update available\nDownload and restart");
        _progress->hide();
        break;
    case Phase::Downloading:
        caption = restartQueued ? tr("Restart after download")
                                : tr("Update available");
        if (progressPercent >= 0)
            caption += tr("\nDownloading %1%").arg(progressPercent);
        else
            caption += tr("\nDownloading...");
        _progress->setRange(0, progressPercent >= 0 ? 100 : 0);
        if (progressPercent >= 0)
            _progress->setValue(progressPercent);
        _progress->show();
        break;
    case Phase::Preparing:
        caption = restartQueued ? tr("Restart when ready")
                                : tr("Update available");
        caption += tr("\nPreparing update...");
        _progress->setRange(0, 0);
        _progress->show();
        break;
    case Phase::Ready:
        caption = tr("Update Psi\nRestart to install");
        _progress->hide();
        break;
    case Phase::Failed:
        caption = tr("Update available\nRetry download");
        _progress->hide();
        break;
    }
    _primary->setText(phase == Phase::Failed ? tr("Retry download")
                      : phase == Phase::Ready ? tr("Restart to install") : tr("Download and restart"));
    _button->setText(caption);
    _button->setAccessibleName(caption.replace(QLatin1Char('\n'), QLatin1Char(' ')));
    _button->setToolTip(error.isEmpty()
        ? tr("Psi update %1").arg(buildId)
        : tr("Psi update %1\n%2").arg(buildId, error));
    show();
}

void SidebarUpdateBanner::clearUpdate()
{
    _menu->hide();
    _progress->hide();
    hide();
}

} // namespace PsiUpdater
