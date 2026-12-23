#include "core/ImagePairs.h"

#include <QFileInfo>
#include <QMap>
#include <QObject>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <limits>

namespace {

// Every run of digits in the name, last first, without leading zeros.
QStringList numbersOf(const QString &path)
{
    static const QRegularExpression digits(QStringLiteral("0*([0-9]+)"));
    QStringList numbers;
    auto it = digits.globalMatch(QFileInfo(path).completeBaseName());
    while (it.hasNext())
        numbers.prepend(it.next().captured(1));
    return numbers;
}

// Number -> path, or empty with the reason.
QMap<qulonglong, QString> numbered(const QStringList &paths, const QString &camera, QString &problem)
{
    QVector<QStringList> all;
    qsizetype runs = std::numeric_limits<qsizetype>::max();
    for (const QString &path : paths) {
        all << numbersOf(path);
        runs = std::min(runs, all.last().size());
        if (all.last().isEmpty()) {
            problem = QObject::tr("%1 has no number in its name, so nothing says which photograph "
                                  "of the other camera belongs with it.")
                          .arg(QFileInfo(path).fileName());
            return {};
        }
    }
    for (qsizetype run = 0; run < runs; run++) {
        QMap<qulonglong, QString> found;
        for (qsizetype i = 0; i < paths.size(); i++)
            found.insert(all.at(i).at(run).toULongLong(), paths.at(i));
        if (found.size() == paths.size())
            return found;
    }
    problem = QObject::tr("Two photographs of the %1 camera have the same number, so they cannot "
                          "be told apart.").arg(camera);
    return {};
}

} // namespace

ImagePairing pairByNumber(const QStringList &left, const QStringList &right)
{
    ImagePairing result;
    if (left.isEmpty() || right.isEmpty())
        return result;
    const auto leftOnes = numbered(left, QObject::tr("left"), result.problem);
    const auto rightOnes = result.problem.isEmpty()
                               ? numbered(right, QObject::tr("right"), result.problem)
                               : QMap<qulonglong, QString>();
    if (!result.problem.isEmpty())
        return result;
    for (auto it = leftOnes.cbegin(); it != leftOnes.cend(); ++it) {
        if (rightOnes.contains(it.key()))
            result.pairs.append({it.value(), rightOnes.value(it.key())});
        else
            result.leftAlone << it.value();
    }
    for (auto it = rightOnes.cbegin(); it != rightOnes.cend(); ++it) {
        if (!leftOnes.contains(it.key()))
            result.rightAlone << it.value();
    }
    if (result.pairs.isEmpty())
        result.problem = QObject::tr("No photograph of the left camera has the same number as one "
                                     "of the right camera.");
    return result;
}
