/******************************************************************************
 * mainwindow.cpp
 * rf-packer - the window: the list of tracks and the panel with what is known of the one picked
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 RF-tools contributors
 *
 * This file is part of RF-tools.
 ******************************************************************************/

#include "mainwindow.h"

#include "archive.h"
#include "appearancemenus.h"
#include "capture.h"
#include "collapse.h"
#include "coverimage.h"
#include "coverwidget.h"
#include "format.h"
#include "processdialog.h"
#include "rfsync.h"
#include "standarddialog.h"
#include "sha256.h"
#include "trackrow.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDateTime>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenuBar>
#include <QInputDialog>
#include <QMessageBox>
#include <QProgressDialog>
#include <QThread>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTimer>
#include <QVBoxLayout>

namespace {

constexpr int kListWidth = 430;
constexpr int kInfoWidth = 330;

QColor trackColor(int k)
{
    return QColor::fromHsv((k * 47) % 360, 190, 215);
}

bool isArchiveName(const QString &path)
{
    return path.endsWith(QStringLiteral(".rfx"), Qt::CaseInsensitive);
}

QString localTime(const std::string &iso)
{
    if (iso.empty()) {
        return {};
    }
    const QDateTime t = QDateTime::fromString(QString::fromStdString(iso), Qt::ISODate);
    return t.isValid() ? t.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")) : QString::fromStdString(iso);
}

} // namespace

MainWindow::MainWindow()
{
    setWindowTitle(tr("RF-packer"));
    setAcceptDrops(true);
    {
        QSettings settings;
        m_infoShown = settings.value(QStringLiteral("infoShown"), true).toBool();
        m_appearance = new AppearanceMenus(settings.value(QStringLiteral("themeMode"), static_cast<qint32>(ThemeMode::Auto)).toInt(),
                                           settings.value(QStringLiteral("customPalette")).toString(), settings.value(QStringLiteral("styleName")).toString(), this);
    }

    auto *central = new QWidget(this);
    setCentralWidget(central);
    auto *root = new QHBoxLayout(central);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(8);

    // The list, as in ld-stacker-gui: a title, the lines in a frame, and the buttons under it.
    auto *left = new QWidget(central);
    left->setMinimumWidth(kListWidth);
    auto *leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(4);

    auto *top = new QHBoxLayout;
    m_processButton = new QPushButton(tr("Create RFX…"), left);
    m_processButton->setObjectName(QStringLiteral("processButton"));
    m_processButton->setToolTip(tr("Write the list as an .rfx file"));
    auto *openButton = new QPushButton(tr("Open RFX…"), left);
    openButton->setObjectName(QStringLiteral("openButton"));
    openButton->setToolTip(tr("Load the tracks of an .rfx file into the list"));
    top->addWidget(m_processButton, 1);
    m_updateButton = new QPushButton(tr("Update"), left);
    m_updateButton->setObjectName(QStringLiteral("updateButton"));
    m_updateButton->setToolTip(tr("Write the changes in the opened file itself, with no copy of it: possible when only metadata were changed (the name, the notes, the disc, the source, the cover). It is greyed when more than that changed (use Process)."));
    top->addWidget(m_updateButton);
    top->addWidget(openButton, 1);
    m_codec = new QComboBox(left);
    m_codec->setObjectName(QStringLiteral("codecBox"));
    m_codec->addItem(tr("RFX"), static_cast<int>(Codec::Rfx));
    m_codec->addItem(tr("FLAC"), static_cast<int>(Codec::Flac));
    m_codec->addItem(tr("Raw"), static_cast<int>(Codec::Raw));
    m_codec->setToolTip(tr("How the list is written: RFX (the predictor, smallest), FLAC (an .rfx file that audio programs open, larger), or Raw (the same file with the samples as they are, largest)"));
    top->addWidget(m_codec);
    leftLayout->addLayout(top);

    // What the samples contain, for the whole list: told once for a new list, read from the file for one that was opened.
    auto *format = new QHBoxLayout;
    auto *rateLabel0 = new QLabel(tr("Sample rate"), left);
    rateLabel0->setForegroundRole(QPalette::PlaceholderText);
    m_formatRate = new QDoubleSpinBox(left);
    m_formatRate->setObjectName(QStringLiteral("formatRate"));
    m_formatRate->setRange(0.0, 1000.0);
    m_formatRate->setDecimals(4);
    m_formatRate->setSuffix(QStringLiteral(" MHz"));
    m_formatRate->setSpecialValueText(tr("unknown"));
    auto *bitsLabel = new QLabel(tr("Bit depth"), left);
    bitsLabel->setForegroundRole(QPalette::PlaceholderText);
    m_formatBits = new QSpinBox(left);
    m_formatBits->setObjectName(QStringLiteral("formatBits"));
    m_formatBits->setRange(0, 16);
    m_formatBits->setSuffix(tr(" bits"));
    m_formatBits->setSpecialValueText(tr("unknown"));
    const QString said = tr("What the samples contain. It is said once for the whole list when it is new; the one of an opened file cannot be changed.");
    m_formatRate->setToolTip(said);
    m_formatBits->setToolTip(said);
    format->addWidget(rateLabel0);
    format->addWidget(m_formatRate, 1);
    format->addWidget(bitsLabel);
    format->addWidget(m_formatBits, 1);
    leftLayout->addLayout(format);

    auto *title = new QLabel(tr("Tracks"), left);
    title->setForegroundRole(QPalette::PlaceholderText);
    leftLayout->addWidget(title);

    // What was captured, of the whole list: the work of the TBC curve is for LaserDisc captures.
    auto *sourceRow = new QHBoxLayout;
    auto *sourceLabel = new QLabel(tr("Source"), left);
    m_source = new QComboBox(left);
    m_source->setObjectName(QStringLiteral("sourceCombo"));
    m_source->addItem(tr("unknown"), QString());
    m_source->addItem(tr("LD"), QStringLiteral("ld"));
    m_source->addItem(tr("VHS"), QStringLiteral("vhs"));
    m_source->addItem(tr("VHD"), QStringLiteral("vhd"));
    m_source->addItem(tr("CVBS"), QStringLiteral("cvbs"));
    m_source->setToolTip(tr("What was captured, for the whole file. The TBC curve is worked out for LaserDisc captures (LD); when it is unknown you are asked whether to treat the capture as one."));
    sourceRow->addWidget(sourceLabel);
    sourceRow->addWidget(m_source, 1);
    leftLayout->addLayout(sourceRow);
    connect(m_source, &QComboBox::currentIndexChanged, this, [this](int) {
        m_assumeLaserdisc = false;
        m_doc.setMedium(m_source->currentData().toString());
    });

    m_listScroll = new QScrollArea(left);
    m_listScroll->setWidgetResizable(true);
    m_listScroll->setFrameShape(QFrame::StyledPanel);
    m_listScroll->setFrameShadow(QFrame::Sunken);
    m_listHost = new QWidget;
    m_listLayout = new QVBoxLayout(m_listHost);
    m_listLayout->setContentsMargins(0, 0, 0, 0);
    m_listLayout->setSpacing(0);
    m_listScroll->setWidget(m_listHost);
    leftLayout->addWidget(m_listScroll, 1);

    m_hint = new QLabel(tr("<p style=\"font-size:large\">Drag and drop captures or an .rfx file here</p><p>Captures: .s16 .r16 .s8 .r8 .lds .flac .ldf</p>"), m_listScroll);
    m_hint->setAlignment(Qt::AlignCenter);
    m_hint->setForegroundRole(QPalette::PlaceholderText);

    m_summary = new QLabel(left);
    m_summary->setObjectName(QStringLiteral("summary"));
    m_summary->setForegroundRole(QPalette::PlaceholderText);
    leftLayout->addWidget(m_summary);

    auto *buttons = new QHBoxLayout;
    auto *addButton = new QPushButton(tr("Add track…"), left);
    addButton->setObjectName(QStringLiteral("addButton"));
    addButton->setToolTip(tr("Add captures at the end of the list"));
    m_infoButton = new QPushButton(tr("Info"), left);
    m_infoButton->setCheckable(true);
    m_infoButton->setChecked(m_infoShown);
    m_infoButton->setToolTip(tr("Show or hide the panel with what is known of the selected track (key I)"));
    m_verifyAll = new QPushButton(tr("Check"), left);
    m_verifyAll->setObjectName(QStringLiteral("verifyAll"));
    m_verifyAll->setToolTip(tr("Check the whole file: decode every track and compare it with the SHA-256 the file keeps of its samples"));
    buttons->addWidget(addButton, 1);
    buttons->addWidget(m_verifyAll);
    buttons->addWidget(m_infoButton);
    leftLayout->addLayout(buttons);
    root->addWidget(left);

    // The panel on the right: all that is known of the track picked. The name, the rate, the files that go with it and the
    // notes can be changed there.
    m_info = new QWidget(central);
    m_info->setObjectName(QStringLiteral("infoPanel"));
    m_info->setFixedWidth(kInfoWidth);
    auto *infoLayout = new QVBoxLayout(m_info);
    infoLayout->setContentsMargins(0, 0, 0, 0);
    infoLayout->setSpacing(4);
    // The cover of the file, above what is known of the track (as in ldx-packer): the picture whole in a frame that fits it, and what can be done with it.
    m_coverBox = new QFrame(m_info);
    m_coverBox->setObjectName(QStringLiteral("coverBox"));
    m_coverBox->setFrameShape(QFrame::StyledPanel);
    m_coverBox->setFrameShadow(QFrame::Sunken);
    m_coverBox->setBackgroundRole(QPalette::Base);
    m_coverBox->setAutoFillBackground(true);
    auto *coverLayout = new QVBoxLayout(m_coverBox);
    coverLayout->setContentsMargins(6, 6, 6, 6);
    coverLayout->setSpacing(4);
    m_coverView = new CoverWidget(m_coverBox);
    m_coverView->setObjectName(QStringLiteral("coverView"));
    m_coverView->setRoom(QSize(kInfoWidth - 34, 240));
    coverLayout->addWidget(m_coverView, 0, Qt::AlignHCenter);
    m_coverText = new QLabel(m_coverBox);
    m_coverText->setObjectName(QStringLiteral("coverText"));
    m_coverText->setForegroundRole(QPalette::PlaceholderText);
    m_coverText->setWordWrap(true);
    coverLayout->addWidget(m_coverText);
    auto *coverButtons = new QHBoxLayout;
    m_coverSet = new QPushButton(m_coverBox);
    m_coverSet->setObjectName(QStringLiteral("coverSet"));
    m_coverSource = new QPushButton(tr("Address…"), m_coverBox);
    m_coverSource->setObjectName(QStringLiteral("coverSource"));
    m_coverSource->setToolTip(tr("Keep the address of a picture (a web address, or a path of a file, relative to the folder of the .rfx file) instead of the picture itself. A web address is never fetched by the program."));
    m_coverLink = new QPushButton(tr("Link…"), m_coverBox);
    m_coverLink->setObjectName(QStringLiteral("coverLink"));
    m_coverLink->setToolTip(tr("A web address that opens in the browser when the cover is clicked"));
    m_coverDrop = new QPushButton(m_coverBox);
    m_coverDrop->setObjectName(QStringLiteral("coverDrop"));
    coverButtons->addWidget(m_coverSet);
    coverButtons->addWidget(m_coverSource);
    coverButtons->addWidget(m_coverLink);
    coverButtons->addWidget(m_coverDrop);
    coverLayout->addLayout(coverButtons);
    infoLayout->addWidget(m_coverBox);
    connect(m_coverSet, &QPushButton::clicked, this, &MainWindow::pickCover);
    connect(m_coverSource, &QPushButton::clicked, this, &MainWindow::chooseCoverSource);
    connect(m_coverLink, &QPushButton::clicked, this, &MainWindow::chooseCoverLink);
    connect(m_coverDrop, &QPushButton::clicked, this, [this] {
        // (the same button undoes what was changed, or takes the cover out)
        if (m_doc.coverEdited()) {
            m_doc.undoCover();
        } else {
            m_doc.setCover(rfx::FileCover());
        }
    });

    auto *infoHead = new QHBoxLayout;
    auto *infoLabel = new QLabel(tr("Info"), m_info);
    infoLabel->setForegroundRole(QPalette::PlaceholderText);
    infoHead->addWidget(infoLabel);
    infoHead->addStretch();
    infoLayout->addLayout(infoHead);

    auto *infoScroll = new QScrollArea(m_info);
    infoScroll->setWidgetResizable(true);
    infoScroll->setFrameShape(QFrame::StyledPanel);
    infoScroll->setFrameShadow(QFrame::Sunken);
    auto *infoBody = new QWidget;
    auto *body = new QVBoxLayout(infoBody);
    body->setContentsMargins(8, 8, 8, 8);
    body->setSpacing(6);
    m_infoTitle = new QLabel(infoBody);
    m_infoTitle->setObjectName(QStringLiteral("infoTitle"));
    m_infoTitle->setWordWrap(true);
    body->addWidget(m_infoTitle);

    auto *form = new QGridLayout;
    form->setColumnStretch(1, 1);
    auto *nameLabel = new QLabel(tr("Name"), infoBody);
    nameLabel->setForegroundRole(QPalette::PlaceholderText);
    m_name = new QLineEdit(infoBody);
    m_name->setObjectName(QStringLiteral("infoName"));
    auto *rateLabel = new QLabel(tr("Rate"), infoBody);
    rateLabel->setForegroundRole(QPalette::PlaceholderText);
    m_rate = new QDoubleSpinBox(infoBody);
    m_rate->setObjectName(QStringLiteral("infoRate"));
    m_rate->setRange(0.0, 1000.0);
    m_rate->setDecimals(6);
    m_rate->setSuffix(QStringLiteral(" MHz"));
    m_rate->setSpecialValueText(tr("unknown"));
    m_rate->setReadOnly(true);
    form->addWidget(nameLabel, 0, 0);
    form->addWidget(m_name, 0, 1);
    form->addWidget(rateLabel, 1, 0);
    form->addWidget(m_rate, 1, 1);
    // What is said of the disc and of how the signal was captured (what the person knows: nothing is guessed from the samples).
    const auto label = [infoBody](const QString &text) {
        auto *l = new QLabel(text, infoBody);
        l->setForegroundRole(QPalette::PlaceholderText);
        return l;
    };
    m_standard = new QComboBox(infoBody);
    m_standard->setObjectName(QStringLiteral("infoStandard"));
    m_standard->addItem(tr("not said"), QString());
    for (const auto &s : {std::make_pair("pal", "PAL"), std::make_pair("ntsc", "NTSC"), std::make_pair("pal-m", "PAL-M"), std::make_pair("secam", "SECAM"), std::make_pair("ntsc-vhd", "NTSC-VHD")}) {
        m_standard->addItem(QString::fromLatin1(s.second), QString::fromLatin1(s.first));
    }
    m_standard->setToolTip(tr("The video standard of the disc"));
    m_reference = new QLineEdit(infoBody);
    m_reference->setObjectName(QStringLiteral("infoReference"));
    m_reference->setPlaceholderText(tr("a catalogue number, a title..."));
    m_reference->setToolTip(tr("A reference of the disc"));
    m_copy = new QSpinBox(infoBody);
    m_copy->setObjectName(QStringLiteral("infoCopy"));
    m_copy->setRange(0, 999);
    m_copy->setSpecialValueText(tr("not said"));
    m_copy->setToolTip(tr("The number of the physical copy of the disc (the exemplar) the capture was made from"));
    m_capture = new QSpinBox(infoBody);
    m_capture->setObjectName(QStringLiteral("infoCapture"));
    m_capture->setRange(0, 999);
    m_capture->setSpecialValueText(tr("not said"));
    m_capture->setToolTip(tr("The number of the capture: a copy of the disc can be captured several times"));
    m_face = new QComboBox(infoBody);
    m_face->setObjectName(QStringLiteral("infoFace"));
    m_face->addItem(tr("not said"), QString());
    for (const char *f : {"A", "B", "AB", "BA"}) {
        m_face->addItem(QString::fromLatin1(f), QString::fromLatin1(f));
    }
    m_face->setToolTip(tr("The face of the disc: A, B, or both in the file (AB: A then B, BA: B then A)"));
    m_cvbs = new QPushButton(tr("CVBS"), infoBody);
    m_cvbs->setObjectName(QStringLiteral("infoCvbs"));
    m_yc = new QPushButton(tr("Y/C"), infoBody);
    m_yc->setObjectName(QStringLiteral("infoYc"));
    for (QPushButton *b : {m_cvbs, m_yc}) {
        b->setCheckable(true);
        b->setToolTip(tr("The signal that was captured: composite (CVBS) or separate luma and chroma (Y/C). Click again to say nothing."));
    }
    auto *signalRow = new QHBoxLayout;
    signalRow->addWidget(m_cvbs);
    signalRow->addWidget(m_yc);
    signalRow->addStretch();
    form->addWidget(label(tr("Standard")), 2, 0);
    form->addWidget(m_standard, 2, 1);
    form->addWidget(label(tr("Reference")), 3, 0);
    form->addWidget(m_reference, 3, 1);
    form->addWidget(label(tr("Disc copy")), 4, 0);
    form->addWidget(m_copy, 4, 1);
    form->addWidget(label(tr("Capture no.")), 5, 0);
    form->addWidget(m_capture, 5, 1);
    form->addWidget(label(tr("Face")), 6, 0);
    form->addWidget(m_face, 6, 1);
    form->addWidget(label(tr("Signal")), 7, 0);
    form->addLayout(signalRow, 7, 1);
    body->addLayout(form);

    m_facts = new QLabel(infoBody);
    m_facts->setObjectName(QStringLiteral("infoFacts"));
    m_facts->setTextFormat(Qt::RichText);
    m_facts->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_facts->setWordWrap(true);
    body->addWidget(m_facts);
    m_verifyTrack = new QPushButton(tr("Check this track"), infoBody);
    m_verifyTrack->setObjectName(QStringLiteral("verifyTrack"));
    m_verifyTrack->setToolTip(tr("Decode the track and compare it with the SHA-256 the file keeps of its samples"));
    m_pass0Track = new QPushButton(tr("Compute TBC curve"), infoBody);
    m_pass0Track->setObjectName(QStringLiteral("pass0Track"));
    m_pass0Track->setToolTip(tr("Work out the TBC curve of the track from its RF and keep it in the file (the speed of the disc and the time base correction, which rf-analyse then shows at once); the file is only added to"));
    auto *trackButtons = new QHBoxLayout;
    trackButtons->addWidget(m_verifyTrack);
    trackButtons->addWidget(m_pass0Track);
    trackButtons->addStretch();
    body->addLayout(trackButtons);

    auto *sidecarsLabel = new QLabel(tr("Files that go with it"), infoBody);
    sidecarsLabel->setForegroundRole(QPalette::PlaceholderText);
    body->addWidget(sidecarsLabel);
    m_sidecars = new QListWidget(infoBody);
    m_sidecars->setObjectName(QStringLiteral("infoSidecars"));
    m_sidecars->setMaximumHeight(80);
    body->addWidget(m_sidecars);
    auto *sidecarButtons = new QHBoxLayout;
    m_addSidecar = new QPushButton(tr("Add…"), infoBody);
    m_addSidecar->setObjectName(QStringLiteral("addSidecar"));
    m_removeSidecar = new QPushButton(tr("Remove"), infoBody);
    m_removeSidecar->setObjectName(QStringLiteral("removeSidecar"));
    sidecarButtons->addWidget(m_addSidecar);
    sidecarButtons->addWidget(m_removeSidecar);
    sidecarButtons->addStretch();
    body->addLayout(sidecarButtons);

    auto *notesLabel = new QLabel(tr("Notes"), infoBody);
    notesLabel->setForegroundRole(QPalette::PlaceholderText);
    body->addWidget(notesLabel);
    m_notes = new QPlainTextEdit(infoBody);
    m_notes->setObjectName(QStringLiteral("infoNotes"));
    m_notes->setPlaceholderText(tr("A free note, kept in the metadata of the track"));
    m_notes->setMinimumHeight(110);
    body->addWidget(m_notes, 1);
    m_deleteNotes = new QPushButton(tr("Delete note"), infoBody);
    m_deleteNotes->setObjectName(QStringLiteral("deleteNotes"));
    auto *noteButtons = new QHBoxLayout;
    noteButtons->addStretch();
    noteButtons->addWidget(m_deleteNotes);
    body->addLayout(noteButtons);
    infoScroll->setWidget(infoBody);
    infoLayout->addWidget(infoScroll, 1);
    root->addWidget(m_info);

    connect(&m_doc, &Document::changed, this, [this] {
        if (m_rebuildQueued) {
            return;
        }
        m_rebuildQueued = true;
        QTimer::singleShot(0, this, [this] {
            m_rebuildQueued = false;
            rebuildList();
            if (!m_editing) {
                refreshInfo();
            }
        });
    });
    connect(m_codec, &QComboBox::currentIndexChanged, this, [this](int) { m_doc.setCodec(static_cast<Codec>(m_codec->currentData().toInt())); });
    connect(m_formatRate, &QDoubleSpinBox::valueChanged, this, [this](double) { if (m_doc.formatEditable()) m_doc.setFormat(m_formatRate->value() * 1e6, m_formatBits->value()); });
    connect(m_formatBits, &QSpinBox::valueChanged, this, [this](int) { if (m_doc.formatEditable()) m_doc.setFormat(m_formatRate->value() * 1e6, m_formatBits->value()); });
    connect(m_processButton, &QPushButton::clicked, this, [this] { process(); });
    connect(m_updateButton, &QPushButton::clicked, this, [this] { updateFile(); });
    connect(openButton, &QPushButton::clicked, this, &MainWindow::chooseArchive);
    connect(addButton, &QPushButton::clicked, this, &MainWindow::chooseCaptures);
    connect(m_infoButton, &QPushButton::toggled, this, [this](bool on) { showInfo(on); });
    connect(m_name, &QLineEdit::textEdited, this, &MainWindow::editName);
    connect(m_notes, &QPlainTextEdit::textChanged, this, &MainWindow::editNotes);
    connect(m_deleteNotes, &QPushButton::clicked, this, [this] { m_notes->clear(); });
    connect(m_addSidecar, &QPushButton::clicked, this, &MainWindow::addSidecar);
    connect(m_standard, &QComboBox::currentIndexChanged, this, [this](int) { editDisc(); });
    connect(m_reference, &QLineEdit::textEdited, this, [this](const QString &) { editDisc(); });
    connect(m_copy, &QSpinBox::valueChanged, this, [this](int) { editDisc(); });
    connect(m_capture, &QSpinBox::valueChanged, this, [this](int) { editDisc(); });
    connect(m_face, &QComboBox::currentIndexChanged, this, [this](int) { editDisc(); });
    connect(m_cvbs, &QPushButton::clicked, this, [this](bool on) {
        if (on) {
            m_yc->setChecked(false);
        }
        editDisc();
    });
    connect(m_yc, &QPushButton::clicked, this, [this](bool on) {
        if (on) {
            m_cvbs->setChecked(false);
        }
        editDisc();
    });
    connect(m_verifyAll, &QPushButton::clicked, this, [this] { verify(std::nullopt); });
    connect(m_pass0Track, &QPushButton::clicked, this, [this] {
        if (m_picked >= 0 && m_picked < m_doc.count() && m_doc.at(m_picked).fromArchive) {
            computePass0In(m_doc.at(m_picked).arch, true, m_doc.at(m_picked).src);
        }
    });
    connect(m_verifyTrack, &QPushButton::clicked, this, [this] {
        if (m_picked >= 0 && m_picked < m_doc.count() && m_doc.at(m_picked).fromArchive) {
            verifyIn(m_doc.at(m_picked).arch, m_doc.at(m_picked).src);
        }
    });
    connect(m_removeSidecar, &QPushButton::clicked, this, &MainWindow::removeSidecar);
    connect(m_sidecars, &QListWidget::currentRowChanged, this, [this](int row) { m_removeSidecar->setEnabled(row >= 0 && m_name->isEnabled()); });

    buildMenus();
    m_info->setVisible(m_infoShown);
    resize(kListWidth + 16 + (m_infoShown ? kInfoWidth + 8 : 0), 640);
    rebuildList();
    refreshInfo();
}

void MainWindow::buildMenus()
{
    QMenu *file = menuBar()->addMenu(tr("&File"));
    file->addAction(tr("&Create RFX from a new list"), this, &MainWindow::newList)->setShortcut(QKeySequence::New);
    file->addAction(tr("&Open RFX…"), this, &MainWindow::chooseArchive)->setShortcut(QKeySequence::Open);
    file->addAction(tr("&Add track…"), this, &MainWindow::chooseCaptures)->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_T));
    file->addAction(tr("Add the tracks of an .rfx &file…"), this, &MainWindow::chooseArchiveToAdd)->setObjectName(QStringLiteral("addArchive"));
    file->addSeparator();
    m_unpackAll = file->addAction(tr("&Unpack all the tracks…"), this, [this] { unpack(std::nullopt); });
    m_unpackAll->setObjectName(QStringLiteral("unpackAll"));
    m_verifyAction = file->addAction(tr("&Check the file"), this, [this] { verify(std::nullopt); });
    m_verifyAction->setObjectName(QStringLiteral("verifyFile"));
    m_verifyAction->setToolTip(tr("Decode every track of the file and compare it with the SHA-256 the file keeps of its samples (a track alone: its Check button in the panel of information)"));
    m_pass0Action = file->addAction(tr("Compute &TBC curve"), this, [this] { computePass0(); });
    m_pass0Action->setObjectName(QStringLiteral("computePass0"));
    m_pass0Action->setToolTip(tr("Work out the TBC curve of every track from its RF and keep it in the file (the speed of the disc and the time base correction, which rf-analyse then shows at once)."));
    m_historyAction = file->addAction(tr("Show the &history…"), this, &MainWindow::showHistory);
    m_historyAction->setObjectName(QStringLiteral("showHistory"));
    m_historyAction->setToolTip(tr("What each program did to the opened file: when it was packed, edited, merged, requantised..."));
    connect(file, &QMenu::aboutToShow, this, [this] {
        m_unpackAll->setEnabled(!m_doc.archives().empty());
        m_historyAction->setEnabled(!m_doc.archive().isEmpty());
        m_verifyAction->setEnabled(!m_doc.archives().empty());
        m_pass0Action->setEnabled(!m_doc.archives().empty() && m_doc.codec() == Codec::Rfx);
    });
    file->addSeparator();
    file->addAction(tr("&Quit"), this, &QWidget::close)->setShortcut(QKeySequence::Quit);

    QMenu *view = menuBar()->addMenu(tr("&View"));
    m_infoAction = view->addAction(tr("&Info panel"));
    m_infoAction->setCheckable(true);
    m_infoAction->setChecked(m_infoShown);
    m_infoAction->setShortcut(QKeySequence(Qt::Key_I));
    connect(m_infoAction, &QAction::toggled, this, [this](bool on) { showInfo(on); });
    view->addSeparator();
    connect(m_appearance, &AppearanceMenus::themeModeStored, this, [](qint32 mode) { QSettings().setValue(QStringLiteral("themeMode"), mode); });
    connect(m_appearance, &AppearanceMenus::customPaletteStored, this, [](const QString &palette) { QSettings().setValue(QStringLiteral("customPalette"), palette); });
    connect(m_appearance, &AppearanceMenus::styleNameStored, this, [](const QString &name) { QSettings().setValue(QStringLiteral("styleName"), name); });
    connect(m_appearance, &AppearanceMenus::changed, this, [] {
        for (QWidget *widget : QApplication::allWidgets()) {
            widget->update();
        }
    });
    connect(m_appearance, &AppearanceMenus::customizeRequested, this, [this](QWidget *parent) { m_appearance->customize(parent, QApplication::palette()); });
    m_appearance->install(view);

    QMenu *help = menuBar()->addMenu(tr("&Help"));
    help->addAction(tr("&About RF-packer"), this, [this] {
        QMessageBox::about(this, tr("About RF-packer"),
                           tr("<b>RF-packer</b> %1<br>Makes an .rfx file from captures, and changes the tracks of one: add, remove, reorder, code again, edit the metadata.<br>Part of RF-tools, GPL-3.0-or-later.<br><br>Contributors: vrunk11.")
                               .arg(QCoreApplication::applicationVersion()));
    });
}

void MainWindow::showInfo(bool shown)
{
    if (shown == m_infoShown) {
        return;
    }
    const int before = width();
    m_infoShown = shown;
    QSettings().setValue(QStringLiteral("infoShown"), shown);
    const QSignalBlocker a(m_infoButton);
    const QSignalBlocker b(m_infoAction);
    m_infoButton->setChecked(shown);
    m_infoAction->setChecked(shown);
    m_info->setVisible(shown);
    centralWidget()->layout()->activate();
    layout()->activate();
    // The window grows by the width of the panel, and gets it back when the panel goes (unless it is maximised).
    if (!isMaximized() && !isFullScreen()) {
        const int delta = kInfoWidth + 8;
        resize(std::max(kListWidth + 16, before + (shown ? delta : -delta)), height());
    }
}

// The selector of the source shows what the list says.
void MainWindow::syncSource()
{
    const QSignalBlocker blocker(m_source);
    m_source->setCurrentIndex(std::max(0, m_source->findData(m_doc.medium())));
}

// The cover of the file above the information: the picture whole in a frame that fits it, and what the list says of it.
void MainWindow::syncCover()
{
    const rfx::FileCover &c = m_doc.cover();
    const QByteArray image(reinterpret_cast<const char *>(c.image.data()), static_cast<qsizetype>(c.image.size()));
    const QString source = QString::fromStdString(c.imageUrl);
    const QString link = QString::fromStdString(c.linkUrl);
    m_coverView->setContent(image, source, link, m_doc.archive());
    QString text;
    if (!image.isEmpty()) {
        const QImage picture = CoverImage::fromData(image);
        text = tr("Cover · %1 · %2").arg(picture.isNull() ? tr("this picture cannot be read") : tr("%1 × %2").arg(picture.width()).arg(picture.height()), fmt::bytes(static_cast<quint64>(image.size())));
    } else if (!source.isEmpty()) {
        text = tr("Cover kept at %1").arg(source);
    } else {
        text = tr("Cover: none");
    }
    if (m_doc.coverEdited()) {
        text += tr(" · to be written");
    }
    if (!link.isEmpty()) {
        text += QStringLiteral("\n") + tr("Link: %1").arg(link);
    }
    m_coverText->setText(text);
    const bool hasAny = !image.isEmpty() || !source.isEmpty();
    m_coverSet->setText(hasAny ? tr("Change…") : tr("Add…"));
    m_coverSet->setToolTip(tr("Choose a picture of the disc (the sleeve, a photograph) to be the cover of the file: it is shown whole and scaled to at most 800 pixels high"));
    m_coverLink->setText(link.isEmpty() ? tr("Link…") : tr("Link ✎"));
    m_coverDrop->setVisible(hasAny || m_doc.coverEdited() || !link.isEmpty());
    m_coverDrop->setText(m_doc.coverEdited() ? tr("Undo") : tr("Remove"));
}

// A picture is chosen: scaled down to what the file keeps (at most 800 pixels high, a PNG or a JPEG), and put in the list.
void MainWindow::pickCover()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("Cover of the file"), QSettings().value(QStringLiteral("lastDir")).toString(),
                                                      tr("Pictures (*.png *.jpg *.jpeg *.webp *.gif *.bmp);;All files (*)"));
    if (path.isEmpty()) {
        return;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, tr("Cover"), tr("%1 cannot be opened.").arg(QFileInfo(path).fileName()));
        return;
    }
    QByteArray cover;
    QString type;
    QString why;
    if (!CoverImage::prepare(file.readAll(), cover, type, &why)) {
        QMessageBox::warning(this, tr("Cover"), tr("%1 cannot be used as a cover: %2").arg(QFileInfo(path).fileName(), why));
        return;
    }
    QSettings().setValue(QStringLiteral("lastDir"), QFileInfo(path).absolutePath());
    rfx::FileCover c = m_doc.cover();
    c.image.assign(cover.begin(), cover.end());
    c.imageType = type.toStdString();
    m_doc.setCover(c);
}

// The address of a picture kept outside the file (a web address, or a path relative to the folder of the file).
void MainWindow::chooseCoverSource()
{
    bool ok = false;
    const QString text = QInputDialog::getText(this, tr("Cover of the file"), tr("Address of the picture (http or https), or path of a file, relative to the folder of the .rfx file:"),
                                               QLineEdit::Normal, QString::fromStdString(m_doc.cover().imageUrl), &ok).trimmed();
    if (!ok) {
        return;
    }
    rfx::FileCover c = m_doc.cover();
    c.imageUrl = text.toStdString();
    try {
        m_doc.setCover(rfx::checkedCover(c));
    } catch (const std::exception &e) {
        QMessageBox::warning(this, tr("Cover"), QString::fromUtf8(e.what()));
    }
}

// The link that opens when the cover is clicked.
void MainWindow::chooseCoverLink()
{
    bool ok = false;
    const QString text = QInputDialog::getText(this, tr("Link of the cover"), tr("Web address that opens when the cover is clicked (empty for none):"),
                                               QLineEdit::Normal, QString::fromStdString(m_doc.cover().linkUrl), &ok).trimmed();
    if (!ok) {
        return;
    }
    rfx::FileCover c = m_doc.cover();
    c.linkUrl = text.toStdString();
    try {
        m_doc.setCover(rfx::checkedCover(c));
    } catch (const std::exception &e) {
        QMessageBox::warning(this, tr("Cover"), QString::fromUtf8(e.what()));
    }
}

void MainWindow::rebuildList()
{
    syncSource();
    syncCover();
    while (QLayoutItem *item = m_listLayout->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    const int n = m_doc.count();
    if (m_picked >= n) {
        m_picked = n - 1;
    }
    for (int i = 0; i < n; ++i) {
        auto *row = new TrackRow(m_doc.at(i), i + 1, m_doc.state(i), trackColor(i), i == m_picked, i == 0, i == n - 1, m_listHost);
        connect(row, &TrackRow::picked, this, [this](int number) { pick(number - 1); });
        connect(row, &TrackRow::moved, this, [this](int number, int delta) { move(number - 1, delta); });
        connect(row, &TrackRow::removeAsked, this, [this](int number) { removeTrack(number - 1); });
        connect(row, &TrackRow::unpackAsked, this, [this](int number) { unpackIn(m_doc.at(number - 1).arch, m_doc.at(number - 1).src); });
        connect(row, &TrackRow::restoreAsked, this, [this](int number) { m_doc.restore(number - 1); });
        m_listLayout->addWidget(row);
    }
    m_listLayout->addStretch(1);
    syncFormat();
    m_hint->setVisible(n == 0);
    m_hint->setGeometry(m_listScroll->viewport()->rect());
    m_processButton->setText(m_doc.archive().isEmpty() || m_doc.archives().size() > 1 ? tr("Create RFX…") : tr("Process…"));
    refreshSummary();
}

void MainWindow::syncFormat()
{
    const QSignalBlocker a(m_formatRate);
    const QSignalBlocker b(m_formatBits);
    const QSignalBlocker c(m_codec);
    m_formatRate->setValue(m_doc.rateHz() / 1e6);
    m_formatBits->setValue(m_doc.bits());
    m_formatRate->setEnabled(m_doc.formatEditable());
    m_formatBits->setEnabled(m_doc.formatEditable());
    m_codec->setCurrentIndex(m_codec->findData(static_cast<int>(m_doc.codec())));
}

void MainWindow::refreshSummary()
{
    const Summary s = m_doc.summary();
    QStringList parts;
    parts << tr("%n track(s)", nullptr, s.kept + s.added);
    if (s.added) {
        parts << tr("%1 new").arg(s.added);
    }
    if (s.removed) {
        parts << tr("%1 removed").arg(s.removed);
    }
    if (s.recoded) {
        parts << tr("%1 to recode").arg(s.recoded);
    }
    if (s.edited) {
        parts << tr("%1 edited").arg(s.edited);
    }
    m_summary->setText(parts.join(QStringLiteral(" · ")));
    m_processButton->setEnabled(m_doc.count() > 0 && (m_doc.archive().isEmpty() || m_doc.isChanged()) && (s.kept + s.added) > 0);
    m_updateButton->setEnabled(m_doc.canUpdate());
    setWindowTitle(m_doc.archive().isEmpty() ? tr("RF-packer") : tr("RF-packer - %1").arg(QFileInfo(m_doc.archive()).fileName()));
}

void MainWindow::pick(int index)
{
    if (index < 0 || index >= m_doc.count()) {
        index = -1;
    }
    if (index == m_picked) {
        return;
    }
    m_picked = index;
    rebuildList();
    refreshInfo();
}

void MainWindow::refreshInfo()
{
    syncSource();
    updateVerify();
    const bool has = m_picked >= 0 && m_picked < m_doc.count();
    const QSignalBlocker a(m_name);
    const QSignalBlocker b(m_rate);
    const QSignalBlocker c(m_notes);
    const QSignalBlocker d(m_sidecars);
    const QSignalBlocker blockStandard(m_standard);
    const QSignalBlocker blockReference(m_reference);
    const QSignalBlocker blockCopy(m_copy);
    const QSignalBlocker blockCapture(m_capture);
    const QSignalBlocker blockFace(m_face);
    for (QWidget *w : std::initializer_list<QWidget *>{m_standard, m_reference, m_copy, m_capture, m_face, m_cvbs, m_yc}) {
        w->setEnabled(has);
    }
    m_sidecars->clear();
    m_name->setEnabled(has);
    m_rate->setReadOnly(true);
    m_rate->setButtonSymbols(QAbstractSpinBox::NoButtons);
    m_rate->setEnabled(has);
    m_rate->setToolTip(tr("The rate cannot be changed once the file is made; it says what the samples contain"));
    m_notes->setEnabled(has);
    m_deleteNotes->setEnabled(has);
    m_addSidecar->setEnabled(has);
    m_removeSidecar->setEnabled(false);
    if (!has) {
        m_standard->setCurrentIndex(0);
        m_reference->clear();
        m_copy->setValue(0);
        m_capture->setValue(0);
        m_face->setCurrentIndex(0);
        m_cvbs->setChecked(false);
        m_yc->setChecked(false);
        m_infoTitle->setText(tr("<i>No track selected</i>"));
        m_name->clear();
        m_rate->setValue(0.0);
        m_notes->clear();
        m_facts->clear();
        return;
    }
    const Entry &e = m_doc.at(m_picked);
    // A capture that is yet to be coded takes its name and its files from where it is; its rate and notes can be given.
    const bool existing = e.fromArchive;
    m_name->setEnabled(existing);
    m_addSidecar->setEnabled(existing);
    m_name->setToolTip(existing ? QString() : tr("The name of a new track is the name of its file"));
    m_infoTitle->setText(QStringLiteral("<b>%1</b>").arg(e.name.toHtmlEscaped()));
    m_standard->setCurrentIndex(std::max(0, m_standard->findData(e.standard)));
    if (m_reference->text() != e.reference) {
        m_reference->setText(e.reference);
    }
    m_copy->setValue(e.copy);
    m_capture->setValue(e.captureNumber);
    m_face->setCurrentIndex(std::max(0, m_face->findData(e.face)));
    m_cvbs->setChecked(e.signal == QLatin1String("cvbs"));
    m_yc->setChecked(e.signal == QLatin1String("yc"));
    m_name->setText(e.name);
    m_rate->setValue(e.rateHz / 1e6);
    if (m_notes->toPlainText() != e.notes) {
        m_notes->setPlainText(e.notes);
    }
    for (const rfx::Sidecar &sc : e.sidecars) {
        m_sidecars->addItem(QString::fromStdString(sc.name) + QStringLiteral(" (") + fmt::bytes(sc.data.size()) + QLatin1Char(')'));
    }

    const rfx::SourceMeta &sm = e.meta;
    const auto times = rfx::captureTimes(e.sidecars);
    QString captured = tr("not known");
    if (times && !times->started.empty()) {
        captured = QString::fromStdString(times->started).replace(QLatin1Char('T'), QLatin1Char(' '));
        if (!times->finished.empty()) {
            captured += QStringLiteral(" → ") + QString::fromStdString(times->finished).replace(QLatin1Char('T'), QLatin1Char(' '));
        }
        if (times->durationSeconds > 0.0) {
            captured += QStringLiteral(" (") + QString::number(times->durationSeconds, 'f', 1) + QStringLiteral(" s)");
        }
    }
    const QString fileDate = sm.fileTime ? localTime(*sm.fileTime) : tr("not known");
    QStringList rows;
    auto add = [&rows](const QString &k, const QString &v) { rows << QStringLiteral("<tr><td style=\"padding-right:10px\"><small>%1</small></td><td>%2</td></tr>").arg(k.toHtmlEscaped(), v.toHtmlEscaped()); };
    add(tr("Captured"), captured);
    add(tr("File date"), fileDate);
    add(tr("Format"), QString::fromStdString(sm.fmt));
    add(tr("Size"), fmt::bytes(sm.size));
    if (existing) {
        if (m_doc.archives().size() > 1) {
            add(tr("File"), QFileInfo(m_doc.archiveOf(m_picked)).fileName());
        }
        add(tr("Stored in .rfx"), fmt::bytes(e.packed) + QStringLiteral(" · ") + fmt::percent(e.packed, sm.size));
        add(tr("Samples"), fmt::count(static_cast<qint64>(sm.words)));
        add(tr("SHA-256"), sm.sha256.empty() ? QStringLiteral("-") : QString::fromStdString(sm.sha256).left(12) + QStringLiteral("…"));
        QStringList refs;
        for (const size_t r : sm.refs) {
            refs << QString::number(r + 1);
        }
        add(tr("Predicted from"), refs.isEmpty() ? tr("none (coded alone)") : tr("track %1").arg(refs.join(QStringLiteral(", "))));
        if (m_doc.codec() == Codec::Rfx) {
            const auto kept = m_pass0Kept.find({e.arch, e.src});
            add(tr("TBC curve"), kept != m_pass0Kept.end() ? kept->second : tr("not kept"));
        }
    }
    m_facts->setText(QStringLiteral("<table>%1</table>").arg(rows.join(QString())));
}

void MainWindow::editDisc()
{
    if (m_picked < 0 || m_picked >= m_doc.count()) {
        return;
    }
    m_editing = true;
    Entry &e = m_doc.edit(m_picked);
    e.standard = m_standard->currentData().toString();
    e.reference = m_reference->text();
    e.copy = m_copy->value();
    e.captureNumber = m_capture->value();
    e.face = m_face->currentData().toString();
    e.signal = m_cvbs->isChecked() ? QStringLiteral("cvbs") : (m_yc->isChecked() ? QStringLiteral("yc") : QString());
    m_doc.touched();
    m_editing = false;
}

void MainWindow::editName(const QString &text)
{
    if (m_picked < 0) {
        return;
    }
    m_editing = true;
    m_doc.edit(m_picked).name = text;
    m_infoTitle->setText(QStringLiteral("<b>%1</b>").arg(text.toHtmlEscaped()));
    m_doc.touched();
    m_editing = false;
}

void MainWindow::editNotes()
{
    if (m_picked < 0) {
        return;
    }
    m_editing = true;
    m_doc.edit(m_picked).notes = m_notes->toPlainText();
    m_doc.touched();
    m_editing = false;
}

void MainWindow::addSidecar()
{
    if (m_picked < 0) {
        return;
    }
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Add files that go with the track"), QSettings().value(QStringLiteral("lastDir")).toString());
    for (const QString &path : files) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            QMessageBox::warning(this, tr("Add"), tr("%1 cannot be read: %2").arg(path, f.errorString()));
            continue;
        }
        const QByteArray bytes = f.readAll();
        rfx::Sidecar sc;
        sc.name = QFileInfo(path).fileName().toStdString();
        sc.data.assign(bytes.begin(), bytes.end());
        rfx::Sha256 hash;
        hash.update(bytes.constData(), static_cast<size_t>(bytes.size()));
        sc.sha256 = hash.finishHex();
        m_doc.edit(m_picked).sidecars.push_back(std::move(sc));
    }
    if (!files.isEmpty()) {
        QSettings().setValue(QStringLiteral("lastDir"), QFileInfo(files.first()).absolutePath());
        m_doc.touched();
    }
}

void MainWindow::removeSidecar()
{
    const int row = m_sidecars->currentRow();
    if (m_picked < 0 || row < 0) {
        return;
    }
    auto &list = m_doc.edit(m_picked).sidecars;
    list.erase(list.begin() + row);
    m_doc.touched();
}

void MainWindow::move(int index, int delta)
{
    m_doc.move(index, delta);
    // The picked and the open lines follow the track they are on.
    if (m_picked == index) {
        m_picked = index + delta;
    } else if (m_picked == index + delta) {
        m_picked = index;
    }
}

void MainWindow::removeTrack(int index)
{
    m_doc.remove(index);
    if (m_picked >= m_doc.count()) {
        m_picked = m_doc.count() - 1;
    }
}

bool MainWindow::confirmDiscard()
{
    if (!m_doc.isChanged()) {
        return true;
    }
    const auto answer = QMessageBox::question(this, tr("RF-packer"), tr("The list has changes that are not written (tracks added, removed or moved, names, notes or the files that go with a track, how it is written). Discard them?"));
    return answer == QMessageBox::Yes;
}

void MainWindow::newList()
{
    if (!confirmDiscard()) {
        return;
    }
    m_assumeLaserdisc = false;
    m_picked = -1;
    m_doc.clear();
}

void MainWindow::chooseArchive()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("Open an .rfx file"), QSettings().value(QStringLiteral("lastDir")).toString(), tr("RFX archives (*.rfx)"));
    if (!path.isEmpty()) {
        openArchive(path);
    }
}

void MainWindow::chooseArchiveToAdd()
{
    const QStringList paths = QFileDialog::getOpenFileNames(this, tr("Add the tracks of .rfx files"), QSettings().value(QStringLiteral("lastDir")).toString(), tr("RFX archives (*.rfx)"));
    if (!paths.isEmpty()) {
        addCaptures(paths);
    }
}

void MainWindow::chooseCaptures()
{
    const QStringList paths = QFileDialog::getOpenFileNames(this, tr("Add captures"), QSettings().value(QStringLiteral("lastDir")).toString(),
                                                            tr("Captures and .rfx files (*.s16 *.r16 *.s8 *.r8 *.lds *.flac *.ldf *.rfx);;All files (*)"));
    if (!paths.isEmpty()) {
        addCaptures(paths);
    }
}

// What was done to the opened file, one line for each entry of its history (the same as ldx-packer shows).
QStringList MainWindow::historyLines() const
{
    QStringList lines;
    int number = 0;
    for (const rfx::HistoryEntry &e : m_doc.history()) {
        lines << QStringLiteral("%1. %2").arg(++number).arg(QString::fromStdString(rfx::describeHistoryEntry(e)));
    }
    return lines;
}

void MainWindow::showHistory()
{
    const QStringList lines = historyLines();
    QMessageBox box(QMessageBox::Information, tr("History"), lines.isEmpty() ? tr("The history is empty.") : tr("What was done to %1:").arg(QFileInfo(m_doc.archive()).fileName()), QMessageBox::Close, this);
    box.setObjectName(QStringLiteral("historyBox"));
    box.setDetailedText(lines.join(QLatin1Char('\n')));
    box.exec();
}

// The changes of the metadata are written in the opened file itself (nothing is copied), and the file is read again.
bool MainWindow::updateFile()
{
    QString error;
    if (!m_doc.update(&error)) {
        QMessageBox::warning(this, tr("Update"), error);
        return false;
    }
    statusBar()->showMessage(tr("%1 updated").arg(QFileInfo(m_doc.archive()).fileName()), 5000);
    return true;
}

bool MainWindow::openArchive(const QString &path)
{
    if (!confirmDiscard()) {
        return false;
    }
    QString error;
    if (!m_doc.open(path, &error)) {
        QMessageBox::warning(this, tr("Open"), tr("%1 cannot be opened: %2").arg(QFileInfo(path).fileName(), error));
        return false;
    }
    QSettings().setValue(QStringLiteral("lastDir"), QFileInfo(path).absolutePath());
    m_assumeLaserdisc = false;
    m_picked = m_doc.count() > 0 ? 0 : -1;
    readPass0State();
    return true;
}

bool MainWindow::addCaptures(const QStringList &paths)
{
    bool all = true;
    for (const QString &path : paths) {
        QString error;
        if (isArchiveName(path) ? !m_doc.addArchive(path, &error) : !m_doc.addCapture(path, &error)) {
            QMessageBox::warning(this, tr("Add track"), tr("%1 cannot be added: %2").arg(QFileInfo(path).fileName(), error));
            all = false;
        }
    }
    if (!paths.isEmpty()) {
        QSettings().setValue(QStringLiteral("lastDir"), QFileInfo(paths.first()).absolutePath());
        if (m_picked < 0 && m_doc.count() > 0) {
            m_picked = 0;
        }
    }
    return all;
}

bool MainWindow::process(const QString &output, const rfx::PackOptions *options)
{
    QString target = output;
    rfx::PackOptions opts;
    if (options) {
        opts = *options;
    }
    if (target.isEmpty()) {
        // (a list made of several files is written to a new file: it is not any of them)
        ProcessDialog dialog(m_doc.archives().size() > 1 ? QString() : m_doc.archive(), m_doc.codec(), this);
        if (dialog.exec() != QDialog::Accepted) {
            return false;
        }
        target = dialog.output();
        opts = dialog.options();
    }
    // (the TBC curve is for LaserDisc captures: asked about when the source is not said, left out for another one)
    if (opts.keepPass0 && m_doc.codec() == Codec::Rfx && !laserdiscWork()) {
        opts.keepPass0 = false;
    }
    opts.assumeLaserdisc = opts.keepPass0;
    const Job job = m_doc.toJob(target, opts);
    // (asked for while the file is written: if the work is stopped, the question comes back at the end)
    m_curveWanted = opts.keepPass0 && m_doc.codec() == Codec::Rfx;
    ProgressDialog progress(job, this);
    progress.start();
    if (progress.exec() != QDialog::Accepted) {
        if (!progress.error().isEmpty()) {
            QMessageBox::critical(this, tr("RF-packer"), progress.error());
        }
        return false;
    }
    m_curveWanted = false;
    statusBar()->showMessage(tr("%1 written").arg(QFileInfo(target).fileName()), 8000);
    if (m_doc.codec() != Codec::Rfx && m_doc.archives().size() <= 1) {
        return true;
    }
    // What was written is what the list is now.
    const int keep = m_picked;
    m_doc.open(target, nullptr);
    readPass0State();
    m_picked = std::min(keep, m_doc.count() - 1);
    return true;
}

bool MainWindow::unpack(std::optional<size_t> only, const QString &folder)
{
    // The track of the first file, or every track of every file of the list, into one folder.
    if (m_doc.archives().empty()) {
        return false;
    }
    QString target = folder;
    if (target.isEmpty()) {
        QSettings settings;
        const QString start = settings.value(QStringLiteral("unpackDir"), QFileInfo(m_doc.archives().front()).absolutePath()).toString();
        target = QFileDialog::getExistingDirectory(this, only ? tr("Unpack the track into…") : tr("Unpack all the tracks into…"), start);
        if (target.isEmpty()) {
            return false;
        }
        settings.setValue(QStringLiteral("unpackDir"), target);
    }
    if (only) {
        return unpackIn(0, only, target);
    }
    bool all = true;
    for (size_t a = 0; a < m_doc.archives().size() && all; ++a) {
        all = unpackIn(a, std::nullopt, target);
    }
    return all;
}

bool MainWindow::unpackIn(size_t arch, std::optional<size_t> only, const QString &folder)
{
    if (arch >= m_doc.archives().size()) {
        return false;
    }
    QString target = folder;
    if (target.isEmpty()) {
        QSettings settings;
        const QString start = settings.value(QStringLiteral("unpackDir"), QFileInfo(m_doc.archives()[arch]).absolutePath()).toString();
        target = QFileDialog::getExistingDirectory(this, tr("Unpack the track into…"), start);
        if (target.isEmpty()) {
            return false;
        }
        settings.setValue(QStringLiteral("unpackDir"), target);
    }
    Job job;
    job.archive = m_doc.archives()[arch];
    job.output = target;
    job.unpack = true;
    job.only = only;
    job.codec = m_doc.codec();
    job.options.order = rfx::OrderMode::Given;
    ProgressDialog progress(job, this);
    progress.setWindowTitle(tr("Unpacking into %1").arg(QFileInfo(target).fileName()));
    progress.start();
    if (progress.exec() != QDialog::Accepted) {
        if (!progress.error().isEmpty()) {
            QMessageBox::critical(this, tr("RF-packer"), progress.error());
        }
        return false;
    }
    statusBar()->showMessage(tr("Unpacked into %1").arg(QDir::toNativeSeparators(target)), 8000);
    return true;
}

void MainWindow::updateVerify()
{
    const bool archive = !m_doc.archives().empty();
    const bool track = archive && m_picked >= 0 && m_picked < m_doc.count() && m_doc.at(m_picked).fromArchive;
    m_verifyAll->setEnabled(archive);
    m_verifyTrack->setEnabled(track);
    m_pass0Track->setEnabled(track && m_doc.codec() == Codec::Rfx);
}

bool MainWindow::verify(std::optional<size_t> only, bool quiet)
{
    // One track: of the first file. None: every file of the list, one after the other.
    if (only) {
        return verifyIn(0, only, quiet);
    }
    bool all = !m_doc.archives().empty();
    for (size_t a = 0; a < m_doc.archives().size(); ++a) {
        all = verifyIn(a, std::nullopt, quiet) && all;
    }
    return all;
}

bool MainWindow::verifyIn(size_t arch, std::optional<size_t> only, bool quiet)
{
    if (arch >= m_doc.archives().size()) {
        return false;
    }
    const QString path = m_doc.archives()[arch];
    Job job;
    job.archive = path;
    job.verify = true;
    job.only = only;
    job.codec = m_doc.codec();
    job.options.order = rfx::OrderMode::Given;
    ProgressDialog progress(job, this);
    progress.setWindowTitle(only ? tr("Checking track %1 of %2").arg(*only + 1).arg(QFileInfo(path).fileName()) : tr("Checking %1").arg(QFileInfo(path).fileName()));
    progress.start();
    if (progress.exec() != QDialog::Accepted) {
        if (!progress.error().isEmpty() && !quiet) {
            QMessageBox::critical(this, tr("Check"), progress.error());
        }
        return false;
    }
    if (!quiet) {
        QMessageBox::information(this, tr("Check"), progress.lastLine());
    }
    statusBar()->showMessage(progress.lastLine(), 8000);
    return true;
}

// Which tracks of the files of the list keep the lines of their pass 0, and what they are (the system, the number of fields).
void MainWindow::readPass0State()
{
    m_pass0Kept.clear();
    for (size_t a = 0; a < m_doc.archives().size() && m_doc.codec() == Codec::Rfx; ++a) {
        try {
            const rfx::Archive archive(m_doc.archives()[a]);
            for (const auto &entry : archive.pass0()) {
                m_pass0Kept[{a, entry.first}] = tr("kept (%1, %2 fields)").arg(entry.second.pal ? tr("PAL") : tr("NTSC")).arg(entry.second.fields.size());
            }
        } catch (const std::exception &) {
            // (a file that is not read here has nothing to say of them)
        }
    }
    refreshInfo();
}

bool MainWindow::computePass0(bool ask, std::optional<size_t> only)
{
    // One track: of the first file. None: every file of the list.
    if (only) {
        return computePass0In(0, ask, only);
    }
    if (m_doc.archives().empty()) {
        return false;
    }
    if (ask && QMessageBox::question(this, tr("RF-packer"), tr("Work out the TBC curve of the tracks of the %n file(s) from their RF and keep it in the file? It takes minutes on large captures; the file is only added to, nothing in it is coded again.", nullptr, static_cast<int>(m_doc.archives().size()))) != QMessageBox::Yes) {
        return false;
    }
    bool all = true;
    for (size_t a = 0; a < m_doc.archives().size() && all; ++a) {
        all = computePass0In(a, false, std::nullopt);
    }
    return all;
}

bool MainWindow::laserdiscWork()
{
    const QString medium = m_doc.medium();
    if (medium == QLatin1String("ld")) {
        return true;
    }
    if (medium.isEmpty()) {
        // (Yes is how the capture is read for this work, while this list is open: the source is not said in the file for it)
        if (m_assumeLaserdisc) {
            return true;
        }
        const auto answer = QMessageBox::question(this, tr("TBC curve"),
                                                  tr("The source of this file is not said. The TBC curve is worked out for LaserDisc captures: treat this one as a LaserDisc?"),
                                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
        if (answer != QMessageBox::Yes) {
            return false;
        }
        m_assumeLaserdisc = true;
        return true;
    }
    QMessageBox::information(this, tr("TBC curve"),
                             tr("The source of this file is %1: the TBC curve is only worked out for LaserDisc captures.").arg(QString::fromStdString(rfx::mediumName(medium.toStdString()))));
    return false;
}

bool MainWindow::computePass0In(size_t arch, bool ask, std::optional<size_t> only)
{
    if (arch >= m_doc.archives().size()) {
        return false;
    }
    if (m_doc.codec() == Codec::Rfx && !laserdiscWork()) {
        return false;
    }
    const QString path = m_doc.archives()[arch];
    m_curveWanted = true;
    const QString what = only ? tr("the track %1 of %2").arg(*only + 1).arg(QFileInfo(path).fileName()) : tr("the tracks of %1").arg(QFileInfo(path).fileName());
    if (ask && QMessageBox::question(this, tr("RF-packer"), tr("Work out the TBC curve of %1 from their RF and keep it in the file? It takes minutes on large captures; the file is only added to, nothing in it is coded again.").arg(what)) != QMessageBox::Yes) {
        return false;
    }
    Job job;
    job.archive = path;
    job.pass0Only = true;
    job.options.assumeLaserdisc = true;   // (the list says LD; the file on disk may not yet)
    job.only = only;
    job.codec = m_doc.codec();
    job.options.order = rfx::OrderMode::Given;
    // First, on its own: a quick look at the start of the tracks, which tells the system their lines are of. The tracks whose standard seems wrong are
    // listed (to be changed if you want) before the long work starts.
    if (job.codec == Codec::Rfx) {
        const QMap<int, bool> pal = lookAtSystems(path, !only, only);
        if (!pal.isEmpty()) {
            askStandards(arch, pal);
        }
    }
    ProgressDialog progress(job, this);
    progress.setWindowTitle(tr("TBC curve of %1").arg(QFileInfo(path).fileName()));
    progress.start();
    if (progress.exec() != QDialog::Accepted) {
        if (!progress.error().isEmpty()) {
            QMessageBox::critical(this, tr("RF-packer"), progress.error());
        }
        return false;
    }
    m_curveWanted = false;
    statusBar()->showMessage(tr("The TBC curve is kept in %1").arg(QDir::toNativeSeparators(path)), 8000);
    readPass0State();
    return true;
}

QMap<int, bool> MainWindow::lookAtSystems(const QString &path, bool onlyMissing, std::optional<size_t> only)
{
    auto found = std::make_shared<std::map<size_t, rfx::VideoSystem>>();
    auto done = std::make_shared<std::atomic<bool>>(false);
    auto stop = std::make_shared<std::atomic<bool>>(false);
    const double rate = rfx::PackOptions().rateMhz;
    std::thread worker([=] {
        try {
            *found = rfx::lookAtSystems(path, rate, onlyMissing, stop.get(), only);
        } catch (const std::exception &) {
            // (the work says what is wrong with the file)
        }
        *done = true;
    });
    {
        QProgressDialog busy(tr("Looking at the standard of the tracks..."), tr("Skip"), 0, 0, this);
        busy.setWindowTitle(tr("TBC curve"));
        busy.setWindowModality(Qt::WindowModal);
        busy.setMinimumDuration(0);
        while (!*done) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
            if (busy.wasCanceled()) {
                *stop = true;
            }
            QThread::msleep(20);
        }
        worker.join();
    }
    QMap<int, bool> pal;
    if (!*stop) {
        for (const auto &entry : *found) {
            pal.insert(static_cast<int>(entry.first), entry.second == rfx::VideoSystem::Pal);
        }
    }
    return pal;
}

void MainWindow::askStandards(size_t arch, const QMap<int, bool> &pal)
{
    QList<StandardDoubt> doubts;
    for (int i = 0; i < m_doc.count(); ++i) {
        const Entry &e = m_doc.at(i);
        if (!e.fromArchive || e.removed || e.arch != arch || !pal.contains(static_cast<int>(e.src))) {
            continue;
        }
        if (const auto suggestion = rfx::doubtedStandard(e.standard.toStdString(), pal.value(static_cast<int>(e.src)))) {
            doubts.push_back(StandardDoubt{e.name, i, e.standard, QString::fromStdString(*suggestion)});
        }
    }
    if (doubts.isEmpty()) {
        return;
    }
    StandardDialog dialog(doubts, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    for (const auto &change : dialog.accepted()) {
        m_doc.edit(change.first).standard = change.second;
    }
    m_doc.touched();
    refreshInfo();
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    }
}

void MainWindow::dropEvent(QDropEvent *event)
{
    QStringList captures;
    QStringList archives;
    for (const QUrl &url : event->mimeData()->urls()) {
        if (!url.isLocalFile()) {
            continue;
        }
        const QString path = url.toLocalFile();
        if (isArchiveName(path)) {
            archives << path;
        } else {
            captures << path;
        }
    }
    // The first .rfx file dropped on an empty list is opened; the others (and the ones dropped on a list that has tracks) are added to it.
    QStringList more = archives;
    if (m_doc.count() == 0 && !more.isEmpty()) {
        if (!openArchive(more.takeFirst())) {
            return;
        }
    }
    addCaptures(more + captures);
}

// The tracks of the file that should have their TBC curve (it was asked for) and have not.
int MainWindow::missingCurves() const
{
    if (m_doc.codec() != Codec::Rfx) {
        return 0;
    }
    int missing = 0;
    for (int i = 0; i < m_doc.count(); ++i) {
        const Entry &e = m_doc.at(i);
        if (e.fromArchive && !e.removed && m_pass0Kept.find({e.arch, e.src}) == m_pass0Kept.end()) {
            ++missing;
        }
    }
    return missing;
}

// Before quitting: when the TBC curve was asked for and the work was not done for every track (stopped, or not asked for the tracks added since),
// asks whether to do it now. It is kept in the file as soon as it is worked out, so there is nothing to save.
bool MainWindow::confirmCurves()
{
    const int missing = m_curveWanted ? missingCurves() : 0;
    if (missing == 0) {
        return true;
    }
    QMessageBox box(QMessageBox::Question, tr("TBC curve"),
                    tr("The TBC curve was asked for, and %n track(s) of the file do not have it yet. Work it out now?", nullptr, missing),
                    QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, this);
    box.button(QMessageBox::Yes)->setText(tr("Work it out"));
    box.button(QMessageBox::No)->setText(tr("Quit without"));
    switch (box.exec()) {
    case QMessageBox::Yes:
        return computePass0(false, std::nullopt) && missingCurves() == 0;
    case QMessageBox::No:
        return true;
    default:
        return false;
    }
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (confirmDiscard() && confirmCurves()) {
        event->accept();
    } else {
        event->ignore();
    }
}

bool MainWindow::saveScreenshot(const QString &path)
{
    show();
    QApplication::processEvents();
    QTimer::singleShot(0, [] {});
    QApplication::processEvents();
    return grab().save(path);
}
