/******************************************************************************
 * history.h
 * rfx library - the history of an .rfx file: what each tool did to it (specification 3.3)
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 RF-tools contributors
 *
 * This file is part of RF-tools.
 ******************************************************************************/

#pragma once

#include <string>
#include <vector>

namespace rfx {

// One entry of the history: the same members as an entry of the history of an LDX file (specification 12 of its container format), so that an LDX file made from an
// .rfx one takes them as they are. An entry of another tool is never changed: it is kept as it was read (`raw`, the compact JSON object), with the members this
// program does not know.
struct HistoryEntry
{
    // The program (`rfx`, `rf-packer`, `rf-analyse`, `rf-requantize`) and its version, as it names its versions.
    std::string tool;
    std::string version;
    // What it did: `pack`, `merge`, `extract`, `remove`, `add`, `tag`, `requantize`, `metadata`, `tbc-curve`, `edit`, `process`...
    std::string command;
    // The program that asked this one to do it, when another one ran it (from the environment variable RFX_HISTORY_VIA); empty: none.
    std::string via;
    // UTC, ISO 8601 ("2026-11-18T21:25:51Z").
    std::string time;
    // A sentence for a person; empty: none.
    std::string detail;
    // The arguments of the program as given; empty: not recorded.
    std::vector<std::string> arguments;
    // The entry as it was read, when it was read (written back as it is); empty for an entry made here.
    std::string raw;

    bool operator==(const HistoryEntry &o) const { return tool == o.tool && version == o.version && command == o.command && via == o.via && time == o.time && detail == o.detail && arguments == o.arguments; }
};

// Who is writing: set once by each program (its name, its version, and the arguments it was given when they are worth keeping: the command line tool does, a window does not).
void setHistoryContext(const std::string &tool, const std::string &version, const std::vector<std::string> &arguments = {});

// An entry for what is being done now: the program and its version, the time (UTC, now), `via` from the environment, and the arguments of the context.
HistoryEntry newHistoryEntry(const std::string &command, const std::string &detail = std::string());

// The entry as a compact JSON object (its `raw` when it has one), and the history as a compact JSON array.
std::string historyEntryJson(const HistoryEntry &entry);
std::string historyJson(const std::vector<HistoryEntry> &history);

// The history in a JSON document (an array of objects); entries that are not objects are left out. Never throws.
std::vector<HistoryEntry> parseHistoryJson(const std::string &json);

// The history of a file made from these files (their histories in the order of the files, an entry that is in two of them once), then `entry`.
std::vector<HistoryEntry> historyAfter(const std::vector<const std::vector<HistoryEntry> *> &from, const HistoryEntry &entry);

// An entry as a line for a person: "2026-11-18 21:25:51  rfx 0.3 (merge) detail".
std::string describeHistoryEntry(const HistoryEntry &entry);

} // namespace rfx
