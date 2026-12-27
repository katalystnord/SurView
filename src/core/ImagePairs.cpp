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
QMap<qulonglong, QString> numbered(const QStringList &paths, const QString &camera, QString &problem, qsizetype &used)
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
        if (found.size() == paths.size()) {
            used = run;
            return found;
        }
    }
    problem = QObject::tr("Two photographs of the %1 camera have the same number, so they cannot "
                          "be told apart.").arg(camera);
    return {};
}

// ⚑ Two photographs paired by one number, whose other numbers say another order: a time of
// day repeated on another day, or a counter that began again. Clocks a little apart keep
// the order, and are nothing to stop for.
QString orderBroken(const QVector<QPair<QString, QString>> &pairs, qsizetype used)
{
    struct Row { QVector<qulonglong> left, right; qsizetype pair; };
    QVector<Row> rows;
    qsizetype runs = std::numeric_limits<qsizetype>::max();
    const auto values = [&runs](const QString &path) {
        QVector<qulonglong> all;
        for (const QString &number : numbersOf(path))
            all << number.toULongLong();
        runs = std::min(runs, all.size());
        return all;
    };
    for (qsizetype i = 0; i < pairs.size(); i++)
        rows.append({values(pairs.at(i).first), values(pairs.at(i).second), i});
    // Names built otherwise in one camera than in the other have no numbers to set side by side.
    for (const Row &row : rows)
        if (row.left.size() != row.right.size())
            return {};
    for (qsizetype run = 0; run < runs; run++) {
        if (run == used)
            continue;
        std::sort(rows.begin(), rows.end(), [run](const Row &a, const Row &b) { return a.left.at(run) < b.left.at(run); });
        // the farthest the right camera's number came among those with a smaller left one
        const Row *before = nullptr, *here = nullptr;
        for (const Row &row : rows) {
            if (here && row.left.at(run) != here->left.at(run) && (!before || here->right.at(run) > before->right.at(run)))
                before = here;
            if (!here || row.left.at(run) != here->left.at(run) || row.right.at(run) > here->right.at(run))
                here = &row;
            if (before && row.right.at(run) < before->right.at(run)) {
                const auto name = [](const QString &path) { return QFileInfo(path).fileName(); };
                return QObject::tr("The numbers in the names do not agree on which photographs belong together: by the last one "
                                   "%1 goes with %2, and %3 with %4, but another says they were taken in the other order. "
                                   "Number the photographs of both cameras alike.")
                    .arg(name(pairs.at(before->pair).first), name(pairs.at(before->pair).second),
                         name(pairs.at(row.pair).first), name(pairs.at(row.pair).second));
            }
        }
    }
    return {};
}

} // namespace

ImagePairing pairByNumber(const QStringList &left, const QStringList &right)
{
    ImagePairing result;
    if (left.isEmpty() || right.isEmpty())
        return result;
    qsizetype leftUsed = 0, rightUsed = 0;
    const auto leftOnes = numbered(left, QObject::tr("left"), result.problem, leftUsed);
    const auto rightOnes = result.problem.isEmpty()
                               ? numbered(right, QObject::tr("right"), result.problem, rightUsed)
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
    if (leftUsed == rightUsed)
        result.problem = result.problem.isEmpty() ? orderBroken(result.pairs, leftUsed) : result.problem;
    if (!result.problem.isEmpty())
        result.pairs.clear();
    return result;
}
