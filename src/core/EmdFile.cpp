#include "core/EmdFile.h"

#include <vtk_hdf5.h>

#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QStringList>

#include <climits>
#include <cmath>
#include <vector>

namespace {

// Closes what it holds, whichever way the reader leaves.
class Handle
{
public:
    Handle(hid_t id, herr_t (*close)(hid_t)) : m_id(id), m_close(close) {}
    ~Handle()
    {
        if (m_id >= 0)
            m_close(m_id);
    }
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;
    operator hid_t() const { return m_id; }
    bool ok() const { return m_id >= 0; }

private:
    hid_t m_id;
    herr_t (*m_close)(hid_t);
};

// HDF5 writes its own account of every failure to the terminal unless told not to.
class Quiet
{
public:
    Quiet()
    {
        H5Eget_auto2(H5E_DEFAULT, &m_function, &m_data);
        H5Eset_auto2(H5E_DEFAULT, nullptr, nullptr);
    }
    ~Quiet() { H5Eset_auto2(H5E_DEFAULT, m_function, m_data); }

private:
    H5E_auto2_t m_function = nullptr;
    void *m_data = nullptr;
};

// Written as one string or as a list of one, of fixed length or not: tomviz's versions differ.
QString textAttribute(hid_t object, const char *name)
{
    if (H5Aexists(object, name) <= 0)
        return {};
    const Handle attribute(H5Aopen(object, name, H5P_DEFAULT), H5Aclose);
    const Handle type(H5Aget_type(attribute), H5Tclose);
    const Handle space(H5Aget_space(attribute), H5Sclose);
    if (!type.ok() || H5Tget_class(type) != H5T_STRING || H5Sget_simple_extent_npoints(space) != 1)
        return {};
    const Handle memory(H5Tcopy(H5T_C_S1), H5Tclose);
    H5Tset_cset(memory, H5Tget_cset(type));
    if (H5Tis_variable_str(type) > 0) {
        H5Tset_size(memory, H5T_VARIABLE);
        char *text = nullptr;
        if (H5Aread(attribute, memory, &text) < 0 || !text)
            return {};
        const QString value = QString::fromUtf8(text);
        H5free_memory(text);
        return value;
    }
    const size_t length = H5Tget_size(type);
    std::vector<char> text(length + 1, '\0');
    H5Tset_size(memory, length + 1);
    return H5Aread(attribute, memory, text.data()) < 0 ? QString() : QString::fromUtf8(text.data());
}

bool isGroup(hid_t parent, const QByteArray &name)
{
    const Handle object(H5Oopen(parent, name.constData(), H5P_DEFAULT), H5Oclose);
    return object.ok() && H5Iget_type(object) == H5I_GROUP;
}

bool isDataSet(hid_t parent, const QByteArray &name)
{
    const Handle object(H5Oopen(parent, name.constData(), H5P_DEFAULT), H5Oclose);
    return object.ok() && H5Iget_type(object) == H5I_DATASET;
}

// The groups that hold a quantity on axes, wherever they lie.
void findNodes(hid_t file, const QByteArray &path, int depth, QList<QByteArray> &found)
{
    const Handle group(H5Gopen2(file, path.constData(), H5P_DEFAULT), H5Gclose);
    H5G_info_t info;
    if (!group.ok() || H5Gget_info(group, &info) < 0)
        return;
    if (H5Aexists(group, "emd_group_type") > 0 && isDataSet(group, "data")) {
        found << path;
        return;
    }
    if (depth == 0)
        return;
    for (hsize_t i = 0; i < info.nlinks; i++) {
        const ssize_t length = H5Lget_name_by_idx(group, ".", H5_INDEX_NAME, H5_ITER_INC, i, nullptr, 0, H5P_DEFAULT);
        if (length <= 0)
            continue;
        QByteArray name(length + 1, '\0');
        H5Lget_name_by_idx(group, ".", H5_INDEX_NAME, H5_ITER_INC, i, name.data(), size_t(name.size()), H5P_DEFAULT);
        name.chop(1);
        if (isGroup(group, name))
            findNodes(file, (path == "/" ? path : path + '/') + name, depth - 1, found);
    }
}

// 0 where the unit is not one we know. ⚑ "[n_m]" is not nanometers: it is what tomviz
// writes for a volume whose unit it was never told.
double millimetersIn(QString unit)
{
    unit = unit.trimmed();
    if (unit == QLatin1String("[n_m]"))
        return 0;
    if (unit.startsWith(QLatin1Char('[')) && unit.endsWith(QLatin1Char(']')))
        unit = unit.mid(1, unit.size() - 2);
    unit.remove(QLatin1Char('_'));
    unit.replace(QChar(0x00B5), QLatin1Char('u'));      // the micro sign
    unit.replace(QChar(0x03BC), QLatin1Char('u'));      // the Greek letter
    const std::pair<QString, double> known[] = {
        {QStringLiteral("m"), 1e3}, {QStringLiteral("cm"), 10}, {QStringLiteral("mm"), 1},
        {QStringLiteral("um"), 1e-3}, {QStringLiteral("nm"), 1e-6}, {QStringLiteral("pm"), 1e-9},
        {QStringLiteral("A"), 1e-7}, {QString(QChar(0x00C5)), 1e-7}};
    for (const auto &[name, millimeters] : known)
        if (unit == name)
            return millimeters;
    return 0;
}

} // namespace

bool isEmdPath(const QString &path)
{
    return path.endsWith(QLatin1String(".emd"), Qt::CaseInsensitive);
}

QString readEmdVolume(const QString &path, EmdVolume *volume, const std::function<void()> &begin,
                      const std::function<void(int, const float *)> &plane)
{
    const QString name = QFileInfo(path).fileName();
    const QString unreadable = QObject::tr("%1 could not be read as a volume.").arg(name);
    const Quiet quiet;
    const Handle file(H5Fopen(QFile::encodeName(path).constData(), H5F_ACC_RDONLY, H5P_DEFAULT), H5Fclose);
    if (!file.ok())
        return QObject::tr("%1 could not be read: it is damaged, or not an .emd file.").arg(name);

    QList<QByteArray> nodes;
    findNodes(file, "/", 4, nodes);
    if (nodes.isEmpty())
        return QObject::tr("%1 holds no volume SurView knows. Save the volume from tomviz as an .emd or a TIFF file.").arg(name);
    if (nodes.size() > 1) {
        return QObject::tr("%1 holds %2 data sets, and nothing says which is meant. Save the one to measure in a "
                           "file of its own.").arg(name).arg(nodes.size());
    }
    const Handle node(H5Gopen2(file, nodes.first().constData(), H5P_DEFAULT), H5Gclose);

    // ⚑ The quantity tomviz was showing need not be the one stored first.
    QByteArray where = "data";
    const QString active = textAttribute(node, "active_scalar_name");
    if (!active.isEmpty() && isDataSet(node, "tomviz_scalars/" + active.toUtf8()))
        where = "tomviz_scalars/" + active.toUtf8();
    const Handle data(H5Dopen2(node, where.constData(), H5P_DEFAULT), H5Dclose);
    if (!data.ok())
        return unreadable;
    volume->quantity = where == "data" ? textAttribute(data, "name") : active;

    const Handle space(H5Dget_space(data), H5Sclose);
    hsize_t size[3];
    if (H5Sget_simple_extent_ndims(space) != 3)
        return QObject::tr("%1 does not hold a volume: its data does not have three directions.").arg(name);
    H5Sget_simple_extent_dims(space, size, nullptr);
    for (hsize_t n : size)
        if (n == 0 || n > hsize_t(INT_MAX))
            return unreadable;

    const Handle type(H5Dget_type(data), H5Tclose);
    const H5T_class_t kind = H5Tget_class(type);
    if (kind != H5T_INTEGER && kind != H5T_FLOAT)
        return QObject::tr("%1 does not hold one gray value for each voxel.").arg(name);
    volume->isFloat = kind == H5T_FLOAT;
    volume->isSigned = !volume->isFloat && H5Tget_sign(type) == H5T_SGN_2;
    volume->bits = int(8 * H5Tget_size(type));

    volume->millimeters = -1;
    for (int d = 0; d < 3; d++) {
        const Handle axis(H5Dopen2(node, QByteArray("dim" + QByteArray::number(d + 1)).constData(), H5P_DEFAULT), H5Dclose);
        if (!axis.ok()) {
            volume->millimeters = 0;
            volume->step = {1, 1, 1};
            break;
        }
        const QString unit = textAttribute(axis, "units");
        if (unit == QLatin1String("[deg]") || unit == QLatin1String("[rad]")) {
            return QObject::tr("%1 holds a tilt series, the pictures a volume is made from, and not a volume. "
                               "Reconstruct it in tomviz first.").arg(name);
        }
        const double millimeters = millimetersIn(unit);
        if (volume->millimeters >= 0 && millimeters != volume->millimeters)
            volume->millimeters = 0;        // axes in different units: none is believed
        else
            volume->millimeters = millimeters;
        const Handle places(H5Dget_space(axis), H5Sclose);
        const hssize_t count = H5Sget_simple_extent_npoints(places);
        std::vector<double> at(size_t(std::max<hssize_t>(count, 0)));
        if (count < 2 || H5Dread(axis, H5T_NATIVE_DOUBLE, H5S_ALL, H5S_ALL, H5P_DEFAULT, at.data()) < 0)
            continue;
        // over the whole length, since single steps are rounded to a float
        const double step = std::abs(at.back() - at.front()) / double(count - 1);
        if (std::isfinite(step) && step > 0)
            volume->step[size_t(d)] = step;
    }

    volume->x = int(size[0]);
    volume->y = int(size[1]);
    volume->z = int(size[2]);
    begin();

    const hsize_t count[3] = {1, size[1], size[2]};
    const Handle memory(H5Screate_simple(3, count, nullptr), H5Sclose);
    std::vector<float> values(size_t(size[1]) * size_t(size[2]));
    for (hsize_t x = 0; x < size[0]; x++) {
        const hsize_t start[3] = {x, 0, 0};
        if (H5Sselect_hyperslab(space, H5S_SELECT_SET, start, nullptr, count, nullptr) < 0
            || H5Dread(data, H5T_NATIVE_FLOAT, memory, space, H5P_DEFAULT, values.data()) < 0)
            return QObject::tr("%1 could not be read to its end: it is damaged.").arg(name);
        plane(int(x), values.data());
    }
    return {};
}
