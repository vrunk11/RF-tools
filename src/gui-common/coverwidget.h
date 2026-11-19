/******************************************************************************
 * coverwidget.h
 * rfx-gui-common - the cover of an .rfx file, as the windows show it with what they know of the file
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 RF-tools contributors
 *
 * This file is part of RF-tools.
 ******************************************************************************/

#ifndef COVERWIDGET_H
#define COVERWIDGET_H

#include <QByteArray>
#include <QPixmap>
#include <QSize>
#include <QString>
#include <QWidget>

class QLabel;

// The cover of an .rfx file (specification 3): the picture whole, in a frame that fits its shape, which opens the link of the cover when it is clicked. The
// picture is the one in the file; or, when there is none, the one the file points to: a file, whose path can be relative to the folder of the .rfx file. **A web
// address is never fetched by the window** (a file that is given to someone must not make their computer ask a server by itself): it is shown as text, and
// clicking it opens it in the browser. A widget that has nothing to show is hidden.
class CoverWidget : public QWidget
{
    Q_OBJECT

public:
    explicit CoverWidget(QWidget *parent = nullptr);

    // What the file keeps: the data of the picture, the place of the picture (a path or a web address), the link, and the file the relative path is relative to
    void setContent(const QByteArray &image, const QString &source, const QString &link, const QString &filePath);
    // The room the picture is fitted to
    void setRoom(const QSize &room);
    bool hasPicture() const { return !m_picture.isNull(); }
    QSize pictureSize() const { return m_picture.size(); }
    // Scale the picture up as well, to fill the room (by default it is only scaled down)
    void setFill(bool fill) { m_fill = fill; fit(); }
    QString link() const { return m_link; }

signals:
    // The picture was clicked (the link is opened by the widget)
    void clicked();

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void fit();
    void showContent(const QPixmap &picture, const QString &text);

    QLabel *m_image = nullptr;
    QLabel *m_text = nullptr;
    QPixmap m_picture;
    QString m_link;
    QString m_source;
    QSize m_room{360, 220};
    bool m_fill = false;
};

#endif // COVERWIDGET_H
