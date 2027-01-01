#include "gui/FigureWindow.h"

#include "gui/Look.h"
#include "gui/NoteLabel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFileDialog>
#include <QFormLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace {

bool g_remember = false;
const QString kGroup = QStringLiteral("articlePicture");

} // namespace

void rememberFigureLook()
{
    g_remember = true;
}

FigureWindow::FigureWindow(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(tr("Picture for an Article"));
    setWindowFlag(Qt::WindowMaximizeButtonHint);
    resize(900, 560);

    auto *row = new QHBoxLayout(this);
    auto *form = new QFormLayout;
    row->addLayout(form);

    m_width = new QDoubleSpinBox;
    m_width->setRange(20, 400);
    m_width->setDecimals(1);
    m_width->setSuffix(tr(" mm"));
    m_width->setToolTip(tr("As wide as it will be printed. One column of most journals is 80 to 90 mm, both are 170 to 180."));
    form->addRow(tr("Width"), m_width);

    m_letters = new QDoubleSpinBox;
    m_letters->setRange(4, 30);
    m_letters->setDecimals(1);
    m_letters->setSingleStep(0.5);
    m_letters->setSuffix(tr(" pt"));
    m_letters->setToolTip(tr("As they will be printed, at the width above"));
    form->addRow(tr("Letters"), m_letters);

    m_resolution = new QComboBox;
    for (int dots : {150, 300, 600, 1200})
        m_resolution->addItem(tr("%1 dots per inch").arg(dots), dots);
    form->addRow(tr("Resolution"), m_resolution);

    m_bar = new QComboBox;
    m_bar->addItem(tr("At the right"), FigureLook::BarRight);
    m_bar->addItem(tr("Below"), FigureLook::BarBelow);
    m_bar->addItem(tr("None"), FigureLook::NoBar);
    form->addRow(tr("Color bar"), m_bar);

    m_part = new QComboBox;
    m_part->addItem(tr("The whole photograph"), FigureLook::WholePhotograph);
    m_part->addItem(tr("Around the map"), FigureLook::AroundTheMap);
    m_part->addItem(tr("As zoomed in the main window"), FigureLook::AsZoomed);
    form->addRow(tr("Shows"), m_part);

    m_photograph = new QCheckBox(tr("Photograph under the map"));
    form->addRow(m_photograph);
    m_cover = new QSpinBox;
    m_cover->setRange(20, 100);
    m_cover->setSingleStep(5);
    m_cover->setSuffix(tr(" %"));
    m_cover->setToolTip(tr("At 100 per cent the colors are those of the bar. Below that the photograph shows through and changes them."));
    form->addRow(tr("Map covers it"), m_cover);
    m_smooth = new QCheckBox(tr("Smooth between the points"));
    m_smooth->setToolTip(tr("Off, each point is a square of its own color. Nothing is filled in where no point was measured, either way."));
    form->addRow(m_smooth);
    m_lengthBar = new QCheckBox(tr("Length bar"));
    form->addRow(m_lengthBar);

    m_note = new NoteLabel;
    m_note->setStyleSheet(QStringLiteral("color: #55585e; font-size: 11px;"));
    form->addRow(m_note);
    m_save = new QPushButton(tr("Save…"));
    m_save->setStyleSheet(primaryButtonStyle());
    m_save->setAutoDefault(false);
    form->addRow(m_save);

    auto *column = new QVBoxLayout;
    row->addLayout(column, 1);
    m_heading = new QLabel;
    column->addWidget(m_heading);
    m_preview = new QLabel;
    m_preview->setObjectName(QStringLiteral("figurePreview"));
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setMinimumSize(320, 240);
    // Its picture is made for the room there is, and must not ask for more.
    m_preview->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    m_preview->setStyleSheet(QStringLiteral("background: #d7d8db;"));
    column->addWidget(m_preview, 1);

    FigureLook start;
    if (g_remember) {
        QSettings settings;
        settings.beginGroup(kGroup);
        start.widthMm = settings.value(QStringLiteral("widthMm"), start.widthMm).toDouble();
        start.letters = settings.value(QStringLiteral("letters"), start.letters).toDouble();
        start.dotsPerInch = settings.value(QStringLiteral("dotsPerInch"), start.dotsPerInch).toInt();
        start.bar = FigureLook::Bar(settings.value(QStringLiteral("bar"), int(start.bar)).toInt());
        start.part = FigureLook::Part(settings.value(QStringLiteral("part"), int(start.part)).toInt());
        start.photograph = settings.value(QStringLiteral("photograph"), start.photograph).toBool();
        start.smooth = settings.value(QStringLiteral("smooth"), start.smooth).toBool();
        start.lengthBar = settings.value(QStringLiteral("lengthBar"), start.lengthBar).toBool();
        start.cover = settings.value(QStringLiteral("cover"), start.cover).toDouble();
    }
    setLook(start);

    for (QDoubleSpinBox *box : {m_width, m_letters})
        connect(box, &QDoubleSpinBox::valueChanged, this, &FigureWindow::redraw);
    connect(m_cover, &QSpinBox::valueChanged, this, &FigureWindow::redraw);
    for (QComboBox *box : {m_resolution, m_bar, m_part})
        connect(box, &QComboBox::currentIndexChanged, this, &FigureWindow::redraw);
    for (QCheckBox *box : {m_photograph, m_smooth, m_lengthBar})
        connect(box, &QCheckBox::toggled, this, &FigureWindow::redraw);
    connect(m_save, &QPushButton::clicked, this, &FigureWindow::askWhere);
}

FigureLook FigureWindow::look() const
{
    FigureLook look;
    look.widthMm = m_width->value();
    look.letters = m_letters->value();
    look.dotsPerInch = m_resolution->currentData().toInt();
    look.bar = FigureLook::Bar(m_bar->currentData().toInt());
    look.part = FigureLook::Part(m_part->currentData().toInt());
    look.photograph = m_photograph->isChecked();
    look.smooth = m_smooth->isChecked();
    look.lengthBar = m_lengthBar->isChecked();
    look.cover = m_cover->value() / 100.0;
    return look;
}

void FigureWindow::setLook(const FigureLook &look)
{
    {
        const QSignalBlocker blocked[] = {QSignalBlocker(m_width), QSignalBlocker(m_letters), QSignalBlocker(m_resolution),
                                          QSignalBlocker(m_bar), QSignalBlocker(m_part), QSignalBlocker(m_cover),
                                          QSignalBlocker(m_photograph), QSignalBlocker(m_smooth), QSignalBlocker(m_lengthBar)};
        m_width->setValue(look.widthMm);
        m_letters->setValue(look.letters);
        m_resolution->setCurrentIndex(std::max(0, m_resolution->findData(look.dotsPerInch)));
        m_bar->setCurrentIndex(std::max(0, m_bar->findData(int(look.bar))));
        m_part->setCurrentIndex(std::max(0, m_part->findData(int(look.part))));
        m_photograph->setChecked(look.photograph);
        m_smooth->setChecked(look.smooth);
        m_lengthBar->setChecked(look.lengthBar);
        m_cover->setValue(int(std::lround(look.cover * 100)));
    }
    redraw();
}

void FigureWindow::show(const FigureContent &content, const QString &frame)
{
    m_content = content;
    m_heading->setText(content.isEmpty() ? tr("No map to draw. Measure first, and choose a map in the main window.")
                                         : tr("%1, %2. Frame, map, colors and scale are those of the main window.").arg(content.quantity, frame));
    redraw();
}

void FigureWindow::resizeEvent(QResizeEvent *event)
{
    QDialog::resizeEvent(event);
    redraw();
}

bool FigureWindow::event(QEvent *event)
{
    if (event->type() == QEvent::WindowActivate)
        emit returnedTo();
    return QDialog::event(event);
}

void FigureWindow::redraw()
{
    const bool any = !m_content.isEmpty();
    m_save->setEnabled(any);
    m_cover->setEnabled(m_photograph->isChecked());
    m_lengthBar->setEnabled(!any || m_content.mmPerPixel > 0.0);
    if (!any) {
        m_preview->setPixmap(QPixmap());
        m_note->setText(QString());
        return;
    }
    const FigureLook now = look();
    const QSizeF size = figureSizeMm(m_content, now);
    // As large as the room allows, and drawn for that: what is seen is the picture, not its dots.
    const double ratio = devicePixelRatioF();
    const double dots = 25.4 * ratio * std::min((m_preview->width() - 16) / size.width(), (m_preview->height() - 16) / size.height());
    QPixmap pixmap = QPixmap::fromImage(figureImage(m_content, now, std::clamp(int(dots), 20, 600)));
    pixmap.setDevicePixelRatio(ratio);
    m_preview->setPixmap(pixmap);

    const auto pixels = [&](double mm) { return int(std::lround(mm / 25.4 * now.dotsPerInch)); };
    QString note = tr("%1 x %2 mm, %3 x %4 dots as PNG. In a PDF the letters stay letters at any size.")
                       .arg(size.width(), 0, 'f', 0).arg(size.height(), 0, 'f', 0).arg(pixels(size.width())).arg(pixels(size.height()));
    if (size.height() > 240.0)
        note += QLatin1Char(' ') + tr("That is higher than a page: make it narrower, or show less of the photograph.");
    if (m_content.mmPerPixel <= 0.0)
        note += QLatin1Char(' ') + tr("A length bar needs a scale: mark a known length on the reference first.");
    m_note->setText(note);
}

bool FigureWindow::saveTo(const QString &path)
{
    const bool named = path.endsWith(QLatin1String(".pdf"), Qt::CaseInsensitive) || path.endsWith(QLatin1String(".png"), Qt::CaseInsensitive);
    const QString file = named ? path : path + QStringLiteral(".png");
    const FigureLook now = look();
    if (const QString problem = saveFigure(file, m_content, now); !problem.isEmpty()) {
        QMessageBox::warning(this, tr("Could not save the picture"), problem);
        return false;
    }
    if (g_remember) {
        QSettings settings;
        settings.beginGroup(kGroup);
        settings.setValue(QStringLiteral("widthMm"), now.widthMm);
        settings.setValue(QStringLiteral("letters"), now.letters);
        settings.setValue(QStringLiteral("dotsPerInch"), now.dotsPerInch);
        settings.setValue(QStringLiteral("bar"), int(now.bar));
        settings.setValue(QStringLiteral("part"), int(now.part));
        settings.setValue(QStringLiteral("photograph"), now.photograph);
        settings.setValue(QStringLiteral("smooth"), now.smooth);
        settings.setValue(QStringLiteral("lengthBar"), now.lengthBar);
        settings.setValue(QStringLiteral("cover"), now.cover);
    }
    emit said(tr("Saved the picture to %1").arg(file));
    return true;
}

void FigureWindow::askWhere()
{
    QString chosen;
    const QString pdf = tr("PDF document (*.pdf)");
    QString path = QFileDialog::getSaveFileName(this, tr("Save the picture"), QString(), tr("PNG image (*.png)") + QStringLiteral(";;") + pdf, &chosen);
    if (path.isEmpty())
        return;
    if (chosen == pdf && !path.contains(QLatin1Char('.')))
        path += QStringLiteral(".pdf");
    saveTo(path);
}
