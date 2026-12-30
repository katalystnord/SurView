#include "gui/FlipWindow.h"
#include "gui/Look.h"

#include "core/PhotoLook.h"
#include "gui/NoteLabel.h"

#include <QCheckBox>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

FlipPicture::FlipPicture(QWidget *parent) : QWidget(parent)
{
    setMinimumSize(320, 240);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void FlipPicture::setPicture(const QImage &picture)
{
    const bool other = picture.size() != m_picture.size();
    m_picture = picture;
    if (other)
        fit();
    update();
}

void FlipPicture::fit()
{
    m_zoom = 1.0;
    m_center = QPointF(m_picture.width() / 2.0, m_picture.height() / 2.0);
    update();
}

double FlipPicture::scale() const
{
    if (m_picture.isNull())
        return 1.0;
    return m_zoom * std::min(double(width()) / m_picture.width(), double(height()) / m_picture.height());
}

QPointF FlipPicture::origin() const
{
    return QPointF(width() / 2.0, height() / 2.0) - m_center * scale();
}

QRectF FlipPicture::view() const
{
    return QRectF(-origin() / scale(), QSizeF(size()) / scale());
}

void FlipPicture::paintEvent(QPaintEvent *)
{
    QPainter paint(this);
    // Not black, so that where the target did not reach is not taken for shadow.
    paint.fillRect(rect(), graphite);
    if (m_picture.isNull())
        return;
    paint.setRenderHint(QPainter::SmoothPixmapTransform, scale() < 3.0);
    paint.translate(origin());
    paint.scale(scale(), scale());
    paint.drawImage(QPointF(0, 0), m_picture);
}

void FlipPicture::wheelEvent(QWheelEvent *event)
{
    const QPointF at = event->position();
    const QPointF under = (at - origin()) / scale();
    m_zoom = std::clamp(m_zoom * std::pow(1.0015, event->angleDelta().y()), 1.0, 60.0);
    m_center = under - (at - QPointF(width() / 2.0, height() / 2.0)) / scale();
    if (m_zoom == 1.0)
        fit();
    update();
    event->accept();
}

void FlipPicture::mousePressEvent(QMouseEvent *event)
{
    m_dragFrom = event->position();
}

void FlipPicture::mouseMoveEvent(QMouseEvent *event)
{
    if (!(event->buttons() & Qt::LeftButton))
        return;
    m_center -= (event->position() - m_dragFrom) / scale();
    m_dragFrom = event->position();
    update();
}

void FlipPicture::mouseDoubleClickEvent(QMouseEvent *)
{
    fit();
}

FlipWindow::FlipWindow(QWidget *parent) : QWidget(parent, Qt::Window)
{
    setWindowTitle(tr("Flip Between Photographs"));
    resize(900, 720);
    auto *column = new QVBoxLayout(this);
    m_heading = new QLabel;
    m_heading->setTextFormat(Qt::RichText);
    column->addWidget(m_heading);
    m_note = new NoteLabel;
    column->addWidget(m_note);

    auto *row = new QHBoxLayout;
    m_flip = new QPushButton(tr("Flip (space)"));
    m_flip->setShortcut(Qt::Key_Space);
    connect(m_flip, &QPushButton::clicked, this, &FlipWindow::flip);
    row->addWidget(m_flip);
    m_keep = new QCheckBox(tr("Keep flipping"));
    row->addWidget(m_keep);
    auto *fit = new QPushButton(tr("Fit"));
    row->addWidget(fit);
    row->addWidget(new QLabel(tr("The wheel zooms, dragging moves.")));
    row->addStretch(1);
    column->addLayout(row);

    m_view = new FlipPicture;
    column->addWidget(m_view, 1);
    connect(fit, &QPushButton::clicked, m_view, &FlipPicture::fit);

    // Slow enough to look at each, and far below any rate that flickers.
    m_timer = new QTimer(this);
    m_timer->setInterval(800);
    connect(m_timer, &QTimer::timeout, this, [this] {
        if (isVisible())
            flip();
    });
    connect(m_keep, &QCheckBox::toggled, this, [this](bool on) { on ? m_timer->start() : m_timer->stop(); });
    clear();
}

void FlipWindow::showPair(const QString &reference, const QString &target, const QString &name,
                          const SessionAlignmentRecord &alignment)
{
    // Asked again at every small change of the main window, and large photographs
    // take a moment: read once for as long as the pair and the move are the same.
    double had[9], has[9];
    cameraMove(m_alignment, had);
    cameraMove(alignment, has);
    if (reference == m_referencePath && target == m_targetPath && name == m_name
        && alignment.fittedOn == m_alignment.fittedOn && std::equal(had, had + 9, has))
        return;
    if (reference != m_referencePath || m_reference.isNull())
        m_reference = photoToLookAt(reference);
    m_referencePath = reference;
    m_targetPath = target;
    m_name = name;
    m_alignment = alignment;
    m_target = laidOverReference(photoToLookAt(target), alignment, m_reference.size());
    redraw();
}

void FlipWindow::clear()
{
    m_reference = QImage();
    m_target = QImage();
    m_referencePath.clear();
    m_targetPath.clear();
    m_onTarget = false;
    redraw();
}

void FlipWindow::flip()
{
    if (m_reference.isNull() || m_target.isNull())
        return;
    m_onTarget = !m_onTarget;
    redraw();
}

void FlipWindow::redraw()
{
    const bool both = !m_reference.isNull() && !m_target.isNull();
    m_flip->setEnabled(both);
    m_keep->setEnabled(both);
    if (!both) {
        m_heading->setText(m_referencePath.isEmpty() ? tr("No frame is measured.")
                                                     : tr("A photograph could not be read again."));
        m_note->clear();
        m_view->setPicture(QImage());
        return;
    }
    m_heading->setText(m_onTarget
                           ? tr("<b>%1</b>").arg(m_name.toHtmlEscaped())
                           : tr("<b>Reference, %1</b>")
                                 .arg(QFileInfo(m_referencePath).fileName().toHtmlEscaped()));
    m_note->setText(laidOverNote(m_alignment));
    m_view->setPicture(picture());
}
