/******************************************************************************
 * coverwidget.cpp
 * rfx-gui-common - the cover of an .rfx file, as the windows show it with what they know of the file
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 RF-tools contributors
 *
 * This file is part of RF-tools.
 ******************************************************************************/

#include "coverwidget.h"

#include "coverimage.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QMouseEvent>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace {

constexpr qint64 kMaxFile = 12 * 1024 * 1024;

bool isWeb(const QString &text)
{
    return text.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) || text.startsWith(QLatin1String("https://"), Qt::CaseInsensitive);
}

// The picture kept in a file next to the .rfx: its path may be relative to the folder of the .rfx file (and use / whatever the system)
QString localPath(const QString &source, const QString &filePath)
{
    QString text = source;
    if (text.startsWith(QLatin1String("file://"), Qt::CaseInsensitive)) {
        text = QUrl(text).toLocalFile();
    }
    if (QFileInfo(text).isAbsolute()) {
        return QDir::cleanPath(text);
    }
    return QDir::cleanPath(QFileInfo(filePath).absoluteDir().absoluteFilePath(text));
}

// A label that can be clicked
class ClickableLabel : public QLabel
{
public:
    std::function<void()> onClick;

protected:
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && onClick) {
            onClick();
        }
        QLabel::mouseReleaseEvent(event);
    }
};

} // namespace

CoverWidget::CoverWidget(QWidget *parent) : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    auto *image = new ClickableLabel;
    image->setObjectName(QStringLiteral("coverPicture"));
    image->setAlignment(Qt::AlignCenter);
    image->onClick = [this] {
        if (m_picture.isNull()) {
            return;
        }
        // The link opens in the browser when the picture is clicked; without one, the address of a picture on the web is what is opened
        const QString target = !m_link.isEmpty() ? m_link : (isWeb(m_source) ? m_source : QString());
        if (!target.isEmpty()) {
            QDesktopServices::openUrl(QUrl(target));
        }
        emit clicked();
    };
    m_image = image;
    layout->addWidget(m_image, 0, Qt::AlignHCenter);
    m_text = new QLabel;
    m_text->setObjectName(QStringLiteral("coverText"));
    m_text->setWordWrap(true);
    m_text->setAlignment(Qt::AlignCenter);
    m_text->setOpenExternalLinks(true);
    m_text->setForegroundRole(QPalette::PlaceholderText);
    layout->addWidget(m_text);
    hide();
}

void CoverWidget::setRoom(const QSize &room)
{
    m_room = room;
    fit();
}

void CoverWidget::showContent(const QPixmap &picture, const QString &text)
{
    m_picture = picture;
    m_text->setText(text);
    m_text->setVisible(!text.isEmpty());
    fit();
    setVisible(!m_picture.isNull() || !text.isEmpty());
}

void CoverWidget::fit()
{
    if (m_picture.isNull()) {
        m_image->clear();
        m_image->setFixedSize(0, 0);
        m_image->hide();
        return;
    }
    const QSize room(std::max(100, m_room.width()), m_room.height());
    const QPixmap shown = (m_fill || m_picture.width() > room.width() || m_picture.height() > room.height()) ? m_picture.scaled(room, Qt::KeepAspectRatio, Qt::SmoothTransformation) : m_picture;
    m_image->setPixmap(shown);
    m_image->setFixedSize(shown.size());
    const QString target = !m_link.isEmpty() ? m_link : (isWeb(m_source) ? m_source : QString());
    m_image->setCursor(target.isEmpty() ? Qt::ArrowCursor : Qt::PointingHandCursor);
    m_image->setToolTip(target.isEmpty() ? tr("%1 × %2").arg(m_picture.width()).arg(m_picture.height()) : tr("Opens %1").arg(target));
    m_image->show();
}

void CoverWidget::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    fit();
}

void CoverWidget::setContent(const QByteArray &image, const QString &source, const QString &link, const QString &filePath)
{
    m_link = isWeb(link) ? link : QString();
    m_source = source;
    if (!image.isEmpty()) {
        showContent(QPixmap::fromImage(CoverImage::fromData(image)), QString());
        return;
    }
    if (source.isEmpty()) {
        // (a link with no picture is shown as a link)
        showContent(QPixmap(), m_link.isEmpty() ? QString() : tr("<a href=\"%1\">%1</a>").arg(m_link.toHtmlEscaped()));
        return;
    }
    if (isWeb(source)) {
        // (a web address is not fetched by the window: it is shown, and opens in the browser when the user clicks it)
        showContent(QPixmap(), tr("The picture of the cover is at <a href=\"%1\">%1</a>").arg(source.toHtmlEscaped()));
        return;
    }
    const QString path = localPath(source, filePath);
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxFile) {
        showContent(QPixmap(), tr("The picture of the cover is not there: %1").arg(QDir::toNativeSeparators(path).toHtmlEscaped()));
        return;
    }
    const QImage picture = CoverImage::fromData(file.readAll());
    showContent(QPixmap::fromImage(picture), picture.isNull() ? tr("The picture of the cover cannot be read: %1").arg(QDir::toNativeSeparators(path).toHtmlEscaped()) : QString());
}
