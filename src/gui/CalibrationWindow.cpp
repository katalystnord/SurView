#include "gui/CalibrationWindow.h"

#include "core/CalibrationFile.h"
#include "core/ImagePairs.h"
#include "gui/DotPicture.h"
#include "gui/NoteLabel.h"
#include "gui/PanelScrollArea.h"

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QThread>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace {

enum Column { Number, Files, Dots, Tilt, Error, Check, Size, Columns };

// A number to the digits its uncertainty leaves it: 2400.12 +- 0.13.
QString sure(double value, double uncertainty, const QString &unit = {})
{
    if (!std::isfinite(uncertainty) || uncertainty <= 0.0)
        return QObject::tr("not determined");
    const int decimals = std::clamp(1 - int(std::floor(std::log10(uncertainty))), 0, 8);
    return QStringLiteral("%1 ± %2%3").arg(value, 0, 'f', decimals).arg(uncertainty, 0, 'f', decimals)
        .arg(unit.isEmpty() ? QString() : QStringLiteral(" ") + unit);
}

QString percent(double share)
{
    // A nought has no sign, and "-0.000 %" reads as a number that has one.
    const double rounded = std::round(share * 1e5) / 1e3;
    return QStringLiteral("%1 %").arg(rounded == 0.0 ? 0.0 : rounded, 0, 'f', 3);
}

QTreeWidget *table(const QStringList &headings, QWidget *parent)
{
    auto *t = new QTreeWidget(parent);
    t->setColumnCount(int(headings.size()));
    t->setHeaderLabels(headings);
    t->setRootIsDecorated(false);
    t->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    t->header()->setStretchLastSection(false);
    return t;
}

} // namespace

CalibrationWindow::CalibrationWindow(QWidget *parent) : QWidget(parent, Qt::Window)
{
    setWindowTitle(tr("Calibrate Two Cameras"));
    resize(1280, 860);

    auto *split = new QSplitter(this);
    auto *whole = new QVBoxLayout(this);
    whole->addWidget(split);

    auto *panel = new QWidget(split);
    auto *column = new QVBoxLayout(panel);

    auto *boardBox = new QGroupBox(tr("1. The board"), panel);
    auto *boardColumn = new QVBoxLayout(boardBox);
    m_boardNote = new NoteLabel(boardBox);
    boardColumn->addWidget(m_boardNote);
    m_openBoard = new QPushButton(tr("Open Board File…"), boardBox);
    connect(m_openBoard, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Open Board File"), {},
                                                          tr("Calibration boards (*.json)"));
        if (!path.isEmpty())
            openBoard(path);
    });
    boardColumn->addWidget(m_openBoard, 0, Qt::AlignLeft);
    m_lengths = new QWidget(boardBox);
    auto *lengths = new QFormLayout(m_lengths);
    lengths->setContentsMargins(0, 0, 0, 0);
    const auto length = [&](const QString &label) {
        auto *box = new QDoubleSpinBox(boardBox);
        box->setRange(1.0, 100000.0);
        box->setDecimals(3);
        box->setSuffix(tr(" mm"));
        box->setKeyboardTracking(false);
        box->setFocusPolicy(Qt::StrongFocus);
        lengths->addRow(label, box);
        connect(box, &QDoubleSpinBox::valueChanged, this, [this] { dropResult(); });
        return box;
    };
    m_lengthX = length(tr("Long check length, as measured"));
    m_lengthY = length(tr("Short check length, as measured"));
    boardColumn->addWidget(m_lengths);
    column->addWidget(boardBox);

    auto *photoBox = new QGroupBox(tr("2. Photographs of it, by both cameras at once"), panel);
    auto *photoColumn = new QVBoxLayout(photoBox);
    m_photoNote = new NoteLabel(photoBox);
    photoColumn->addWidget(m_photoNote);
    m_addPhotos = new QPushButton(tr("Add Photographs…"), photoBox);
    connect(m_addPhotos, &QPushButton::clicked, this, [this] { askForPhotos(false); });
    photoColumn->addWidget(m_addPhotos, 0, Qt::AlignLeft);
    m_list = table({tr("Use"), tr("Left and right"), tr("Dots"), tr("Tilt"), tr("Error"), tr("Check"), tr("Size off")},
                   photoBox);
    m_list->headerItem()->setToolTip(Error, tr("How far the dots are from where the cameras put them, in px. The "
                                               "cameras were fitted to them, so a small one is no proof."));
    m_list->headerItem()->setToolTip(Check, tr("The same, by cameras calibrated without this photograph."));
    m_list->headerItem()->setToolTip(Size, tr("The board as those cameras measure it, against its real size."));
    m_list->setMinimumHeight(170);
    connect(m_list, &QTreeWidget::currentItemChanged, this, [this] {
        if (!m_filling)
            showSelected();
    });
    connect(m_list, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item, int changed) {
        if (m_filling || changed != Number || isBusy())
            return;
        const int photo = m_list->indexOfTopLevelItem(item);
        const bool use = item->checkState(Number) == Qt::Checked;
        if (m_photos.at(photo).use == use)
            return;
        m_photos[photo].use = use;
        m_calibrator->setUse(photo, use);
        dropResult();
        showSelected();
    });
    photoColumn->addWidget(m_list, 1);
    column->addWidget(photoBox, 1);

    auto *resultBox = new QGroupBox(tr("3. The cameras"), panel);
    resultBox->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    auto *resultColumn = new QVBoxLayout(resultBox);
    auto *run = new QHBoxLayout;
    m_calibrate = new QPushButton(tr("Calibrate"), resultBox);
    connect(m_calibrate, &QPushButton::clicked, this, &CalibrationWindow::calibrate);
    m_check = new QPushButton(tr("Check With a New Photograph…"), resultBox);
    m_check->setToolTip(tr("Are these cameras still as they were? Photograph the board once more with both. It is "
                           "only measured and does not change the calibration."));
    connect(m_check, &QPushButton::clicked, this, [this] { askForPhotos(true); });
    m_stopButton = new QPushButton(tr("Stop"), resultBox);
    connect(m_stopButton, &QPushButton::clicked, this, [this] { m_stop = true; });
    m_progress = new QProgressBar(resultBox);
    m_progress->setRange(0, 1000);
    m_progress->hide();
    m_open = new QPushButton(tr("Open Calibration…"), resultBox);
    connect(m_open, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Open Calibration"), {},
                                                          tr("Camera calibrations (*.calibration.json)"));
        if (!path.isEmpty())
            openCalibration(path);
    });
    m_save = new QPushButton(tr("Save Calibration…"), resultBox);
    connect(m_save, &QPushButton::clicked, this, [this] {
        const QString ending = QStringLiteral(".calibration.json");
        QString path = QFileDialog::getSaveFileName(this, tr("Save Calibration"), QStringLiteral("cameras") + ending,
                                                    tr("Camera calibrations (*.calibration.json)"));
        if (!path.isEmpty())
            saveCalibration(path.endsWith(ending) ? path : path + ending);
    });
    run->addWidget(m_calibrate);
    run->addWidget(m_check);
    run->addWidget(m_stopButton);
    run->addWidget(m_progress, 1);
    run->addStretch(0);
    run->addWidget(m_open);
    run->addWidget(m_save);
    resultColumn->addLayout(run);
    m_summary = new NoteLabel(resultBox);
    resultColumn->addWidget(m_summary);
    m_numbers = table({tr("Number"), tr("Left camera"), tr("Right camera")}, resultBox);
    m_numbers->setSelectionMode(QAbstractItemView::NoSelection);
    m_numbers->setMinimumHeight(190);
    resultColumn->addWidget(m_numbers);
    column->addWidget(resultBox);
    column->addStretch(0);

    auto *scroll = new PanelScrollArea(split);
    scroll->setWidget(panel);
    split->addWidget(scroll);

    auto *pictures = new QWidget(split);
    auto *pictureColumn = new QVBoxLayout(pictures);
    m_leftPicture = new DotPicture(tr("Left"), pictures);
    m_rightPicture = new DotPicture(tr("Right"), pictures);
    pictureColumn->addWidget(m_leftPicture, 1);
    pictureColumn->addWidget(m_rightPicture, 1);
    m_coverage = new QCheckBox(tr("Show where in the picture the board has been, over all photographs"), pictures);
    m_coverage->setToolTip(tr("The lens is only known where a dot was seen through it."));
    connect(m_coverage, &QCheckBox::toggled, this, &CalibrationWindow::showSelected);
    pictureColumn->addWidget(m_coverage);
    split->addWidget(pictures);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);

    setBoard({});
}

CalibrationWindow::~CalibrationWindow()
{
    // The worker uses this window's members until it ends.
    m_stop = true;
    if (m_worker)
        m_worker->wait();
}

void CalibrationWindow::say(const QString &sentence) { emit said(sentence); }

void CalibrationWindow::work(std::function<void()> inBackground, std::function<void()> then)
{
    m_stop = false;
    m_worker = QThread::create(std::move(inBackground));
    m_worker->setParent(this);
    connect(m_worker, &QThread::finished, this, [this, then] {
        m_worker->deleteLater();
        m_worker = nullptr;
        m_progress->hide();
        then();
        updateButtons();
        emit finished();
    });
    m_progress->setValue(0);
    m_progress->show();
    updateButtons();
    m_worker->start();
}

void CalibrationWindow::setBoard(const CalibrationBoard &board)
{
    m_board = board;
    m_calibrator = board.isOpen() ? std::make_shared<StereoCalibrator>(board) : nullptr;
    m_photos.clear();
    m_newFrom = -1;
    {
        const QSignalBlocker x(m_lengthX), y(m_lengthY);
        m_lengthX->setValue(board.isOpen() ? board.checkLengthX : m_lengthX->minimum());
        m_lengthY->setValue(board.isOpen() ? board.checkLengthY : m_lengthY->minimum());
    }
    m_lengths->setVisible(board.isOpen());
    m_boardNote->setText(
        board.isOpen()
            ? tr("Board %1: %2 x %3 dots, drawn %4 mm apart. Measure both check lengths on the real board, from the "
                 "middle of one bar to the middle of the other, and enter them here: every length measured with "
                 "these cameras is as right as these two.")
                  .arg(board.id).arg(board.columns).arg(board.rows).arg(board.spacing)
            : tr("Open the file that came with your board. PatternFab makes a board and its file "
                 "together; the eight characters after Id on the board are in the file's name."));
    fillPhotos();
    dropResult();
}

void CalibrationWindow::openBoard(const QString &path)
{
    if (isBusy())
        return;
    CalibrationBoard board;
    const QString why = readCalibrationBoard(path, board);
    if (!why.isEmpty()) {
        m_boardNote->setText(why);
        say(why);
        return;
    }
    const bool hadPhotos = !m_photos.isEmpty();
    setBoard(board);
    say(hadPhotos ? tr("Opened calibration board %1. The photographs of the board before it were removed.").arg(board.id)
                  : tr("Opened calibration board %1.").arg(board.id));
}

void CalibrationWindow::askForPhotos(bool onlyCheck)
{
    const QString kinds = tr("Images (*.tif *.tiff *.png *.bmp *.jpg *.jpeg)");
    const QStringList left = QFileDialog::getOpenFileNames(this, tr("Photographs of the Left Camera"), {}, kinds);
    if (left.isEmpty())
        return;
    const QStringList right = QFileDialog::getOpenFileNames(this, tr("Photographs of the Right Camera"),
                                                            QFileInfo(left.first()).path(), kinds);
    if (!right.isEmpty())
        add(left, right, onlyCheck);
}

void CalibrationWindow::addPhotos(const QStringList &left, const QStringList &right) { add(left, right, false); }

void CalibrationWindow::checkWith(const QStringList &left, const QStringList &right) { add(left, right, true); }

void CalibrationWindow::add(const QStringList &left, const QStringList &right, bool onlyCheck)
{
    if (isBusy() || !m_calibrator)
        return;
    const ImagePairing pairing = pairByNumber(left, right);
    if (!pairing.problem.isEmpty()) {
        m_photoNote->setText(pairing.problem);
        say(pairing.problem);
        return;
    }
    QStringList alone;
    for (const QString &path : pairing.leftAlone + pairing.rightAlone)
        alone << QFileInfo(path).fileName();
    dropResult();
    auto calibrator = m_calibrator;
    work([this, calibrator, onlyCheck, pairs = pairing.pairs] {
        for (qsizetype i = 0; i < pairs.size() && !m_stop; i++) {
            calibrator->addPhoto(pairs.at(i).first, pairs.at(i).second);
            if (onlyCheck)
                calibrator->setUse(int(calibrator->photos().size()) - 1, false);
            QMetaObject::invokeMethod(this, [this, done = 1000 * int(i + 1) / int(pairs.size())] {
                m_progress->setValue(done);
            });
        }
    }, [this, alone, onlyCheck, before = m_photos.size()] {
        m_photos = m_calibrator->photos();
        m_newFrom = onlyCheck ? int(before) : -1;
        fillPhotos();
        QString note = m_photoNote->text();
        if (!alone.isEmpty()) {
            note = tr("Without a partner of the same number, and not added: %1. ").arg(alone.join(QStringLiteral(", "))) + note;
            m_photoNote->setText(note);
        }
        say(note);
        if (onlyCheck && m_stop) {
            m_summary->setText(tr("Stopped. Calibrate again to have the cameras back."));
            m_summary->show();
        } else if (onlyCheck) {
            calibrate();
        }
    });
}

void CalibrationWindow::fillPhotos()
{
    m_filling = true;
    // ⚑ Rows are rewritten, never replaced. Unticking one comes through here
    // while that row is still handling the click, and clearing the list then
    // deletes it underneath itself: a crash, some of the time.
    while (m_list->topLevelItemCount() > m_photos.size())
        delete m_list->takeTopLevelItem(m_list->topLevelItemCount() - 1);
    while (m_list->topLevelItemCount() < m_photos.size())
        new QTreeWidgetItem(m_list);
    int found = 0;
    for (int i = 0; i < m_photos.size(); i++) {
        const StereoPhoto &photo = m_photos.at(i);
        QTreeWidgetItem *item = m_list->topLevelItem(i);
        for (int c = 0; c < Columns; c++) {
            item->setText(c, {});
            item->setToolTip(c, {});
            item->setData(c, Qt::FontRole, {});
            item->setData(c, Qt::BackgroundRole, {});
            item->setData(c, Qt::ForegroundRole, {});
        }
        item->setText(Files, QStringLiteral("%1, %2").arg(QFileInfo(photo.left).fileName(),
                                                           QFileInfo(photo.right).fileName()));
        item->setToolTip(Files, photo.left + QLatin1Char('\n') + photo.right);
        if (!photo.found()) {
            item->setText(Dots, tr("no board"));
            item->setToolTip(Dots, photo.problem);
            item->setFlags(item->flags() & ~Qt::ItemIsUserCheckable);
            item->setData(Number, Qt::CheckStateRole, {});
            continue;
        }
        found++;
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(Number, photo.use ? Qt::Checked : Qt::Unchecked);
        item->setText(Dots, tr("%1 of %2").arg(photo.dots.size()).arg(m_board.columns * m_board.rows));
        if (!m_result.isValid())
            continue;
        item->setText(Tilt, tr("%1°").arg(photo.tilt, 0, 'f', 0));
        item->setText(Error, QStringLiteral("%1").arg(std::hypot(photo.leftError, photo.rightError) / std::sqrt(2.0), 0, 'f', 3));
        if (photo.checked) {
            item->setText(Check, QStringLiteral("%1").arg(photo.checkError, 0, 'f', 3));
            item->setText(Size, percent(photo.checkSize));
        }
        if (photo.standsOut) {
            QFont bold = item->font(Check);
            bold.setBold(true);
            for (int c = 0; c < Columns; c++) {
                item->setFont(c, bold);
                item->setBackground(c, QColor(0xff, 0xe0, 0xa0));
                item->setForeground(c, Qt::black);
            }
        }
    }
    if (!m_list->currentItem() && m_list->topLevelItemCount() > 0)
        m_list->setCurrentItem(m_list->topLevelItem(0));
    m_filling = false;

    if (!m_board.isOpen())
        m_photoNote->setText(tr("The board comes first."));
    else if (m_photos.isEmpty())
        m_photoNote->setText(
            tr("Ten or more, with the board tilted 20 to 40 degrees toward each of its sides in turn and moved so "
               "that it has been in every corner of both pictures. All three rings have to be in both. A left and a "
               "right photograph belong together by the number in their names."));
    else
        m_photoNote->setText(
            found == m_photos.size()
                ? tr("The board was found in all %1 pairs.").arg(found)
                : tr("The board was found in %1 of %2 pairs. Point at \"no board\" for the reason.")
                      .arg(found).arg(m_photos.size()));
    showSelected();
}

void CalibrationWindow::showSelected()
{
    if (m_coverage->isChecked()) {
        QVector<QPointF> left, right;
        QSize leftSize, rightSize;
        for (const StereoPhoto &photo : m_photos) {
            if (photo.use && photo.found()) {
                left << photo.leftDots;
                right << photo.rightDots;
            }
        }
        if (m_calibrator && !isBusy())
            m_calibrator->pictureSizes(leftSize, rightSize);
        m_leftPicture->showCoverage(leftSize, left);
        m_rightPicture->showCoverage(rightSize, right);
        return;
    }
    const int at = m_list->indexOfTopLevelItem(m_list->currentItem());
    if (at < 0 || at >= m_photos.size()) {
        m_leftPicture->clear();
        m_rightPicture->clear();
        return;
    }
    QSize leftSize, rightSize;
    if (m_calibrator && !isBusy())
        m_calibrator->pictureSizes(leftSize, rightSize);
    m_leftPicture->show(m_photos.at(at).left, leftSize, m_photos.at(at).leftDots);
    m_rightPicture->show(m_photos.at(at).right, rightSize, m_photos.at(at).rightDots);
}

void CalibrationWindow::dropResult()
{
    const bool had = m_result.isValid();
    m_result = {};
    if (had)
        fillPhotos();
    m_numbers->clear();
    m_numbers->hide();
    m_summary->setText(had ? tr("Changed since the last calibration. Calibrate again.") : QString());
    m_summary->setVisible(had);
    updateButtons();
}

void CalibrationWindow::calibrate()
{
    if (isBusy() || !m_calibrator)
        return;
    dropResult();
    m_calibrator->setLengths(m_lengthX->value(), m_lengthY->value());
    auto calibrator = m_calibrator;
    auto result = std::make_shared<StereoCalibration>();
    work([this, calibrator, result] {
        *result = calibrator->solve([this](double done) {
            QMetaObject::invokeMethod(this, [this, done] { m_progress->setValue(int(1000 * done)); });
            return !m_stop;
        });
    }, [this, result] {
        m_result = *result;
        m_photos = m_result.photos;
        fillPhotos();
        showResult();
    });
}

void CalibrationWindow::showResult()
{
    m_numbers->clear();
    m_numbers->setVisible(m_result.isValid());
    m_summary->show();
    if (!m_result.isValid()) {
        m_summary->setText(m_result.problem);
        say(m_result.problem);
        return;
    }
    const StereoCalibration &c = m_result;
    const auto row = [&](const QString &name, const QString &left, const QString &right) {
        new QTreeWidgetItem(m_numbers, {name, left, right});
    };
    const auto both = [&](const QString &name, double CameraNumbers::*n, const QString &unit) {
        row(name, sure(c.left.*n, c.leftUncertainty.*n, unit), sure(c.right.*n, c.rightUncertainty.*n, unit));
    };
    both(tr("Focal length, x"), &CameraNumbers::fx, tr("px"));
    both(tr("Focal length, y"), &CameraNumbers::fy, tr("px"));
    both(tr("Center, x"), &CameraNumbers::cx, tr("px"));
    both(tr("Center, y"), &CameraNumbers::cy, tr("px"));
    both(tr("Lens k1"), &CameraNumbers::k1, {});
    both(tr("Lens k2"), &CameraNumbers::k2, {});
    both(tr("Lens k3"), &CameraNumbers::k3, {});
    both(tr("Lens p1"), &CameraNumbers::p1, {});
    both(tr("Lens p2"), &CameraNumbers::p2, {});
    const QString axis[] = {tr("x"), tr("y"), tr("z")};
    for (int i = 0; i < 3; i++)
        row(tr("Shift, %1").arg(axis[i]), i == 0 ? tr("the origin") : QString(),
            sure(c.shift[i], c.shiftUncertainty[i], tr("mm")));
    for (int i = 0; i < 3; i++)
        row(tr("Turn, %1").arg(axis[i]), {}, sure(c.turn[i], c.turnUncertainty[i], tr("rad")));

    double worstSize = 0.0;
    bool checked = false;
    const StereoPhoto *odd = nullptr;
    for (const StereoPhoto &photo : c.photos) {
        if (photo.checked && photo.use) {
            worstSize = std::max(worstSize, std::fabs(photo.checkSize));
            checked = true;
        }
        if (photo.standsOut && photo.use)
            odd = &photo;
    }
    QStringList text;
    text << tr("<b>The cameras are %1 mm apart and look %2 degrees toward each other.</b>")
                .arg(c.distance(), 0, 'f', 2).arg(c.angle(), 0, 'f', 2);
    if (checked)
        text << tr("Checked on each photograph by cameras calibrated without it: the board comes out at most %1 from "
                   "its real size.").arg(percent(worstSize));
    else
        text << tr("With three photographs none can be spared to check the others. Add more.");
    // Photographs taken to ask whether an earlier calibration still holds.
    for (int i = m_newFrom; i >= 0 && i < c.photos.size(); i++) {
        const StereoPhoto &photo = c.photos.at(i);
        const QString name = tr("%1, %2").arg(QFileInfo(photo.left).fileName().toHtmlEscaped(),
                                              QFileInfo(photo.right).fileName().toHtmlEscaped());
        if (!photo.found())
            text << tr("%1: %2").arg(name, photo.problem.toHtmlEscaped());
        else if (photo.use)
            continue;
        else if (photo.standsOut)
            text << tr("<b>By %1, the cameras are no longer as they were.</b> Its dots are %2 px from where these "
                       "cameras put them, and the board comes out %3 from its real size. If the board was held "
                       "still, calibrate anew.")
                        .arg(name).arg(photo.checkError, 0, 'f', 3).arg(percent(photo.checkSize));
        else
            text << tr("<b>The cameras are as they were</b>, by %1: its dots are %2 px from where these cameras put "
                       "them, and the board comes out %3 from its real size.")
                        .arg(name).arg(photo.checkError, 0, 'f', 3).arg(percent(photo.checkSize));
    }
    if (odd)
        text << tr("<b>Look at %1, %2:</b> it agrees with the others far less than they do with each other, as when "
                   "the board moved between the two cameras. Untick it and calibrate again to leave it out.")
                    .arg(QFileInfo(odd->left).fileName().toHtmlEscaped(), QFileInfo(odd->right).fileName().toHtmlEscaped());
    if (!c.note.isEmpty())
        text << c.note;
    text << tr("The figures after ± are one standard deviation. Neither they nor the check can see a board that is "
               "bent, or check lengths that were measured wrong.");
    text << tr("To measure with them, save them, and open the file in the Cameras section of the Analysis panel.");
    m_summary->setText(text.join(QStringLiteral("<br>")));
    say(tr("Calibrated two cameras from %1 photographs: %2 mm apart, error %3 px.")
            .arg(c.used()).arg(c.distance(), 0, 'f', 2).arg(c.error, 0, 'f', 3));
}

void CalibrationWindow::updateButtons()
{
    const bool free = !isBusy();
    const auto ready = std::count_if(m_photos.begin(), m_photos.end(),
                                     [](const StereoPhoto &p) { return p.use && p.found(); });
    m_openBoard->setEnabled(free);
    m_open->setEnabled(free);
    m_addPhotos->setEnabled(free && m_board.isOpen());
    m_lengthX->setEnabled(free && m_board.isOpen());
    m_lengthY->setEnabled(free && m_board.isOpen());
    m_list->setEnabled(free);
    m_calibrate->setEnabled(free && ready >= 3);
    m_calibrate->setToolTip(ready >= 3 ? QString() : tr("Needs three photographs with the board in both pictures."));
    m_stopButton->setVisible(!free);
    m_check->setEnabled(free && m_result.isValid());
    m_check->setVisible(free);
    m_save->setEnabled(free && m_result.isValid());
}

void CalibrationWindow::openCalibration(const QString &path)
{
    if (isBusy())
        return;
    StereoCalibration c;
    const QString why = readCalibration(path, c);
    if (!why.isEmpty()) {
        m_summary->setText(why);
        m_summary->show();
        say(why);
        return;
    }
    setBoard(c.board);
    {
        const QSignalBlocker x(m_lengthX), y(m_lengthY);
        m_lengthX->setValue(c.lengthX);
        m_lengthY->setValue(c.lengthY);
    }
    for (const StereoPhoto &photo : c.photos)
        m_calibrator->addFound(photo, c.leftSize, c.rightSize);
    m_photos = m_calibrator->photos();
    fillPhotos();
    say(tr("Opened the calibration %1.").arg(QFileInfo(path).fileName()));
    // The checks are not in the file; calculated again, they and the numbers
    // come from the same dots.
    calibrate();
}

void CalibrationWindow::saveCalibration(const QString &path)
{
    if (isBusy() || !m_result.isValid())
        return;
    const QString why = writeCalibration(path, m_result, QStringLiteral(SURVIEW_OPENCORR_PIN));
    if (!why.isEmpty()) {
        m_summary->setText(why);
        say(why);
        return;
    }
    say(tr("Saved the calibration as %1.").arg(QFileInfo(path).fileName()));
}
