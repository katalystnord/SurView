#include "core/ScanFile.h"

#include <vtk_zlib.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QObject>
#include <QRegularExpression>
#include <QtEndian>

#include <opencv2/core/hal/interface.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace {

// Why a file is refused. Kept inside this file.
struct Refused
{
    QString why;
};

[[noreturn]] void refuse(const QString &why) { throw Refused{why}; }

QString shortName(const QString &path) { return QFileInfo(path).fileName(); }

[[noreturn]] void refuseCut(const QString &path)
{
    refuse(QObject::tr("%1 could not be read as a volume: it does not hold the voxels it says it does.").arg(shortName(path)));
}

// The voxels as they stand in the file.
struct Stored
{
    int bytes = 0;
    bool isFloat = false, isSigned = false, bigEndian = false;

    int depth() const
    {
        if (isFloat)
            return bytes == 4 ? CV_32F : CV_64F;
        if (bytes == 1)
            return isSigned ? CV_8S : CV_8U;
        if (bytes == 2)
            return isSigned ? CV_16S : CV_16U;
        return bytes == 4 && isSigned ? CV_32S : CV_64F;        // the others have no name there
    }
    QString name() const
    {
        return (isFloat ? QObject::tr("%1-bit float") : isSigned ? QObject::tr("%1-bit signed") : QObject::tr("%1-bit")).arg(8 * bytes);
    }
};

void reverse(char *at, size_t count, int bytes)
{
    for (size_t i = 0; i < count; i++, at += bytes)
        std::reverse(at, at + bytes);
}

// A slice in the depth promised, from the bytes of the file. `raw` is changed.
const void *asPromised(std::vector<char> &raw, const Stored &stored, size_t count, std::vector<double> &room)
{
    const bool here = Q_BYTE_ORDER == Q_BIG_ENDIAN;
    if (stored.bytes > 1 && stored.bigEndian != here)
        reverse(raw.data(), count, stored.bytes);
    if (stored.isFloat || stored.bytes < 4 || (stored.bytes == 4 && stored.isSigned))
        return raw.data();
    room.resize(count);
    for (size_t i = 0; i < count; i++) {
        const char *at = raw.data() + i * size_t(stored.bytes);
        if (stored.bytes == 4) {
            quint32 v;
            std::memcpy(&v, at, 4);
            room[i] = v;
        } else if (stored.isSigned) {
            qint64 v;
            std::memcpy(&v, at, 8);
            room[i] = double(v);
        } else {
            quint64 v;
            std::memcpy(&v, at, 8);
            room[i] = double(v);
        }
    }
    return room.data();
}

QString scaleSaid(double times, double plus)
{
    if (!std::isfinite(times) || !std::isfinite(plus) || times == 0 || (times == 1 && plus == 0))
        return {};
    return plus < 0 ? QObject::tr(", as stored (the file's own scale: times %1, less %2)").arg(times, 0, 'g', 6).arg(-plus, 0, 'g', 6)
                    : QObject::tr(", as stored (the file's own scale: times %1, plus %2)").arg(times, 0, 'g', 6).arg(plus, 0, 'g', 6);
}

int checkedSize(double size, const QString &path)
{
    if (!(size >= 1) || size > 100000 || size != std::floor(size))
        refuse(QObject::tr("%1 could not be read as a volume: it states no size that a volume can have.").arg(shortName(path)));
    return int(size);
}

// A file read from its start, unpacked on the way where it is packed.
class Source
{
public:
    explicit Source(const QString &path) : m_file(path)
    {
        if (!m_file.open(QIODevice::ReadOnly))
            refuse(QObject::tr("%1 could not be read.").arg(shortName(path)));
    }
    ~Source()
    {
        if (m_packed)
            inflateEnd(&m_stream);
    }
    Source(const Source &) = delete;
    Source &operator=(const Source &) = delete;

    QFile &file() { return m_file; }
    QString path() const { return m_file.fileName(); }

    // From where the file stands now on, it is packed by gzip.
    void unpack()
    {
        m_stream = {};
        if (inflateInit2(&m_stream, 15 + 32) != Z_OK)
            throw std::bad_alloc();
        m_packed = true;
    }

    void read(char *to, qint64 count)
    {
        if (!m_packed) {
            if (m_file.read(to, count) != count)
                refuseCut(path());
            return;
        }
        while (count > 0) {
            const qint64 now = std::min<qint64>(count, 1 << 30);
            m_stream.next_out = reinterpret_cast<Bytef *>(to);
            m_stream.avail_out = uInt(now);
            while (m_stream.avail_out > 0) {
                if (m_stream.avail_in == 0) {
                    m_room = m_file.read(1 << 20);
                    if (m_room.isEmpty())
                        refuseCut(path());
                    m_stream.next_in = reinterpret_cast<Bytef *>(m_room.data());
                    m_stream.avail_in = uInt(m_room.size());
                }
                const int said = inflate(&m_stream, Z_NO_FLUSH);
                if (said == Z_STREAM_END)
                    inflateReset(&m_stream);        // some programs write several, one after another
                else if (said != Z_OK)
                    refuse(QObject::tr("%1 could not be unpacked: it is damaged.").arg(shortName(path())));
            }
            to += now;
            count -= now;
        }
    }

    void skip(qint64 count)
    {
        std::vector<char> room;
        for (; count > 0; count -= qint64(room.size())) {
            room.resize(size_t(std::min<qint64>(count, 1 << 20)));
            read(room.data(), qint64(room.size()));
        }
    }

private:
    QFile m_file;
    bool m_packed = false;
    z_stream m_stream{};
    QByteArray m_room;
};

void readSlices(Source &source, const Stored &stored, const ScanFile &scan, const std::function<void()> &begin,
                const std::function<void(int, const void *)> &slice)
{
    begin();
    const size_t count = size_t(scan.x) * size_t(scan.y);
    std::vector<char> raw(count * size_t(stored.bytes));
    std::vector<double> room;
    for (int z = 0; z < scan.z; z++) {
        source.read(raw.data(), qint64(raw.size()));
        slice(z, asPromised(raw, stored, count, room));
    }
}

// ---- NRRD

double millimetersIn(QString unit)
{
    unit = unit.trimmed().toLower();
    static const QHash<QString, double> known{
        {QStringLiteral("mm"), 1}, {QStringLiteral("millimeter"), 1}, {QStringLiteral("millimeters"), 1},
        {QStringLiteral("um"), 1e-3}, {QStringLiteral("\u00b5m"), 1e-3}, {QStringLiteral("\u03bcm"), 1e-3},
        {QStringLiteral("micron"), 1e-3}, {QStringLiteral("microns"), 1e-3}, {QStringLiteral("micrometer"), 1e-3},
        {QStringLiteral("nm"), 1e-6}, {QStringLiteral("cm"), 10}, {QStringLiteral("m"), 1000}};
    return known.value(unit, 0);
}

QStringList quoted(const QString &text)
{
    QStringList all;
    static const QRegularExpression each(QStringLiteral("\"([^\"]*)\""));
    for (auto i = each.globalMatch(text); i.hasNext();)
        all << i.next().captured(1);
    return all;
}

void readNrrd(const QString &path, ScanFile *scan, const std::function<void()> &begin,
              const std::function<void(int, const void *)> &slice)
{
    auto source = std::make_unique<Source>(path);
    QHash<QString, QString> fields;
    if (!source->file().readLine(64).startsWith("NRRD000"))
        refuse(QObject::tr("%1 is not an NRRD file, though its name says so.").arg(shortName(path)));
    while (!source->file().atEnd()) {
        const QString line = QString::fromUtf8(source->file().readLine(1 << 16)).trimmed();
        if (line.isEmpty())
            break;
        const qsizetype colon = line.indexOf(QStringLiteral(": "));
        if (!line.startsWith(QLatin1Char('#')) && colon > 0)
            fields.insert(line.left(colon).toLower().remove(QLatin1Char(' ')), line.mid(colon + 2).trimmed());
    }

    static const QHash<QString, Stored> types = [] {
        QHash<QString, Stored> all;
        const auto put = [&](const char *names, Stored stored) {
            for (const QString &name : QString::fromLatin1(names).split(QLatin1Char('|')))
                all.insert(name, stored);
        };
        put("signed char|int8|int8_t", {1, false, true});
        put("uchar|unsigned char|uint8|uint8_t", {1, false, false});
        put("short|short int|signed short|signed short int|int16|int16_t", {2, false, true});
        put("ushort|unsigned short|unsigned short int|uint16|uint16_t", {2, false, false});
        put("int|signed int|int32|int32_t", {4, false, true});
        put("uint|unsigned int|uint32|uint32_t", {4, false, false});
        put("longlong|long long|long long int|signed long long|signed long long int|int64|int64_t", {8, false, true});
        put("ulonglong|unsigned long long|unsigned long long int|uint64|uint64_t", {8, false, false});
        put("float", {4, true, true});
        put("double", {8, true, true});
        return all;
    }();
    const QString type = fields.value(QStringLiteral("type")).toLower();
    if (!types.contains(type))
        refuse(QObject::tr("%1 holds values of the kind \"%2\", which SurView does not read.").arg(shortName(path), type));
    Stored stored = types.value(type);
    const QString endian = fields.value(QStringLiteral("endian")).toLower();
    if (stored.bytes > 1 && endian != QStringLiteral("little") && endian != QStringLiteral("big"))
        refuse(QObject::tr("%1 does not say in which order the bytes of a value stand.").arg(shortName(path)));
    stored.bigEndian = endian == QStringLiteral("big");

    const QStringList sizes = fields.value(QStringLiteral("sizes")).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (sizes.size() != 3)
        refuse(QObject::tr("%1 has %2 axes. A volume has three, with one gray value for each voxel.").arg(shortName(path)).arg(sizes.size()));
    scan->x = checkedSize(sizes[0].toDouble(), path);
    scan->y = checkedSize(sizes[1].toDouble(), path);
    scan->z = checkedSize(sizes[2].toDouble(), path);
    scan->depth = stored.depth();
    scan->valueType = stored.name();

    // The length of an axis is that of its direction, or its spacing. ⚑ A unit not named is not
    // known, though many a medical program means millimeters.
    std::array<double, 3> step{0, 0, 0};
    QStringList units = quoted(fields.value(QStringLiteral("spaceunits")));
    static const QRegularExpression vector(QStringLiteral("\\(([^)]*)\\)"));
    int axis = 0;
    for (auto i = vector.globalMatch(fields.value(QStringLiteral("spacedirections"))); i.hasNext() && axis < 3; axis++) {
        double square = 0;
        for (const QString &part : i.next().captured(1).split(QLatin1Char(',')))
            square += part.toDouble() * part.toDouble();
        step[size_t(axis)] = std::sqrt(square);
    }
    if (axis == 0) {
        const QStringList spacings = fields.value(QStringLiteral("spacings")).split(QLatin1Char(' '), Qt::SkipEmptyParts);
        for (int d = 0; d < 3 && spacings.size() == 3; d++)
            step[size_t(d)] = std::abs(spacings[d].toDouble());
        units = quoted(fields.value(QStringLiteral("units")));
    }
    if (std::all_of(step.begin(), step.end(), [](double s) { return s > 0 && std::isfinite(s); })) {
        scan->step = step;
        if (units.size() == 3 && units[0] == units[1] && units[1] == units[2])
            scan->millimeters = millimetersIn(units[0]);
    }

    QString beside = fields.value(QStringLiteral("datafile"));
    if (beside.isEmpty())
        beside = fields.value(QStringLiteral("detachedheader"));
    if (!beside.isEmpty()) {
        const QString at = QDir(QFileInfo(path).path()).filePath(beside);
        if (beside == QStringLiteral("LIST") || beside.startsWith(QStringLiteral("LIST ")) || beside.contains(QLatin1Char('%')))
            refuse(QObject::tr("The voxels of %1 are spread over several files, which SurView does not read.").arg(shortName(path)));
        if (!QFileInfo(at).isFile())
            refuse(QObject::tr("The voxels of %1 are in a file of their own, %2, and it is not there.").arg(shortName(path), beside));
        source = std::make_unique<Source>(at);
    }
    for (int lines = fields.value(QStringLiteral("lineskip")).toInt(); lines > 0; lines--)
        source->file().readLine();
    const QString encoding = fields.value(QStringLiteral("encoding")).toLower();
    const qint64 skip = fields.value(QStringLiteral("byteskip")).toLongLong();
    if (encoding == QStringLiteral("gzip") || encoding == QStringLiteral("gz"))
        source->unpack();
    else if (encoding != QStringLiteral("raw"))
        refuse(QObject::tr("The voxels of %1 are written as \"%2\". SurView reads raw and gzip.").arg(shortName(path), encoding));
    if (skip < 0) {     // the voxels are the last of the file
        const qint64 all = qint64(scan->x) * scan->y * scan->z * stored.bytes;
        if (encoding != QStringLiteral("raw") || !source->file().seek(source->file().size() - all))
            refuseCut(source->path());
    } else {
        source->skip(skip);
    }
    readSlices(*source, stored, *scan, begin, slice);
}

// ---- NIfTI, version 1 and 2

template <typename T>
T field(const QByteArray &header, int at, bool big)
{
    T value;
    char bytes[sizeof(T)];
    std::memcpy(bytes, header.constData() + at, sizeof(T));
    if (big != (Q_BYTE_ORDER == Q_BIG_ENDIAN))
        std::reverse(bytes, bytes + sizeof(T));
    std::memcpy(&value, bytes, sizeof(T));
    return value;
}

void readNifti(const QString &path, ScanFile *scan, const std::function<void()> &begin,
               const std::function<void(int, const void *)> &slice)
{
    Source source(path);
    if (source.file().peek(2) == QByteArray("\x1f\x8b"))
        source.unpack();
    QByteArray header(348, 0);
    source.read(header.data(), 348);
    const auto lengthIs = [&](int length, bool big) { return field<qint32>(header, 0, big) == length; };
    const bool second = lengthIs(540, false) || lengthIs(540, true);
    const bool big = lengthIs(348, true) || lengthIs(540, true);
    if (!second && !lengthIs(348, big))
        refuse(QObject::tr("%1 is not a NIfTI file, though its name says so.").arg(shortName(path)));
    if (second) {
        header.resize(540);
        source.read(header.data() + 348, 540 - 348);
    }
    // ⚑ "ni1" says that the voxels are in a file of their own beside this one
    if (!header.mid(second ? 4 : 344, 3).startsWith(second ? "n+2" : "n+1"))
        refuse(QObject::tr("%1 is of a kind that keeps its voxels in another file (.hdr and .img). SurView reads .nii and .nii.gz.")
                   .arg(shortName(path)));

    const auto size = [&](int i) { return second ? double(field<qint64>(header, 16 + 8 * i, big)) : double(field<qint16>(header, 40 + 2 * i, big)); };
    const auto side = [&](int i) { return second ? field<double>(header, 104 + 8 * i, big) : double(field<float>(header, 76 + 4 * i, big)); };
    const int axes = int(size(0));
    if (axes < 1 || axes > 7)
        refuse(QObject::tr("%1 is not a NIfTI file, though its name says so.").arg(shortName(path)));
    double volumes = 1;
    for (int i = 4; i <= axes; i++)
        volumes *= std::max(1.0, size(i));
    if (volumes > 1)
        refuse(QObject::tr("%1 holds %2 volumes. Save each in a file of its own.").arg(shortName(path)).arg(volumes, 0, 'f', 0));
    scan->x = checkedSize(size(1), path);
    scan->y = axes >= 2 ? checkedSize(size(2), path) : 1;
    scan->z = axes >= 3 ? checkedSize(size(3), path) : 1;

    static const QHash<int, Stored> types{
        {2, {1, false, false}}, {4, {2, false, true}}, {8, {4, false, true}}, {16, {4, true, true}}, {64, {8, true, true}},
        {256, {1, false, true}}, {512, {2, false, false}}, {768, {4, false, false}}, {1024, {8, false, true}}, {1280, {8, false, false}}};
    const int type = field<qint16>(header, second ? 12 : 70, big);
    if (!types.contains(type))
        refuse(QObject::tr("%1 holds values of the kind %2, which is not one gray value for each voxel.").arg(shortName(path)).arg(type));
    Stored stored = types.value(type);
    stored.bigEndian = big;
    scan->depth = stored.depth();
    scan->valueType = stored.name()
                      + (second ? scaleSaid(field<double>(header, 176, big), field<double>(header, 184, big))
                                : scaleSaid(field<float>(header, 112, big), field<float>(header, 116, big)));

    std::array<double, 3> step;
    for (int d = 0; d < 3; d++)
        step[size_t(d)] = d < axes ? std::abs(side(d + 1)) : 1;
    if (std::all_of(step.begin(), step.end(), [](double s) { return s > 0 && std::isfinite(s); })) {
        scan->step = step;
        const int unit = (second ? field<qint32>(header, 500, big) : int(uchar(header[123]))) & 7;
        scan->millimeters = unit == 1 ? 1000 : unit == 2 ? 1 : unit == 3 ? 1e-3 : 0;
    }
    const double offset = second ? double(field<qint64>(header, 168, big)) : double(field<float>(header, 108, big));
    const int read = second ? 540 : 348;
    if (!(offset >= read) || offset > 1e9)
        refuse(QObject::tr("%1 could not be read as a volume: it does not say where its voxels begin.").arg(shortName(path)));
    source.skip(qint64(offset) - read);
    readSlices(source, stored, *scan, begin, slice);
}

// ---- DICOM

struct Dicom
{
    QString path, syntax, series;
    int rows = 0, columns = 0, frames = 1, samples = 1, number = 0;
    int bits = 0, used = 0, high = 0, isSigned = 0;
    double slope = 1, intercept = 0;
    std::vector<double> spacing, place, facing, apart;
    qint64 pixels = -1, length = 0;
    double along = 0;       // the slice's place on the line through all of them
};

// What is asked of the file, up to its pixels. Things nested in others are stepped over.
Dicom readDicom(const QString &path)
{
    Dicom d;
    d.path = path;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        refuse(QObject::tr("%1 could not be read.").arg(shortName(path)));
    file.seek(132);
    bool is_explicit = true, inHeader = true;
    const auto number = [&](int bytes) -> quint32 {
        const QByteArray b = file.read(bytes);
        if (b.size() != bytes)
            refuse(QObject::tr("%1 is cut short, or is not DICOM.").arg(shortName(path)));
        return bytes == 2 ? qFromLittleEndian<quint16>(b.constData()) : qFromLittleEndian<quint32>(b.constData());
    };
    constexpr quint32 kOpen = 0xffffffff;
    struct Element { quint32 tag, length; };
    const auto next = [&]() -> Element {
        const quint32 group = number(2);
        if (inHeader && group != 2) {
            inHeader = false;
            is_explicit = d.syntax != QStringLiteral("1.2.840.10008.1.2");
        }
        const quint32 tag = group << 16 | number(2);
        if (group == 0xfffe || !is_explicit)
            return {tag, number(4)};
        const QByteArray kind = file.read(2);
        static const QList<QByteArray> longer{"OB", "OD", "OF", "OL", "OV", "OW", "SQ", "SV", "UC", "UN", "UR", "UT", "UV"};
        if (!longer.contains(kind))
            return {tag, number(2)};
        number(2);
        return {tag, number(4)};
    };
    // to the end of a sequence, or an item, that does not say how long it is
    const std::function<void(quint32, int)> stepOver = [&](quint32 until, int deep) {
        if (deep > 32)
            refuse(QObject::tr("%1 could not be read: it is damaged.").arg(shortName(path)));
        for (;;) {
            const Element e = next();
            if (e.tag == until)
                return;
            if (e.length == kOpen)
                stepOver(e.tag == 0xfffee000 ? 0xfffee00d : 0xfffee0dd, deep + 1);
            else if (!file.seek(file.pos() + e.length))
                refuse(QObject::tr("%1 could not be read: it is damaged.").arg(shortName(path)));
        }
    };
    const auto refuseSyntax = [&] {
        static const QHash<QString, QString> names{
            {QStringLiteral("1.2.840.10008.1.2.5"), QStringLiteral("RLE")},
            {QStringLiteral("1.2.840.10008.1.2.2"), QStringLiteral("big endian")},
            {QStringLiteral("1.2.840.10008.1.2.1.99"), QStringLiteral("deflate")}};
        const QString name = names.value(d.syntax, d.syntax.startsWith(QStringLiteral("1.2.840.10008.1.2.4"))
                                                       ? QStringLiteral("JPEG") : d.syntax);
        refuse(QObject::tr("%1 keeps its pixels packed (%2), which SurView does not unpack. Save the scan again as "
                           "uncompressed DICOM, or as TIFF.").arg(shortName(path), name));
    };
    while (!file.atEnd()) {
        const Element e = next();
        if (!inHeader && d.syntax != QStringLiteral("1.2.840.10008.1.2") && d.syntax != QStringLiteral("1.2.840.10008.1.2.1"))
            refuseSyntax();
        if (e.tag == 0x7fe00010) {
            d.pixels = file.pos();
            d.length = e.length;
            break;
        }
        if (e.length == kOpen) {
            stepOver(0xfffee0dd, 0);
            continue;
        }
        const qint64 after = file.pos() + e.length;
        if (e.length <= 1024) {
            const QByteArray value = file.read(e.length);
            const auto whole = [&] { return value.size() >= 2 ? int(qFromLittleEndian<quint16>(value.constData())) : 0; };
            const auto text = [&] { return QString::fromLatin1(value).remove(QChar(0)).trimmed(); };
            const auto many = [&] {
                std::vector<double> all;
                for (const QString &part : text().split(QLatin1Char('\\'), Qt::SkipEmptyParts))
                    all.push_back(part.toDouble());
                return all;
            };
            const auto one = [&](double otherwise) { const auto all = many(); return all.empty() ? otherwise : all.front(); };
            switch (e.tag) {
            case 0x00020010: d.syntax = text(); break;
            case 0x0020000e: d.series = text(); break;
            case 0x00200013: d.number = int(one(0)); break;
            case 0x00200032: d.place = many(); break;
            case 0x00200037: d.facing = many(); break;
            case 0x00180088: d.apart = many(); break;
            case 0x00280002: d.samples = whole(); break;
            case 0x00280008: d.frames = std::max(1, int(one(1))); break;
            case 0x00280010: d.rows = whole(); break;
            case 0x00280011: d.columns = whole(); break;
            case 0x00280030: d.spacing = many(); break;
            case 0x00280100: d.bits = whole(); break;
            case 0x00280101: d.used = whole(); break;
            case 0x00280102: d.high = whole(); break;
            case 0x00280103: d.isSigned = whole(); break;
            case 0x00281052: d.intercept = one(0); break;
            case 0x00281053: d.slope = one(1); break;
            }
        }
        if (!file.seek(after))
            break;
    }
    return d;
}

double dot(const double *a, const double *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

void readDicomSlices(const QStringList &files, ScanFile *scan, const std::function<void()> &begin,
                     const std::function<void(int, const void *)> &slice)
{
    std::vector<Dicom> all;
    for (const QString &path : files) {
        if (!isDicom(path))
            refuse(QObject::tr("%1 is not DICOM and %2 is. Choose files of one kind at a time.").arg(shortName(path), shortName(files.first())));
        Dicom d = readDicom(path);
        if (d.pixels < 0 || d.rows < 1 || d.columns < 1)
            refuse(QObject::tr("%1 holds no picture.").arg(shortName(path)));
        if (d.samples != 1)
            refuse(QObject::tr("%1 is in color. A slice holds one gray value for each voxel.").arg(shortName(path)));
        if ((d.bits != 8 && d.bits != 16 && d.bits != 32) || d.used < 1 || d.used > d.bits || d.high != d.used - 1)
            refuse(QObject::tr("%1 keeps its values in a way SurView does not read: %2 bits of %3, up to bit %4.")
                       .arg(shortName(path)).arg(d.used).arg(d.bits).arg(d.high));
        if (d.length < qint64(d.rows) * d.columns * d.frames * (d.bits / 8))
            refuseCut(path);
        all.push_back(std::move(d));
    }
    const Dicom first = all.front();
    for (const Dicom &d : all) {
        if (d.series != first.series)
            refuse(QObject::tr("%1 and %2 are of two series, so they are not slices of one volume.").arg(shortName(first.path), shortName(d.path)));
        if (d.rows != first.rows || d.columns != first.columns || d.bits != first.bits || d.used != first.used || d.isSigned != first.isSigned)
            refuse(QObject::tr("%1 is not of the same size and kind as %2, so they are not slices of one volume.")
                       .arg(shortName(d.path), shortName(first.path)));
        if (all.size() > 1 && d.frames > 1)
            refuse(QObject::tr("%1 holds a whole volume, so choose such files one at a time.").arg(shortName(d.path)));
    }

    double apart = all.size() == 1 && !first.apart.empty() ? std::abs(first.apart.front()) : 0;
    const bool placed = all.size() > 1 && std::all_of(all.begin(), all.end(), [](const Dicom &d) { return d.place.size() == 3 && d.facing.size() == 6; });
    if (placed) {
        // ⚑ Where a slice lies says its place, never its name nor its number: those are given in
        // the order of scanning or of sending.
        const double *a = first.facing.data(), *b = a + 3;
        const double out[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        for (Dicom &d : all) {
            for (int i = 0; i < 6; i++)
                if (std::abs(d.facing[size_t(i)] - first.facing[size_t(i)]) > 1e-3)
                    refuse(QObject::tr("%1 and %2 do not lie in the same direction, so they are not slices of one volume.")
                               .arg(shortName(first.path), shortName(d.path)));
            d.along = dot(d.place.data(), out);
        }
        std::stable_sort(all.begin(), all.end(), [](const Dicom &a, const Dicom &b) { return a.along < b.along; });
        std::vector<double> gaps;
        for (size_t i = 1; i < all.size(); i++)
            gaps.push_back(all[i].along - all[i - 1].along);
        std::vector<double> sorted = gaps;
        std::nth_element(sorted.begin(), sorted.begin() + qint64(sorted.size() / 2), sorted.end());
        apart = sorted[sorted.size() / 2];
        for (size_t i = 0; i < gaps.size(); i++) {
            if (gaps[i] <= 1e-6 * std::max(1.0, std::abs(apart)))
                refuse(QObject::tr("%1 and %2 are at the same place, so they are not slices of one volume.")
                           .arg(shortName(all[i].path), shortName(all[i + 1].path)));
            if (std::abs(gaps[i] - apart) > 0.1 * apart)
                refuse(QObject::tr("%1 and %2 lie %3 mm apart and most slices %4 mm: a slice is missing between them, or the "
                                   "slices are not evenly spaced.")
                           .arg(shortName(all[i].path), shortName(all[i + 1].path)).arg(gaps[i], 0, 'g', 4).arg(apart, 0, 'g', 4));
        }
    } else if (all.size() > 1) {
        std::stable_sort(all.begin(), all.end(), [](const Dicom &a, const Dicom &b) { return a.number < b.number; });
        for (size_t i = 1; i < all.size(); i++)
            if (all[i].number == all[i - 1].number)
                refuse(QObject::tr("%1 and %2 say neither where they lie nor which comes first.")
                           .arg(shortName(all[i - 1].path), shortName(all[i].path)));
    }

    scan->x = first.columns;
    scan->y = first.rows;
    scan->z = all.size() == 1 ? first.frames : int(all.size());
    // ⚑ The distance between rows comes first, which is the step along y.
    if (first.spacing.size() == 2 && first.spacing[0] > 0 && first.spacing[1] > 0 && apart > 0) {
        scan->step = {first.spacing[1], first.spacing[0], apart};
        scan->millimeters = 1;
    }
    const bool ownScale = std::any_of(all.begin(), all.end(), [&](const Dicom &d) { return d.slope != first.slope || d.intercept != first.intercept; });
    Stored stored{first.bits / 8, false, first.isSigned != 0, false};
    scan->depth = ownScale ? CV_64F : stored.depth();
    scan->valueType = (first.isSigned ? QObject::tr("%1-bit signed") : QObject::tr("%1-bit")).arg(first.used)
                      + (ownScale ? QObject::tr(", each slice put on the file's own scale") : scaleSaid(first.slope, first.intercept));

    begin();
    const size_t count = size_t(scan->x) * size_t(scan->y);
    std::vector<char> raw(count * size_t(stored.bytes));
    std::vector<double> room;
    const int unused = first.bits - first.used;
    for (int z = 0; z < scan->z; z++) {
        const Dicom &d = all.size() == 1 ? first : all[size_t(z)];
        Source source(d.path);
        source.file().seek(d.pixels + (all.size() == 1 ? qint64(z) * qint64(raw.size()) : 0));
        source.read(raw.data(), qint64(raw.size()));
        // ⚑ Older files keep other things in the bits above those in use, and a negative value
        // does not reach into them.
        if (unused > 0) {
            for (size_t i = 0; i < count; i++) {
                quint32 v = 0;
                std::memcpy(&v, raw.data() + i * size_t(stored.bytes), size_t(stored.bytes));
                v = qFromLittleEndian(v) << (32 - first.used);
                v = first.isSigned ? quint32(qint32(v) >> (32 - first.used)) : v >> (32 - first.used);
                v = qToLittleEndian(v);
                std::memcpy(raw.data() + i * size_t(stored.bytes), &v, size_t(stored.bytes));
            }
        }
        const void *values = asPromised(raw, stored, count, room);
        if (ownScale) {
            std::vector<double> scaled(count);
            for (size_t i = 0; i < count; i++) {
                const double v = stored.depth() == CV_8U    ? static_cast<const quint8 *>(values)[i]
                                 : stored.depth() == CV_8S  ? static_cast<const qint8 *>(values)[i]
                                 : stored.depth() == CV_16U ? static_cast<const quint16 *>(values)[i]
                                 : stored.depth() == CV_16S ? static_cast<const qint16 *>(values)[i]
                                 : stored.depth() == CV_32S ? static_cast<const qint32 *>(values)[i]
                                                            : static_cast<const double *>(values)[i];
                scaled[i] = v * d.slope + d.intercept;
            }
            slice(z, scaled.data());
        } else {
            slice(z, values);
        }
    }
}

bool endsWith(const QString &path, std::initializer_list<const char *> endings)
{
    return std::any_of(endings.begin(), endings.end(), [&](const char *e) { return path.endsWith(QLatin1String(e), Qt::CaseInsensitive); });
}

} // namespace

bool isDicom(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) && file.seek(128) && file.read(4) == "DICM";
}

bool isScanFile(const QString &path)
{
    return endsWith(path, {".nrrd", ".nhdr", ".nii", ".nii.gz"}) || isDicom(path);
}

QString dicomSeries(const QString &path)
{
    try {
        const Dicom d = readDicom(path);
        return d.frames > 1 ? path : d.series;
    } catch (const Refused &) {
        return {};      // reading it says what is wrong with it
    }
}

QString readScanFile(const QStringList &files, ScanFile *scan, const std::function<void()> &begin,
                     const std::function<void(int z, const void *values)> &slice)
{
    *scan = {};
    try {
        const bool nrrd = endsWith(files.first(), {".nrrd", ".nhdr"}), nifti = endsWith(files.first(), {".nii", ".nii.gz"});
        if (files.size() > 1 && std::any_of(files.begin(), files.end(), [](const QString &f) { return isScanFile(f) && !isDicom(f); }))
            refuse(QObject::tr("An NRRD or NIfTI file holds a whole volume, so choose them one at a time."));
        if (nrrd)
            readNrrd(files.first(), scan, begin, slice);
        else if (nifti)
            readNifti(files.first(), scan, begin, slice);
        else
            readDicomSlices(files, scan, begin, slice);
    } catch (const Refused &refused) {
        return refused.why;
    }
    return {};
}
