#pragma once

// Writes a compound file, as scanners do, with its parts scattered. For tests.

#include <QByteArray>
#include <QString>
#include <QtEndian>

#include <functional>
#include <map>
#include <vector>

namespace compound_writer {

constexpr quint32 kEnd = 0xFFFFFFFE, kFree = 0xFFFFFFFF;

template <typename T>
void put(QByteArray &to, qint64 at, T value) { qToLittleEndian(value, to.data() + at); }

QByteArray numbers(std::initializer_list<float> all)
{
    QByteArray raw(qsizetype(all.size()) * 4, 0);
    qsizetype at = 0;
    for (float v : all)
        put(raw, 4 * at++, v);
    return raw;
}
QByteArray whole(qint32 v)
{
    QByteArray raw(4, 0);
    put(raw, 0, v);
    return raw;
}

using Contents = std::map<QString, QByteArray>;

// Large streams take turns with their sectors, so that none lies in one piece.
QByteArray compound(const Contents &contents, int sector)
{
    std::vector<QByteArray> body;
    std::vector<quint32> next;
    const auto claim = [&](const QByteArray &data) {
        body.push_back(data.leftJustified(sector, '\0'));
        next.push_back(kEnd);
        return quint32(body.size() - 1);
    };
    const auto lay = [&](const QByteArray &data) {      // one after the other
        quint32 first = kEnd, last = kEnd;
        for (qsizetype at = 0; at < data.size(); at += sector) {
            const quint32 now = claim(data.mid(at, sector));
            (last == kEnd ? first : next[last]) = now;
            last = now;
        }
        return first;
    };
    std::map<QString, quint32> firsts, lasts;
    QByteArray small;
    std::vector<quint32> nextSmall;
    for (const auto &[name, data] : contents) {
        if (data.size() >= 4096)
            continue;
        firsts[name] = data.isEmpty() ? kEnd : quint32(nextSmall.size());
        for (qsizetype at = 0; at < data.size(); at += 64) {
            small += data.mid(at, 64).leftJustified(64, '\0');
            nextSmall.push_back(at + 64 < data.size() ? quint32(nextSmall.size() + 1) : kEnd);
        }
    }
    bool more = true;
    for (qsizetype at = 0; more; at += sector) {
        more = false;
        for (const auto &[name, data] : contents) {
            if (data.size() < 4096 || at >= data.size())
                continue;
            more = true;
            const quint32 now = claim(data.mid(at, sector));
            (at ? next[lasts[name]] : firsts[name]) = now;
            lasts[name] = now;
        }
    }
    const quint32 smalls = lay(small);
    QByteArray smallTable(qsizetype(nextSmall.size()) * 4, 0);
    for (size_t i = 0; i < nextSmall.size(); i++)
        put(smallTable, qint64(i) * 4, nextSmall[i]);
    while (smallTable.size() % sector)
        smallTable += QByteArray(4, char(0xFF));
    const quint32 smallTableAt = lay(smallTable);

    // the entries: folders first; each one's neighbors hang from the middle one, left and right
    std::vector<QByteArray> entries;
    const auto entry = [&](const QString &name, int kind, quint32 first, qint64 size) {
        QByteArray e(128, 0);
        for (qsizetype k = 0; k < name.size(); k++)
            put(e, 2 * k, quint16(name[k].unicode()));
        put(e, 64, quint16(2 * name.size() + 2));
        e[66] = char(kind);
        for (int at : {68, 72, 76})
            put(e, at, kFree);
        put(e, 116, first);
        put(e, 120, quint32(size));
        // the older version leaves whatever was there
        put(e, 124, sector == 512 ? 0x12345678u : quint32(size >> 32));
        entries.push_back(e);
        return quint32(entries.size() - 1);
    };
    entry(QStringLiteral("Root Entry"), 5, smalls, small.size());
    std::map<QString, std::vector<quint32>> within;
    std::map<QString, quint32> folders;
    for (const auto &[name, data] : contents) {
        const QString folder = name.section('/', 0, -2);
        if (!folder.isEmpty() && !folders.contains(folder)) {
            folders[folder] = entry(folder, 1, 0, 0);
            within[QString()].push_back(folders[folder]);
        }
        within[folder].push_back(entry(name.section('/', -1), 2, firsts[name], data.size()));
    }
    const std::function<quint32(const std::vector<quint32> &, size_t, size_t)> hang = [&](const std::vector<quint32> &all, size_t from, size_t to) {
        if (from >= to)
            return kFree;
        const size_t middle = (from + to) / 2;
        put(entries[all[middle]], 68, hang(all, from, middle));
        put(entries[all[middle]], 72, hang(all, middle + 1, to));
        return all[middle];
    };
    for (const auto &[folder, all] : within)
        put(entries[folder.isEmpty() ? 0 : folders[folder]], 76, hang(all, 0, all.size()));
    QByteArray directory;
    for (const QByteArray &e : entries)
        directory += e;
    const quint32 directoryAt = lay(directory);

    // the table of sectors has to hold itself, and what says where it lies once that is over 109 long
    const size_t per = size_t(sector) / 4;
    size_t tables = 0, places = 0;
    for (;;) {
        const size_t t = (body.size() + tables + places + per - 1) / per, p = t > 109 ? (t - 109 + per - 2) / (per - 1) : 0;
        if (t == tables && p == places)
            break;
        tables = t, places = p;
    }
    const quint32 tableAt = quint32(body.size()), placesAt = quint32(tableAt + tables);
    next.resize(body.size(), kEnd);
    next.resize(body.size() + tables, 0xFFFFFFFD);
    next.resize(next.size() + places, 0xFFFFFFFC);
    next.resize(tables * per, kFree);
    QByteArray table(qsizetype(next.size()) * 4, 0);
    for (size_t i = 0; i < next.size(); i++)
        put(table, qint64(i) * 4, next[i]);
    for (size_t p = 0; p < places; p++) {
        QByteArray where(sector, char(0xFF));
        for (size_t k = 0; k + 1 < per && 109 + p * (per - 1) + k < tables; k++)
            put(where, qint64(k) * 4, quint32(tableAt + 109 + p * (per - 1) + k));
        put(where, sector - 4, p + 1 < places ? quint32(placesAt + p + 1) : kEnd);
        table += where;
    }

    QByteArray head(sector, 0);
    head.replace(0, 8, QByteArray::fromHex("d0cf11e0a1b11ae1"));
    put(head, 24, quint16(0x3E));
    put(head, 26, quint16(sector == 512 ? 3 : 4));
    put(head, 28, quint16(0xFFFE));
    put(head, 30, quint16(sector == 512 ? 9 : 12));
    put(head, 32, quint16(6));
    put(head, 44, quint32(tables));
    put(head, 48, directoryAt);
    put(head, 56, quint32(4096));
    put(head, 60, smallTableAt);
    put(head, 68, places ? placesAt : kEnd);
    put(head, 72, quint32(places));
    for (size_t i = 0; i < 109; i++)
        put(head, 76 + qint64(i) * 4, i < tables ? quint32(tableAt + i) : kFree);
    for (const QByteArray &b : body)
        head += b;
    return head + table;
}

} // namespace compound_writer
