/******************************************************************************
 * session.h
 * rf-analyse - the file being looked at: its tracks, the window and the cursor,
 * and the spectra and statistics worked out for them
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 RF-tools contributors
 *
 * This file is part of RF-tools.
 ******************************************************************************/

#pragma once

#include "analysis.h"
#include "timebase.h"
#include "trackreader.h"

#include <QColor>
#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <QTimer>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

// A curve of the combined view that is not a track: the stack of the tracks aligned (their mean), or the noise it removes (what each track
// has more than the stack, or, for all of them at once, the spread of the tracks round it, drawn as a band both sides of 0).
struct Trace
{
    // The track whose colour and name it has (-1: the stack, or the residue of all of them).
    int track = -1;
    QString label;
    bool band = false;
    std::vector<float> wave;
    rfx::Spectrum spectrum;
};

// What the worker made for one state of the session.
struct AnalysisResult
{
    quint64 generation = 0;
    qint64 windowStart = 0;
    qint64 windowLength = 0;
    // For every track (empty for the ones not shown): the samples of the window in
    // the units of the converter with the most bits.
    std::vector<std::vector<float>> wave;
    // With the stack or the residue asked for, and tracks aligned to make them from: the curves the combined view draws in place of the tracks.
    std::vector<Trace> traces;
    // The spectrum and the statistics of the stretch the cursor or the zone stands
    // for.
    std::vector<rfx::Spectrum> spectra;
    std::vector<rfx::SampleStats> stats;
    // For every track: whether the stretch the spectrum and the statistics are made over
    // lies past the end of the track (or too little of it is inside), so that there is
    // nothing to say.
    std::vector<bool> pastEnd;
    qint64 analysedCenter = 0;
    qint64 analysedLength = 0;
    bool range = false;
    QString error;
};

// Where the analysis is made: the bar, or the zone that was dragged.
struct Selection
{
    qint64 center = 0;
    qint64 length = 0;
    bool range = false;
    qint64 first = 0;
    qint64 last = 0;
};

class Session : public QObject
{
    Q_OBJECT

public:
    // The window is never shorter than this, nor longer than this.
    static constexpr qint64 kShortestWindow = 256;
    static constexpr qint64 kLongestWindow = qint64(1) << 22;
    static constexpr qint64 kDefaultWindow = 16384;
    // The longest stretch a spectrum is made from.
    static constexpr qint64 kLongestAnalysis = qint64(1) << 22;

    explicit Session(QObject *parent = nullptr);
    ~Session() override;

    // One file to open: an .rfx archive, or a raw capture whose format and rate were
    // given. `shownAs` is the path to show when the file is a copy made to be read
    // (a decoded FLAC).
    struct Source
    {
        QString path;
        bool capture = false;
        rfx::CaptureSpec spec;
        QString shownAs;
    };

    // Open one file or several: their tracks come one after the other, in the order
    // given. False, with the reason, when one of them cannot be read; nothing is
    // opened then.
    bool open(const std::vector<Source> &sources, QString *error);
    bool open(const QString &path, QString *error);
    bool openCapture(const QString &path, const rfx::CaptureSpec &spec, QString *error, const QString &shownAs = QString());
    void close();
    bool isOpen() const { return !m_sources.empty(); }

    // The files, as shown, and the bytes they take.
    int sourceCount() const { return static_cast<int>(m_sources.size()); }
    QStringList paths() const;
    QString path() const { return m_sources.empty() ? QString() : m_sources.front().shownAs; }
    uint64_t fileSize() const;
    bool hasArchive() const;

    // The tracks.
    int trackCount() const;
    const rfx::SourceMeta &track(int k) const;
    QColor color(int k) const;
    bool visible(int k) const;
    void setVisible(int k, bool on);
    int selected() const { return m_selected; }
    void setSelected(int k);
    // Where a track comes from: from an archive (which may predict it from others) or
    // from a capture on its own; the path of that file, as opened; the number of its
    // first track among all; the bytes it takes (the whole file for a capture).
    bool inArchive(int k) const;
    QString sourcePath(int k) const;
    // The number of track k in the file it is in (from 0).
    size_t localTrack(int k) const;
    int firstTrackOfSource(int k) const;
    uint64_t storedBytes(int k) const;
    // The first reference of a track of an archive (among all the tracks), or -1 for
    // one that has none; the lag table against it, or null.
    int reference(int k) const;
    const rfx::LagTable *lagTable(int k) const;
    // A track of an archive that has no reference: the one the others of its file are
    // compared with, at the speed it was captured.
    bool isReference(int k) const;
    // The speed of a track of an archive against its reference at a sample, in parts
    // per million (see speedDeviationPpm): 0 for the reference itself, positive faster,
    // negative slower; the window it is measured over.
    double speedAt(int k, qint64 sample) const;
    qint64 speedWindow(int k) const;
    // The speed from the RF itself (off to begin with): the lines of every track are located from its RF (the pass 0 of ld-decode) and
    // the speed is the line spacing against the nominal one, in ppm, for every track whether it has a stored curve or not (the
    // reference and a capture on its own too). It is worked out in the background, a track after the other.
    // The speed measured from the RF, asked for track by track (the selected one for the forms without a track).
    bool rfSpeed(int k) const;
    void setRfSpeed(int k, bool on);
    // The waveform of a track with its time base corrected by that curve (it asks for the curve when there is none).
    bool aligned(int k) const;
    // The combined view with the stack of the aligned tracks (their mean) and the noise it removes, in place of the tracks. The residue is one curve
    // for all the tracks (the spread of the tracks round the stack) or one for each.
    bool stackShown() const { return m_stack; }
    bool residueShown() const { return m_residue; }
    bool combinedResidue() const { return m_combinedResidue; }
    void setStackShown(bool on);
    void setResidueShown(bool on);
    void setCombinedResidue(bool on);
    void setAligned(int k, bool on);
    // The curve is worked out (whether or not the graph of the speed shows it).
    bool curveReady(int k) const;
    // Keep the curves that are worked out in the .rfx files they are of (File > Save TBC curve): the number of tracks kept; the files
    // that cannot take them are left alone. canSaveSpeed: there is such a file.
    bool canSaveSpeed() const;
    int saveSpeedCurves(QString *error);
    // How many tracks have a TBC curve that is worked out here and not in their file (of a kind that can keep it): what is lost if the file is closed.
    int unsavedCurves() const;
    // The tracks whose standard does not agree with the lines found in them, with the standard to suggest ("pal" or "ntsc"): what was found
    // since the last call, which forgets it.
    std::vector<std::pair<int, QString>> takeStandardDoubts();
    // What was captured, of the file of the track (rfx::kMedia; empty when not said or for a capture on its own).
    std::string mediumOf(int k) const;
    // The cover of the file the track is in (empty when it says none, and for a raw capture).
    rfx::FileCover coverOf(int k) const;
    // What each tool did to the file the track is in, oldest first (specification 3.3); empty for a raw capture.
    std::vector<rfx::HistoryEntry> historyOf(int k) const;
    // Asked before the work of a TBC curve (and what is made from it) is started for a track: when it answers false the work is not done. The window
    // asks whether to treat the capture as a LaserDisc, as that work is for LaserDisc captures.
    void setLaserdiscGate(std::function<bool(int)> gate) { m_gate = std::move(gate); }
    // What the person answers to the gate lasts for one action: from the first call that may start the work of the curves to the end of the outermost
    // scope (a window that does several calls for one thing, for several tracks, opens a scope around them). `end` is told when the action is over.
    void setActionEnd(std::function<void()> end) { m_actionEnd = std::move(end); }
    class ActionScope
    {
    public:
        explicit ActionScope(Session *session) : m_session(session) { ++m_session->m_actionDepth; }
        ~ActionScope()
        {
            if (--m_session->m_actionDepth == 0 && m_session->m_actionEnd) {
                m_session->m_actionEnd();
            }
        }
        ActionScope(const ActionScope &) = delete;
        ActionScope &operator=(const ActionScope &) = delete;

    private:
        Session *m_session;
    };
    // The work of the TBC curves waits, after its quick look, for the answer to the question those doubts make (standardsDoubtful): resumeCurves is the
    // answer when nothing is changed. abortCurves is the answer when the files are to be written: the work that started is stopped (it only looked
    // yet) and the tracks that were not finished are returned, to be asked for again (computeCurve) once the files are written.
    void resumeCurves();
    std::vector<int> abortCurves();
    // Put `replacement` (a file written beside the .rfx file `path`, with other metadata) in place of it, without closing anything: the work that reads
    // the file is stopped, the file is let go, replaced and read again, and what is shown (the window, the cursor, the tracks shown, the curves) stays
    // as it is. The samples must be the same. False, with `error`, when it cannot (`replacement` is then removed); when the file cannot be read again
    // the session is closed.
    bool replaceFile(const QString &path, const QString &replacement, QString *error);
    bool rfSpeed() const { return rfSpeed(m_selected); }
    void setRfSpeed(bool on) { setRfSpeed(m_selected, on); }
    // Whether some track's speed is still being worked out.
    bool rfSpeedBusy() const { return m_rfBusy.load() > 0; }
    // The tracks being worked on at the same time, and how far they are on average, in percent.
    int rfWorkingTracks() const;
    int rfMeanPercent() const;
    // Where the speed of track k stands for the list of tracks: -1 nothing is being done for it, -2 it waits for its turn, else the percent done.
    int rfProgressOf(int k) const;
    // Work out the TBC curve of track k (the lines of pass 0, from which the speed and the time base correction are made) without asking for anything
    // to be shown: the list of tracks shows how far it is. Nothing is done for a track that has it, or is being worked on.
    void computeCurve(int k);
    // Whether there is a speed to draw for the track (from the RF, once it is made; else against its reference).
    bool hasSpeed(int k) const;
    // Whether the speed of the track is 0 because it is the reference (not so when it is made from the RF).
    bool speedIsZero(int k) const { return !rfSpeed(k) && isReference(k); }
    // Bits the track carries, and the most of any track (what the waveform is in).
    int bits(int k) const;
    int displayBits() const { return m_displayBits; }

    // The capture.
    qint64 totalSamples() const { return m_total; }
    double rateHz() const { return m_rateHz; }
    bool rateKnown() const { return m_rateKnown; }
    double bandHighHz() const;
    double seconds(qint64 samples) const { return static_cast<double>(samples) / m_rateHz; }

    // The window the waveform shows.
    qint64 windowStart() const { return m_windowStart; }
    qint64 windowLength() const { return m_windowLength; }
    void setWindowStart(qint64 start);
    void scrollWindow(qint64 delta);
    // Zoom around `anchor` (a sample), keeping it where it is on the screen if it
    // is on it.
    void zoomBy(double factor, qint64 anchor);
    void resetZoom();
    // Move the window by `delta` and the bar with it.
    void pageBy(qint64 delta);
    void goToStart();
    // The window at the end of the longest track, with the bar at its last samples.
    void goToEnd();

    // The bar and the zone.
    Selection selection() const;
    void setCursor(qint64 sample, bool follow = false);
    void setRange(qint64 a, qint64 b);
    int fftSize() const { return m_fftSize; }
    void setFftSize(int size);

    const AnalysisResult &result() const { return m_result; }
    // A compressed capture is decoded where it is looked at, which takes a moment: so that something is shown while it
    // does, a rough spectrum of the whole capture is made in the background (a few places, a short stretch at each, from a
    // small number of reads). The one of the track `k` nearest to the bar, or null when there is none (yet, or for a track
    // that is read quickly).
    std::shared_ptr<const rfx::Spectrum> coarseSpectrum(int k) const;
    // Whether the rough one is to be shown now: the result for the state now is late.
    bool coarseWanted() const;
    // Whether the result is the one for the state now (nothing is being worked on).
    bool upToDate() const { return m_result.generation == m_generation.load(); }

signals:
    void opened();
    void closed();
    // Anything the views draw from changed (the window, the bar, which tracks).
    void changed();
    // The worker has a new result.
    void resultReady();
    // The result for the state now is late (the views may show the rough spectrum meanwhile).
    void staleResult();
    // The rough spectra have a new one.
    void overviewReady();
    // The speed from the RF was switched, or one more track of it is made.
    void rfSpeedChanged();
    void rfSpeedProgress();
    // The quick look at the start of the work of the TBC curves found tracks whose standard is not the one of their lines (takeStandardDoubts).
    void standardsDoubtful();
    // The metadata of the tracks (their names too) changed; the files are the same.
    void tracksChanged();

private:
    void refresh();
    void clampWindow();
    void startOverview();
    void startRfSpeed(int only);
    std::shared_ptr<const std::vector<std::pair<double, double>>> curveOf(int k) const;
    double rfSpeedAt(int k, qint64 sample) const;

    struct Loaded
    {
        std::unique_ptr<rfx::TrackReader> reader;
        QString shownAs;
        int first = 0;
    };
    struct TrackRef
    {
        int source = 0;
        size_t local = 0;
    };
    std::vector<Loaded> m_sources;
    std::vector<TrackRef> m_tracks;
    std::vector<bool> m_visible;
    int m_selected = 0;
    int m_displayBits = 10;
    qint64 m_total = 0;
    double m_rateHz = 75e6;
    bool m_rateKnown = false;
    qint64 m_windowStart = 0;
    qint64 m_windowLength = kDefaultWindow;
    qint64 m_cursor = 0;
    qint64 m_rangeEnd = -1;
    int m_fftSize = 4096;
    AnalysisResult m_result;
    std::atomic<quint64> m_generation{0};
    // The generation of the result that was last taken in.
    std::atomic<quint64> m_applied{0};
    QThreadPool m_pool;
    // The rough spectra of the tracks, made by a thread of their own; `m_openId` changes when the files change, which
    // ends what that was doing.
    struct Overview
    {
        std::vector<qint64> centers;
        std::vector<std::shared_ptr<const rfx::Spectrum>> spectra;
    };
    QThreadPool m_overviewPool;
    // The speed from the RF: per track, the speed in ppm at the centre of each field (sample, ppm), or null while it is not made.
    using SpeedCurve = std::vector<std::pair<double, double>>;
    std::vector<bool> m_rfOn;
    std::vector<bool> m_rfSaved;   // (the curve of the track is in its file: it was read from it, or it was kept there)
    std::vector<bool> m_aligned;
    bool m_alignPlaced = false;
    bool m_stack = false;
    bool m_residue = false;
    bool m_combinedResidue = true;
    void placeAligned();
    QThreadPool m_speedPool;
    std::vector<std::shared_ptr<const SpeedCurve>> m_rfCurves;
    // What pass 0 found in each track (the fields), from which the curve above and the time base are made.
    struct RfData
    {
        std::vector<rfx::Field> fields;
        bool pal = false;
        double rate = 0.0;
    };
    std::vector<std::shared_ptr<const RfData>> m_rfData;
    std::vector<std::pair<int, QString>> m_standardDoubts;
    // (what the quick look found, guarded by m_doubtMutex with the two below: tracks that have not looked yet, and the question is open)
    mutable std::mutex m_doubtMutex;
    std::function<bool(int)> m_gate;
    std::function<void()> m_actionEnd;
    int m_actionDepth = 0;
    bool allowed(int k) const { return !m_gate || m_gate(k); }
    std::atomic<int> m_detecting{0};
    bool m_asking = false;
    std::vector<std::shared_ptr<const TimeBase>> m_timebases;
    std::shared_ptr<const TimeBase> timebaseOf(int k);
    std::vector<bool> m_rfStarted;
    std::atomic<int> m_rfBusy{0};
    // Per track, the percent done while it is being worked on (-1 otherwise).
    std::unique_ptr<std::atomic<int>[]> m_rfPct;
    size_t m_rfPctCount = 0;
    std::atomic<bool> m_speedStop{false};
    mutable std::mutex m_overviewMutex;
    std::vector<std::shared_ptr<const Overview>> m_overview;
    std::atomic<quint64> m_openId{0};
    QElapsedTimer m_waiting;
    QTimer m_staleTimer;
};
