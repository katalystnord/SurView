#include "core/MarkStrain.h"

#include <QFileInfo>
#include <QObject>
#include <QStringList>
#include <QTextStream>

#include <Eigen/Dense>

#include <vtkCellArray.h>
#include <vtkDelaunay2D.h>
#include <vtkIdList.h>
#include <vtkNew.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>

#include <algorithm>
#include <cmath>
#include <optional>

namespace {

// With an angle smaller than this the third mark hardly lies beside the line of the other two.
constexpr double kLeastAngle = 15.0 * M_PI / 180;

using Eigen::Vector2d;
using Eigen::Vector3d;
using Corners = Eigen::Matrix3d;      // one column each

double leastAngle(const Corners &p)
{
    double least = M_PI;
    for (int k = 0; k < 3; k++) {
        const Vector3d a = p.col((k + 1) % 3) - p.col(k), b = p.col((k + 2) % 3) - p.col(k);
        least = std::min(least, std::atan2(a.cross(b).norm(), a.dot(b)));
    }
    return least;
}

// How the triangle `was` changed into `is`, along x laid down on it and square to that; no turning is in it.
std::optional<Eigen::Matrix2d> stretchOf(const Corners &was, const Corners &is)
{
    const Vector3d a = was.col(1) - was.col(0), b = was.col(2) - was.col(0);
    Vector3d normal = a.cross(b);
    if (!(normal.norm() > 0))
        return {};
    normal.normalize();
    if (normal.z() < 0)
        normal = -normal;           // so that y stays y, whichever way round the corners are listed
    Vector3d x = Vector3d::UnitX() - normal.x() * normal;
    if (!(x.norm() > 1e-6))
        return {};
    x.normalize();
    const Vector3d y = normal.cross(x);
    Eigen::Matrix2d from;
    from << a.dot(x), b.dot(x), a.dot(y), b.dot(y);
    Eigen::Matrix<double, 3, 2> to;
    to << is.col(1) - is.col(0), is.col(2) - is.col(0);
    const Eigen::Matrix<double, 3, 2> by = to * from.inverse();
    const Eigen::SelfAdjointEigenSolver<Eigen::Matrix2d> square(by.transpose() * by);
    if (!square.eigenvalues().allFinite() || !(square.eigenvalues()[0] > 0))
        return {};
    return square.operatorSqrt() - Eigen::Matrix2d::Identity();
}

Vector3d vectorOf(const SpacePoint &p) { return {p.x, p.y, p.z}; }

} // namespace

MarkTriangles markTriangles(const QVector<Mark> &marks, const MarkPairs *pairs)
{
    MarkTriangles found;
    vtkNew<vtkPoints> points;
    points->SetDataTypeToDouble();
    QVector<int> which;
    for (int i = 0; i < marks.size(); i++) {
        const Mark &mark = marks.at(i);
        if (mark.still || (pairs && (i >= pairs->place.size() || !pairs->place.at(i).isMeasured())))
            continue;
        const bool twice = std::any_of(which.begin(), which.end(), [&](int other) { return marks.at(other).at == mark.at; });
        if (twice)
            continue;
        points->InsertNextPoint(mark.at.x(), mark.at.y(), 0);
        which.append(i);
    }
    if (which.size() < 3)
        return found;
    const auto corner = [&](int i) {
        return pairs ? vectorOf(pairs->axes.place(pairs->place.at(i))) : Vector3d(marks.at(i).at.x(), marks.at(i).at.y(), 0);
    };
    Eigen::Matrix2Xd at(2, which.size());
    for (int k = 0; k < which.size(); k++)
        at.col(k) = Vector2d(marks.at(which.at(k)).at.x(), marks.at(which.at(k)).at.y());
    const Eigen::Matrix2Xd about = at.colwise() - Vector2d(at.rowwise().mean());
    const Eigen::Vector2d spread = Eigen::SelfAdjointEigenSolver<Eigen::Matrix2d>(about * about.transpose()).eigenvalues();
    if (!(spread[0] > 1e-9 * spread[1]))
        return found;       // all along one line
    vtkNew<vtkPolyData> all;
    all->SetPoints(points);
    vtkNew<vtkDelaunay2D> join;
    join->SetInputData(all);
    join->SetOffset(100);       // ⚑ at its own 1, flat triangles along the rim are missing without a word
    join->Update();
    vtkCellArray *cells = join->GetOutput()->GetPolys();
    vtkNew<vtkIdList> ids;
    for (cells->InitTraversal(); cells->GetNextCell(ids);) {
        if (ids->GetNumberOfIds() != 3)
            continue;
        MarkTriangle one;
        Corners p;
        for (int k = 0; k < 3; k++) {
            one[size_t(k)] = which.at(int(ids->GetId(k)));
            p.col(k) = corner(one[size_t(k)]);
        }
        if (leastAngle(p) < kLeastAngle) {
            found.tooThin++;
            continue;
        }
        std::rotate(one.begin(), std::min_element(one.begin(), one.end()), one.end());
        found.all.append(one);
    }
    std::sort(found.all.begin(), found.all.end());
    return found;
}

QVector<MarkStrain> markStrains(const QVector<Mark> &marks, const MarkTriangles &triangles, const MarkFrame &frame, const MarkPairs *pairs)
{
    QVector<MarkStrain> all;
    for (const MarkTriangle &triangle : triangles.all) {
        MarkStrain strain;
        Corners was, is, sure;
        // In one picture a camera that moved stretches it; in space a length is a length.
        bool found = frame.problem.isEmpty() && (pairs || !frame.cameraMissed);
        for (int k = 0; k < 3 && found; k++) {
            const int i = triangle[size_t(k)];
            const MarkReading &r = frame.readings.at(i);
            found = r.found;
            if (!found)
                break;
            if (pairs) {
                was.col(k) = vectorOf(pairs->axes.place(r.from));
                const SpacePoint now = pairs->axes.place(r.place);
                is.col(k) = vectorOf(now);
                // of a movement: both ends are read
                sure.col(k) = std::sqrt(2.0) * Vector3d(now.sigmaX(), now.sigmaY(), now.sigmaZ());
            } else {
                was.col(k) = Vector3d(marks.at(i).at.x(), marks.at(i).at.y(), 0);
                is.col(k) = was.col(k) + Vector3d(r.moved.x(), r.moved.y(), 0);
                sure.col(k) = std::sqrt(2.0) * Vector3d(r.noise, r.noise, 0);
            }
        }
        const auto stretch = found ? stretchOf(was, is) : std::nullopt;
        if (stretch) {
            strain.exx = (*stretch)(0, 0);
            strain.eyy = (*stretch)(1, 1);
            strain.exy = (*stretch)(0, 1);
            strain.largest = Eigen::SelfAdjointEigenSolver<Eigen::Matrix2d>(*stretch).eigenvalues()[1];
            Vector3d squares = Vector3d::Zero();
            for (int k = 0; k < 3; k++) {
                for (int a = 0; a < 3; a++) {
                    if (sure(a, k) == 0)
                        continue;
                    Corners off = is;
                    off(a, k) += sure(a, k);
                    const auto then = stretchOf(was, off);
                    if (!then)
                        continue;
                    const Eigen::Matrix2d by = *then - *stretch;
                    squares += Vector3d(by(0, 0), by(1, 1), by(0, 1)).cwiseAbs2();
                }
            }
            strain.noise = std::sqrt(squares.maxCoeff());
        }
        all.append(strain);
    }
    return all;
}

QString markStrainName(MarkStrainKind kind)
{
    switch (kind) {
    case MarkStrainKind::AlongX: return QObject::tr("Strain along x");
    case MarkStrainKind::AlongY: return QObject::tr("Strain along y");
    case MarkStrainKind::Shear: return QObject::tr("Shear strain");
    case MarkStrainKind::Largest: break;
    }
    return QObject::tr("Largest strain");
}

double markStrainValue(const MarkStrain &strain, MarkStrainKind kind)
{
    switch (kind) {
    case MarkStrainKind::AlongX: return strain.exx;
    case MarkStrainKind::AlongY: return strain.eyy;
    case MarkStrainKind::Shear: return strain.exy;
    case MarkStrainKind::Largest: break;
    }
    return strain.largest;
}

double markStrainRange(const QVector<QVector<MarkStrain>> &frames, MarkStrainKind kind)
{
    double most = 0;
    for (const QVector<MarkStrain> &frame : frames)
        for (const MarkStrain &strain : frame)
            if (strain.measured())
                most = std::max(most, std::abs(markStrainValue(strain, kind)));
    return most;
}

QString markStrainReport(const MarkTriangles &triangles, const QVector<QVector<MarkStrain>> &frames)
{
    if (triangles.all.isEmpty() || frames.isEmpty())
        return {};
    std::vector<double> noise, x, y;
    for (const MarkStrain &strain : frames.last()) {
        if (!strain.measured())
            continue;
        x.push_back(strain.exx);
        y.push_back(strain.eyy);
        if (strain.noise == strain.noise)
            noise.push_back(strain.noise);
    }
    QStringList said;
    if (x.empty())
        said << QObject::tr("There is no strain between the marks in the last photograph.");
    else {
        const auto middle = [](std::vector<double> v) {
            std::nth_element(v.begin(), v.begin() + long(v.size() / 2), v.end());
            return v[v.size() / 2];
        };
        said << QObject::tr("Strain between the marks, in %1 of %2 triangles in the last photograph: at the middle one %3 along x and "
                            "%4 along y%5.")
                    .arg(x.size()).arg(triangles.all.size()).arg(middle(x), 0, 'f', 6).arg(middle(y), 0, 'f', 6)
                    .arg(noise.empty() ? QString() : QObject::tr(", each uncertain by %1").arg(middle(noise), 0, 'g', 2));
        said << QObject::tr("A triangle across a crack or a gap reads the opening as strain.");
    }
    if (triangles.tooThin > 0)
        said << QObject::tr("%1 triangles were too thin to tell a strain by and are left out.").arg(triangles.tooThin);
    return said.join(QLatin1Char(' '));
}

QString markStrainCsv(const QVector<Mark> &marks, const MarkTriangles &triangles, const QVector<MarkFrame> &frames,
                      const QVector<QVector<MarkStrain>> &strains, const FrameTimes &times, const FrameForces &forces, const MarkPairs *pairs,
                      const QVector<QVector<MarkStrain>> *map)
{
    QString text;
    QTextStream out(&text);
    out.setRealNumberPrecision(9);
    out << "# Strain between separate marks, by SurView: the change in length per length in the triangle of three marks, without any turning.\n";
    out << (pairs ? "# x and y are the marks' own axes laid down on the triangle: " + pairs->axesNote + ".\n"
                  : QStringLiteral("# x is the reference photograph's, right, and y down.\n"));
    out << "# noise is one standard deviation, from how well the marks are placed. Empty where a corner was not found.\n";
    if (map)
        out << "# map_ is the same from the full map, read at the three marks. Empty where the map was not measured at one of them.\n";
    out << "frame,photograph,time_s,force_N,mark_1,mark_2,mark_3,exx,eyy,exy,largest,noise" << (map ? ",map_exx,map_eyy,map_exy,map_largest,map_noise" : "") << '\n';
    const auto quoted = [](QString s) { return QLatin1Char('"') + s.replace(QLatin1Char('"'), QStringLiteral("\"\"")) + QLatin1Char('"'); };
    for (int f = 0; f < frames.size(); f++) {
        for (int t = 0; t < triangles.all.size(); t++) {
            out << f + 1 << ',' << quoted(QFileInfo(frames.at(f).path).fileName()) << ',';
            if (f < times.frames.size() && times.frames.at(f).known)
                out << times.frames.at(f).seconds;
            out << ',';
            if (f < forces.frames.size() && forces.frames.at(f).known)
                out << forces.frames.at(f).newtons;
            for (int i : triangles.all.at(t))
                out << ',' << quoted(marks.at(i).name);
            const auto write = [&](const MarkStrain &strain) {
                for (double value : {strain.exx, strain.eyy, strain.exy, strain.largest, strain.noise}) {
                    out << ',';
                    if (value == value)
                        out << value;
                }
            };
            write(strains.at(f).at(t));
            if (map)
                write(map->value(f).value(t));
            out << '\n';
        }
    }
    return text;
}
