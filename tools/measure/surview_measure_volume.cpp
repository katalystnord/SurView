// Measures one scan against another, with nothing on screen, and writes a line for each
// point. For benchmarks and for looking into a run.
//
//   surview_measure_volume reference.tif target.tif out.csv [radius] [step] [strain radius] [pores | marking file [mark]]
//
// SURVIEW_MEMORY, in megabytes, is what the run works within beside the volumes themselves.
//
// SURVIEW_KEEP_CHANGED, when set, keeps material that changed in the cubes.
//
// With `pores`, only the specimen is measured: from the gray value suggested up, gaps of so
// many voxels filled. With a file in its place, only what that file marks, and with a number
// after it only that mark.

#include "core/VolumeCorrelation.h"

#include <QCoreApplication>

#include <cstdio>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QStringList given = app.arguments();
    if (given.size() < 4) {
        std::fprintf(stderr, "surview_measure_volume reference target out.csv [radius] [step] [strain radius] [pores | marking file [mark]]\n");
        return 2;
    }
    QString why;
    const Volume reference = Volume::read({given[1]}, &why);
    const Volume target = reference.isValid() ? Volume::read({given[2]}, &why) : Volume();
    if (!target.isValid()) {
        std::fprintf(stderr, "%s\n", qPrintable(why));
        return 1;
    }
    VolumeSettings settings;
    if (given.size() > 4)
        settings.subsetRadius = given[4].toInt();
    if (given.size() > 5)
        settings.step = given[5].toInt();
    if (given.size() > 6)
        settings.strainRadius = given[6].toDouble();
    settings.leaveOutChanged = qEnvironmentVariableIsEmpty("SURVIEW_KEEP_CHANGED");
    settings.memory = qEnvironmentVariableIntValue("SURVIEW_MEMORY") * qint64(1000000);
    bool number = true;
    if (given.size() > 7)
        given[7].toInt(&number);
    if (!number) {
        settings.material.rule = VolumeMaterial::Rule::File;
        settings.material.file.files = QStringList{given[7]};
        settings.material.file.name = given[7].section(QLatin1Char('/'), -1);
        settings.material.mark = given.size() > 8 ? given[8].toInt() : 0;
    } else if (given.size() > 7) {
        settings.material.rule = VolumeMaterial::Rule::GrayValues;
        settings.material.least = suggestedGrayLimit(reference);
        settings.material.most = reference.record().most;
        settings.material.pores = given[7].toInt();
    }
    const VolumeResult result = measureVolume(reference, target, settings);
    std::fprintf(stderr, "%s\n%s\n", qPrintable(result.failure), qPrintable(volumeReport(result)));
    if (!result.failure.isEmpty())
        return 1;
    std::FILE *out = std::fopen(qPrintable(given[3]), "w");
    if (!out)
        return 1;
    std::fprintf(out, "x,y,z,solved,u,v,w,zncc,noise,error,recovered,strain_fitted,exx,eyy,ezz,exy,eyz,ezx,strain_error,outside,share\n");
    for (const VolumePoint &p : result.points)
        std::fprintf(out, "%g,%g,%g,%d,%.6g,%.6g,%.6g,%.5g,%.4g,%.4g,%d,%d,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.4g,%d,%.3f\n", double(p.x),
                     double(p.y), double(p.z), p.solved, double(p.u), double(p.v), double(p.w), double(p.zncc), double(p.noise),
                     double(p.error), p.recovered, p.strainFitted, double(p.strain[0]), double(p.strain[1]), double(p.strain[2]),
                     double(p.strain[3]), double(p.strain[4]), double(p.strain[5]), double(p.strainError),
                     p.outside, double(p.share));
    return std::fclose(out) == 0 ? 0 : 1;
}
