#pragma once

#include <QFile>
#include <QHash>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <vector>

// A compound file: folders and files within one file, as Microsoft's programs once saved everything and
// some scanners still do. Read as its published description has it ([MS-CFB]); never written.
//
// ⚑ Nothing in it is trusted: every sector number is held against the file's size and every chain against
// going round in a circle.
class CompoundFile
{
public:
    // Why it cannot be read, or empty.
    QString open(const QString &path);

    bool has(const QString &name) const { return m_streams.contains(name); }
    qint64 size(const QString &name) const { return m_streams.value(name).size; }
    QStringList names() const { return m_streams.keys(); }
    // "Folder/Name". Empty where there is none, or it is cut short.
    QByteArray read(const QString &name);

private:
    struct Stream { quint32 first = 0; qint64 size = 0; };
    bool chain(quint32 first, qint64 most, std::vector<quint32> *sectors) const;
    QByteArray sectors(const std::vector<quint32> &which, qint64 bytes);

    QFile m_file;
    qint64 m_sector = 0, m_small = 64;
    std::vector<quint32> m_next, m_nextSmall;       // the sector after each
    std::vector<quint32> m_holdsSmall;              // the sectors small streams are kept in
    quint32 m_smallBelow = 4096;
    QHash<QString, Stream> m_streams;
};
