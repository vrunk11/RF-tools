/******************************************************************************
 * mainwindow.h
 * rf-packer - the window: the list of tracks and the panel with what is known of the one picked
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 RF-tools contributors
 *
 * This file is part of RF-tools.
 ******************************************************************************/

#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include "document.h"

#include <QMainWindow>

#include <map>

class AppearanceMenus;
class QComboBox;
class QFrame;
class QLabel;
class CoverWidget;
class QDoubleSpinBox;
class QSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow();

    Document *document() { return &m_doc; }
    // Open an .rfx file (the list starts from its tracks) or add captures to the list. False when something could not be read.
    bool openArchive(const QString &path);
    // Write the changes in the opened file itself when they are metadata only (Document::canUpdate); false, with a message, when it cannot be done.
    bool updateFile();
    // The history of the opened file, one line for each entry (empty for a new list).
    QStringList historyLines() const;
    bool addCaptures(const QStringList &paths);
    // The track whose information is shown (-1: none).
    void pick(int index);
    int picked() const { return m_picked; }
    bool saveScreenshot(const QString &path);
    // Write the list: asks where (a copy or over the archive) unless `output` is given; the work runs in the program again.
    bool process(const QString &output = QString(), const rfx::PackOptions *options = nullptr);
    // Give the captures of the opened file back, in a folder (asked unless `folder` is given): the track `only` (its number in the file), or all.
    bool unpack(std::optional<size_t> only, const QString &folder = QString());
    bool unpackIn(size_t arch, std::optional<size_t> only, const QString &folder = QString());
    // Locate the lines of the tracks of the opened file from their RF and keep them in it (the TBC curve), asking first.
    bool computePass0(bool ask = true, std::optional<size_t> only = std::nullopt);
    bool computePass0In(size_t arch, bool ask, std::optional<size_t> only);
    // The quick look at the start of the tracks of the file, on its own (the work of the TBC curve starts after it): the system their lines are of, by the number of the track in the file (true for PAL).
    QMap<int, bool> lookAtSystems(const QString &path, bool onlyMissing, std::optional<size_t> only);
    // Once the quick look found the system of the lines of some tracks of the file number `arch`: the tracks
    // whose standard is not the one of their lines are listed, to be changed if the person wants.
    void askStandards(size_t arch, const QMap<int, bool> &pal);
    // Whether the work of the TBC curve is to be done: for a LaserDisc; for a source that is not said, asked (Yes says it is one: the list says LD);
    // for another source, no (and why).
    bool laserdiscWork();
    void syncSource();
    // The cover block shows what the list says of the cover; a change in it goes to the list.
    void syncCover();
    void showHistory();
    void pickCover();
    void chooseCoverSource();
    void chooseCoverLink();
    // Check the tracks of the opened file (only: the track of the file with that number) against the checksums it keeps, by decoding them. Says what it
    // found, unless quiet; true when all is as packed.
    bool verify(std::optional<size_t> only, bool quiet = false);
    // The same for the track number "only" of the file number "arch" of the list (the files of a list are the one it was opened from, and the ones added).
    bool verifyIn(size_t arch, std::optional<size_t> only, bool quiet = false);

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private:
    void buildMenus();
    void rebuildList();
    void refreshInfo();
    void refreshSummary();
    void showInfo(bool shown);
    void syncFormat();
    void newList();
    void chooseArchive();
    void chooseCaptures();
    void chooseArchiveToAdd();
    bool confirmDiscard();
    void editName(const QString &text);
    void editNotes();
    void addSidecar();
    void removeSidecar();
    void move(int index, int delta);
    void removeTrack(int index);

    Document m_doc;
    AppearanceMenus *m_appearance = nullptr;
    int m_picked = -1;
    bool m_editing = false;
    bool m_rebuildQueued = false;
    bool m_infoShown = true;

    QPushButton *m_processButton = nullptr;
    QComboBox *m_codec = nullptr;
    QDoubleSpinBox *m_formatRate = nullptr;
    QSpinBox *m_formatBits = nullptr;
    QPushButton *m_infoButton = nullptr;
    QWidget *m_listHost = nullptr;
    QVBoxLayout *m_listLayout = nullptr;
    QScrollArea *m_listScroll = nullptr;
    QLabel *m_summary = nullptr;
    QLabel *m_hint = nullptr;
    QAction *m_infoAction = nullptr;
    QAction *m_unpackAll = nullptr;
    QAction *m_pass0Action = nullptr;
    QAction *m_verifyAction = nullptr;
    QPushButton *m_verifyAll = nullptr;
    QPushButton *m_verifyTrack = nullptr;
    QPushButton *m_pass0Track = nullptr;
    // What is said of the disc and the signal, for the track picked.
    QComboBox *m_standard = nullptr;
    QComboBox *m_source = nullptr;
    // The cover of the whole file: the picture, where it is when it is not in the file, and the link that opens from it.
    CoverWidget *m_coverView = nullptr;
    QFrame *m_coverBox = nullptr;
    QLabel *m_coverText = nullptr;
    QPushButton *m_coverSet = nullptr;
    QPushButton *m_coverSource = nullptr;
    QPushButton *m_coverLink = nullptr;
    QPushButton *m_coverDrop = nullptr;
    QPushButton *m_updateButton = nullptr;
    QAction *m_historyAction = nullptr;
    // The person said to read a capture whose source is not said as a LaserDisc one, while this list is open (nothing is written in the file for it).
    bool m_assumeLaserdisc = false;
    QLineEdit *m_reference = nullptr;
    QSpinBox *m_copy = nullptr;
    QSpinBox *m_capture = nullptr;
    QComboBox *m_face = nullptr;
    QPushButton *m_cvbs = nullptr;
    QPushButton *m_yc = nullptr;
    void editDisc();
    // The tracks of the opened file that keep the lines of their pass 0 (their numbers in the file; what it says of them), read when the file is
    // opened and when it changes.
    std::map<std::pair<size_t, size_t>, QString> m_pass0Kept;
    void readPass0State();
    // The TBC curve was asked for (by the box of the options, or the button) and some tracks of the file do not have it: how many.
    bool m_curveWanted = false;
    int missingCurves() const;
    bool confirmCurves();
    void updateVerify();

    QWidget *m_info = nullptr;
    QLabel *m_infoTitle = nullptr;
    QLineEdit *m_name = nullptr;
    QDoubleSpinBox *m_rate = nullptr;
    QLabel *m_facts = nullptr;
    QListWidget *m_sidecars = nullptr;
    QPushButton *m_addSidecar = nullptr;
    QPushButton *m_removeSidecar = nullptr;
    QPlainTextEdit *m_notes = nullptr;
    QPushButton *m_deleteNotes = nullptr;
};

#endif // MAINWINDOW_H
