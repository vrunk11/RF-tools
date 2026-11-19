/******************************************************************************
 * history.cpp
 * rfx library - the history of an .rfx file: what each tool did to it (specification 3.3)
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 RF-tools contributors
 *
 * This file is part of RF-tools.
 ******************************************************************************/

#include "history.h"

#include <QByteArray>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>

#include <algorithm>
#include <cstdlib>

namespace rfx {

namespace {

struct Context
{
    std::string tool = "rfx";
    std::string version;
    std::vector<std::string> arguments;
};

Context &context()
{
    static Context c;
    return c;
}

std::string compact(const QJsonObject &o)
{
    const QByteArray bytes = QJsonDocument(o).toJson(QJsonDocument::Compact);
    return std::string(bytes.constData(), static_cast<size_t>(bytes.size()));
}

QJsonObject toObject(const HistoryEntry &e)
{
    QJsonObject o;
    o.insert(QLatin1String("tool"), QString::fromStdString(e.tool));
    o.insert(QLatin1String("version"), QString::fromStdString(e.version));
    o.insert(QLatin1String("command"), QString::fromStdString(e.command));
    if (!e.via.empty()) {
        o.insert(QLatin1String("via"), QString::fromStdString(e.via));
    }
    o.insert(QLatin1String("time"), QString::fromStdString(e.time));
    if (!e.detail.empty()) {
        o.insert(QLatin1String("detail"), QString::fromStdString(e.detail));
    }
    if (!e.arguments.empty()) {
        QJsonArray a;
        for (const std::string &s : e.arguments) {
            a.append(QString::fromStdString(s));
        }
        o.insert(QLatin1String("arguments"), a);
    }
    return o;
}

std::string text(const QJsonObject &o, const char *key)
{
    const QJsonValue v = o.value(QLatin1String(key));
    return v.isString() ? v.toString().toStdString() : std::string();
}

} // namespace

void setHistoryContext(const std::string &tool, const std::string &version, const std::vector<std::string> &arguments)
{
    context().tool = tool;
    context().version = version;
    context().arguments = arguments;
}

HistoryEntry newHistoryEntry(const std::string &command, const std::string &detail)
{
    HistoryEntry e;
    e.tool = context().tool;
    e.version = context().version;
    e.command = command;
    if (const char *via = std::getenv("RFX_HISTORY_VIA")) {
        e.via = via;
    }
    e.time = QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toStdString();
    e.detail = detail;
    e.arguments = context().arguments;
    return e;
}

std::string historyEntryJson(const HistoryEntry &entry)
{
    return entry.raw.empty() ? compact(toObject(entry)) : entry.raw;
}

std::string historyJson(const std::vector<HistoryEntry> &history)
{
    std::string out = "[";
    for (size_t i = 0; i < history.size(); ++i) {
        out += (i ? "," : "") + historyEntryJson(history[i]);
    }
    return out + "]";
}

std::vector<HistoryEntry> parseHistoryJson(const std::string &json)
{
    std::vector<HistoryEntry> out;
    const QJsonDocument doc = QJsonDocument::fromJson(QByteArray(json.data(), static_cast<qsizetype>(json.size())));
    for (const QJsonValue &v : doc.array()) {
        if (!v.isObject()) {
            continue;
        }
        const QJsonObject o = v.toObject();
        HistoryEntry e;
        e.tool = text(o, "tool");
        e.version = text(o, "version");
        e.command = text(o, "command");
        e.via = text(o, "via");
        e.time = text(o, "time");
        e.detail = text(o, "detail");
        for (const QJsonValue &a : o.value(QLatin1String("arguments")).toArray()) {
            e.arguments.push_back(a.toString().toStdString());
        }
        e.raw = compact(o);
        out.push_back(std::move(e));
    }
    return out;
}

std::vector<HistoryEntry> historyAfter(const std::vector<const std::vector<HistoryEntry> *> &from, const HistoryEntry &entry)
{
    std::vector<HistoryEntry> out;
    for (const std::vector<HistoryEntry> *h : from) {
        if (!h) {
            continue;
        }
        for (const HistoryEntry &e : *h) {
            if (std::find(out.begin(), out.end(), e) == out.end()) {
                out.push_back(e);
            }
        }
    }
    out.push_back(entry);
    return out;
}

std::string describeHistoryEntry(const HistoryEntry &e)
{
    std::string when = e.time;
    const QDateTime t = QDateTime::fromString(QString::fromStdString(e.time), Qt::ISODate);
    if (t.isValid()) {
        when = t.toUTC().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")).toStdString();
    }
    std::string out = when + "  " + e.tool + (e.version.empty() ? "" : " " + e.version) + " (" + e.command + ")";
    if (!e.via.empty()) {
        out += " via " + e.via;
    }
    if (!e.detail.empty()) {
        out += "  " + e.detail;
    }
    return out;
}

} // namespace rfx
