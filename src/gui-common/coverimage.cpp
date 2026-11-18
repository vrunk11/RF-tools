/******************************************************************************
 * coverimage.cpp
 * rfx-gui-common - the picture of a disc as the windows show it and keep it in a file
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 RF-tools contributors
 *
 * This file is part of RF-tools.
 ******************************************************************************/

#include "coverimage.h"

#include <QBuffer>
#include <QImageReader>
#include <QImageWriter>
#include <QObject>

#include <algorithm>

namespace CoverImage {

QImage fromData(const QByteArray &data)
{
    return QImage::fromData(data);
}

namespace {

bool qtWrites(const char *format)
{
    return QImageWriter::supportedImageFormats().contains(format);
}

bool write(const QImage &image, bool jpeg, QByteArray &data)
{
    data.clear();
    QBuffer buffer(&data);
    buffer.open(QIODevice::WriteOnly);
    return image.save(&buffer, jpeg ? "JPEG" : "PNG", jpeg ? 88 : -1);
}

} // namespace

bool prepare(const QByteArray &fileData, QByteArray &cover, QString &type, QString *error)
{
    const QImage image = fromData(fileData);
    if (image.isNull()) {
        if (error) {
            *error = QObject::tr("The picture cannot be read");
        }
        return false;
    }
    QBuffer probe;
    probe.setData(fileData);
    probe.open(QIODevice::ReadOnly);
    const QString format = QString::fromLatin1(QImageReader(&probe).format());
    // A photograph (a JPEG, a WebP) stays a JPEG when a JPEG can be written; the others are PNG
    const bool jpeg = (format == QLatin1String("jpeg") || format == QLatin1String("jpg") || format == QLatin1String("webp")) && qtWrites("jpeg");
    int height = std::min(image.height(), MaxHeight);
    for (;;) {
        const QImage scaled = image.height() > height ? image.scaledToHeight(height, Qt::SmoothTransformation) : image;
        if (!write(scaled, jpeg, cover)) {
            if (error) {
                *error = QObject::tr("The picture cannot be written");
            }
            return false;
        }
        if (cover.size() <= MaxBytes || height <= 200) {
            break;
        }
        height = height * 4 / 5;
    }
    type = jpeg ? QStringLiteral("image/jpeg") : QStringLiteral("image/png");
    if (cover.size() > MaxBytes && error) {
        *error = QObject::tr("The picture is too heavy");
    }
    return cover.size() <= MaxBytes;
}

} // namespace CoverImage
