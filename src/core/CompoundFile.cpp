#include "core/CompoundFile.h"

#include <QObject>
#include <QtEndian>

#include <algorithm>

namespace {

constexpr quint32 kLast = 0xFFFFFFFA;      // from here on not a sector's number
constexpr qint64 kEntry = 128;

quint16 word(const QByteArray &of, qint64 at) { return qFromLittleEndian<quint16>(of.constData() + at); }
quint32 number(const QByteArray &of, qint64 at) { return qFromLittleEndian<quint32>(of.constData() + at); }

void append(std::vector<quint32> *to, const QByteArray &from)
{
    for (qint64 at = 0; at + 4 <= from.size(); at += 4)
        to->push_back(number(from, at));
}

} // namespace

bool CompoundFile::chain(quint32 first, qint64 most, std::vector<quint32> *which) const
{
    which->clear();
    for (quint32 at = first; at < kLast; at = m_next[at]) {
        if (at >= m_next.size() || qint64(which->size()) >= most)
            return false;
        which->push_back(at);
    }
    return true;
}

QByteArray CompoundFile::sectors(const std::vector<quint32> &which, qint64 bytes)
{
    QByteArray all;
    if (bytes > qint64(which.size()) * m_sector)
        return all;
    all.reserve(bytes);
    for (size_t i = 0; i < which.size() && all.size() < bytes;) {
        size_t run = 1;     // those that lie one after the other are read at once
        while (i + run < which.size() && which[i + run] == which[i] + run)
            run++;
        const qint64 wanted = std::min(bytes - all.size(), qint64(run) * m_sector);
        if (!m_file.seek((qint64(which[i]) + 1) * m_sector))
            return {};
        const QByteArray part = m_file.read(wanted);
        if (part.size() != wanted)
            return {};
        all += part;
        i += run;
    }
    return all;
}

QString CompoundFile::open(const QString &path)
{
    const QString broken = QObject::tr("The file is damaged or cut short.");
    m_file.setFileName(path);
    if (!m_file.open(QIODevice::ReadOnly))
        return QObject::tr("The file cannot be opened: %1").arg(m_file.errorString());
    const QByteArray head = m_file.read(512);
    if (head.size() < 512 || !head.startsWith(QByteArray::fromHex("d0cf11e0a1b11ae1")))
        return QObject::tr("This is not a compound file, as Zeiss programs write.");
    const int version = word(head, 26), shift = word(head, 30);
    if (!((version == 3 && shift == 9) || (version == 4 && shift == 12)) || word(head, 32) != 6)
        return QObject::tr("This kind of compound file is not known here.");
    m_sector = qint64(1) << shift;
    m_smallBelow = number(head, 56);
    const qint64 most = m_file.size() / m_sector;

    // where the table of sectors lies: 109 places in the head, the rest in sectors of their own
    std::vector<quint32> table;
    append(&table, head.mid(76, 436));
    quint32 more = number(head, 68);
    for (qint64 round = 0; more < kLast; round++) {
        const QByteArray part = round < most ? sectors({more}, m_sector) : QByteArray();
        if (part.isEmpty())
            return broken;
        append(&table, part.left(m_sector - 4));
        more = number(part, m_sector - 4);
    }
    std::erase_if(table, [](quint32 at) { return at >= kLast; });
    if (qint64(table.size()) > most)
        return broken;
    append(&m_next, sectors(table, qint64(table.size()) * m_sector));
    if (m_next.empty())
        return broken;

    std::vector<quint32> which;
    if (!chain(number(head, 48), most, &which) || which.empty())
        return broken;
    const QByteArray entries = sectors(which, qint64(which.size()) * m_sector);
    if (entries.isEmpty() || !chain(number(head, 60), most, &which))
        return broken;
    append(&m_nextSmall, sectors(which, qint64(which.size()) * m_sector));
    if (!chain(number(entries, 116), most, &m_holdsSmall))
        return broken;

    // Each entry knows the two beside it and, a folder, one of those within.
    const quint32 count = quint32(entries.size() / kEntry);
    std::vector<char> seen(count, 0);
    std::vector<std::pair<quint32, QString>> open{{number(entries, 76), QString()}};
    while (!open.empty()) {
        const auto [i, folder] = open.back();
        open.pop_back();
        if (i >= kLast)
            continue;
        if (i >= count || seen[i])
            return broken;
        seen[i] = 1;
        const qint64 at = i * kEntry;
        const int letters = std::clamp(word(entries, at + 64) / 2 - 1, 0, 31);
        QString name = folder;
        for (int k = 0; k < letters; k++)
            name += QChar(word(entries, at + 2 * k));
        open.emplace_back(number(entries, at + 68), folder);
        open.emplace_back(number(entries, at + 72), folder);
        const int kind = entries.at(at + 66);
        if (kind == 1)
            open.emplace_back(number(entries, at + 76), name + QLatin1Char('/'));
        else if (kind == 2)     // ⚑ the upper half of a size may be anything in the older version
            m_streams.insert(name, {number(entries, at + 116),
                                    qint64(number(entries, at + 120)) | (version == 4 ? qint64(number(entries, at + 124) & 0x7FFFFFFF) << 32 : 0)});
    }
    return {};
}

QByteArray CompoundFile::read(const QString &name)
{
    const Stream stream = m_streams.value(name);
    if (stream.size <= 0 || stream.size > m_file.size())
        return {};
    std::vector<quint32> which;
    if (stream.size >= qint64(m_smallBelow)) {
        const qint64 needed = (stream.size + m_sector - 1) / m_sector;
        return chain(stream.first, qint64(m_next.size()), &which) && qint64(which.size()) >= needed ? sectors(which, stream.size) : QByteArray();
    }
    QByteArray all;
    for (quint32 at = stream.first; all.size() < stream.size; at = m_nextSmall[at]) {
        const qint64 place = qint64(at) * m_small;
        if (at >= m_nextSmall.size() || place / m_sector >= qint64(m_holdsSmall.size()))
            return {};
        if (!m_file.seek((qint64(m_holdsSmall[size_t(place / m_sector)]) + 1) * m_sector + place % m_sector))
            return {};
        const QByteArray part = m_file.read(m_small);
        if (part.size() != m_small)
            return {};
        all += part;
    }
    return all.left(stream.size);
}
