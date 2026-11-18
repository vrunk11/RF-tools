/******************************************************************************
 * coverimage.h
 * rfx-gui-common - the picture of a disc as the windows show it and keep it in a file
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 RF-tools contributors
 *
 * This file is part of RF-tools.
 ******************************************************************************/

#ifndef COVERIMAGE_H
#define COVERIMAGE_H

#include <QByteArray>
#include <QImage>
#include <QString>

// The cover of an .rfx file (specification 3, the same as the cover of an LDX file) is a PNG or a JPEG, while the pictures people give are of the common
// formats; Qt reads those it has the plugins for.
namespace CoverImage {

// The most a cover is high and the most it weighs (the limits of rfx::FileCover)
constexpr int MaxHeight = 800;
constexpr qint64 MaxBytes = 2 * 1024 * 1024;

// The picture in the data (a file of any format Qt reads); a null image when it cannot be read
QImage fromData(const QByteArray &data);

// The picture of a file as the data of a cover: scaled down to at most MaxHeight pixels high, keeping its shape, and written as a JPEG when it was one (and
// Qt can write one) or as a PNG, in at most MaxBytes. `type` is "image/jpeg" or "image/png". False, with the reason, when it cannot be done.
bool prepare(const QByteArray &fileData, QByteArray &cover, QString &type, QString *error = nullptr);

} // namespace CoverImage

#endif // COVERIMAGE_H
