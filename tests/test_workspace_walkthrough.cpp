// The walkthrough suite: the real MainWindow, driven the way a user drives it.
//
// ⚑ THE RULE THIS SUITE IS WRITTEN UNDER. A walkthrough test may only do what
// something on screen tells it to do. If a step needs a coordinate, an order or
// a precondition that no visible text describes, that is a UI defect found at
// the moment the test is written -- not a detail of the test. Several
// assertions below therefore check the WORDING on screen before acting on it:
// they are the "could Parallel Universe David do this?" question turned into a
// constraint the suite has to satisfy.
//
// These need a display: the viewport is a real VTK OpenGL widget, and mapping a
// click to a pixel goes through the renderer's own projection. tools/run-tests.sh
// provides one.

#include "core/CrackSearch.h"
#include "core/DisplacementArrows.h"
#include "core/Cautions.h"
#include "core/Defaults.h"
#include "core/Correlation.h"
#include "core/FieldLayout.h"
#include "core/PointReadout.h"
#include "core/StrainFit.h"
#include "core/SubsetOverlay.h"
#include "core/Sequence.h"
#include "core/Masking.h"
#include "core/SessionAlignment.h"
#include "core/Roi.h"
#include "core/ViewFit.h"
#include "gui/ImageViewport.h"
#include "gui/PlotPanel.h"
#include "gui/PointPanel.h"
#include "gui/CollapsibleSection.h"
#include "gui/CalibrationWindow.h"
#include "gui/ComparisonWindow.h"
#include "gui/FlipWindow.h"
#include "gui/MainWindow.h"
#include "gui/MarksWindow.h"
#include "gui/ReliefWindow.h"
#include "gui/RadiographWindow.h"
#include "gui/VolumeWindow.h"
#include "volume_scans.h"
#include "mark_photos.h"

#include "roi_helpers.h"
#include "speckle_photos.h"

#include "radiograph_files.h"
#include <opencv2/imgcodecs.hpp>

#include <QAction>
#include <QApplication>
#include <QGuiApplication>
#include <QClipboard>
#include <QLineEdit>
#include <QRegularExpression>
#include <QCheckBox>
#include <QWheelEvent>
#include <QComboBox>
#include <QDialog>
#include <QStyle>
#include <QStyleOptionComboBox>
#include <QIcon>
#include <QPixmap>
#include <QFrame>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QScopeGuard>
#include <QScrollArea>
#include <QSignalSpy>
#include <QStatusBar>
#include <QTest>
#include <QTimer>
#include <QMessageBox>
#include <QToolBar>
#include <QToolButton>
#include <QDateTimeEdit>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QXmlStreamReader>
#include <QTableWidget>
#include <QItemSelectionModel>
#include <QPlainTextEdit>

#include <cmath>
#include <QFormLayout>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTreeWidget>

#include <QVTKOpenGLNativeWidget.h>
#include <vtkActor2DCollection.h>
#include <vtkActorCollection.h>
#include <vtkAxis.h>
#include <vtkCamera.h>
#include <vtkDataSet.h>
#include <vtkMapper.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>
#include <vtkTextActor.h>
#include <vtkChartXY.h>
#include <vtkFieldData.h>
#include <vtkDoubleArray.h>
#include <vtkSmartPointer.h>
#include <vtkIntArray.h>
#include <vtkRenderWindow.h>
#include <vtkTextProperty.h>
#include <vtkTextRenderer.h>
#include <vtkNew.h>
#include <vtkStringArray.h>
#include <vtkUnstructuredGrid.h>
#include <vtkXMLUnstructuredGridReader.h>

#include <optional>
#include <utility>

namespace {

QString fixture(const QString &name)
{
    return QStringLiteral(SURVIEW_TEST_FIXTURES "/") + name;
}

// Find a control the way a user finds it: by the text it shows.
template <typename T>
T *byVisibleText(QWidget *root, const QString &text)
{
    for (T *candidate : root->findChildren<T *>()) {
        if (candidate->text().contains(text, Qt::CaseInsensitive))
            return candidate;
    }
    return nullptr;
}

// An action reachable from the MENU BAR, as opposed to one that merely exists
// as a child of the window.
//
// ⚑ The difference is the whole rule. findChildren<QAction*> finds an action
// that was constructed and then added to nothing, which is a capability no user
// can reach -- and a negative check proved that is not hypothetical: removing
// the CSV export from the File menu left its case green.
QAction *menuActionLabelled(QMainWindow *window, const QString &text)
{
    for (QAction *menuAction : window->menuBar()->actions()) {
        QMenu *menu = menuAction->menu();
        if (!menu)
            continue;
        for (QAction *action : menu->actions()) {
            // As drawn: the mnemonic marker is not part of what a reader sees.
            QString visible = action->text();
            visible.remove(QLatin1Char('&'));
            if (visible.contains(text, Qt::CaseInsensitive))
                return action;
        }
    }
    return nullptr;
}

QAction *actionLabelled(QWidget *root, const QString &text)
{
    for (QAction *action : root->findChildren<QAction *>()) {
        if (action->text().contains(text, Qt::CaseInsensitive))
            return action;
    }
    return nullptr;
}

// The project tree line whose text starts with a given heading.
// ⚑ The heading's line AND the lines under it, because that is what the panel
// SHOWS. It used to return the top-level text alone, and a case asking whether
// the screen tells a reader the corners can be dragged was answered by a
// sentence the dock was eliding: the string was in the item, and the reader
// could not see it. Splitting the facts onto children is what fixed that, and
// this helper had to learn where the screen puts text or every case built on it
// would have gone red for the wrong reason.
QString projectLine(QWidget *root, const QString &heading)
{
    for (QTreeWidget *tree : root->findChildren<QTreeWidget *>()) {
        for (int i = 0; i < tree->topLevelItemCount(); i++) {
            QTreeWidgetItem *top = tree->topLevelItem(i);
            const QString text = top->text(0);
            if (!text.startsWith(heading))
                continue;
            QStringList shown{text};
            for (int c = 0; c < top->childCount(); c++)
                shown << top->child(c)->text(0);
            return shown.join(QStringLiteral(" \u00b7 "));
        }
    }
    return QString();
}

// The control on the row a given label names. Found through the visible label
// rather than by object name, so the test cannot reach a control the user
// would have no way to identify.
template <typename T>
T *controlLabelled(QWidget *root, const QString &labelText)
{
    for (QFormLayout *form : root->findChildren<QFormLayout *>()) {
        for (int row = 0; row < form->rowCount(); row++) {
            QLayoutItem *labelItem = form->itemAt(row, QFormLayout::LabelRole);
            QLayoutItem *fieldItem = form->itemAt(row, QFormLayout::FieldRole);
            if (!labelItem || !fieldItem)
                continue;
            auto *label = qobject_cast<QLabel *>(labelItem->widget());
            if (!label || !label->text().contains(labelText, Qt::CaseInsensitive))
                continue;
            if (auto *control = qobject_cast<T *>(fieldItem->widget()))
                return control;
        }
    }
    return nullptr;
}

// Any visible label under `root` whose text contains `text`. Used to assert
// that a condition is EXPLAINED on screen, not merely handled.
bool somethingOnScreenSays(QWidget *root, const QString &text)
{
    for (QLabel *label : root->findChildren<QLabel *>()) {
        if (label->isVisible() && label->text().contains(text, Qt::CaseInsensitive))
            return true;
    }
    return false;
}

// Everything an exported file states about how it was made, as one string.
QString provenanceIn(const QString &path)
{
    vtkNew<vtkXMLUnstructuredGridReader> reader;
    reader->SetFileName(path.toLocal8Bit().constData());
    reader->Update();

    QString all;
    vtkFieldData *data = reader->GetOutput()->GetFieldData();
    for (int i = 0; i < data->GetNumberOfArrays(); i++) {
        auto *array = vtkStringArray::SafeDownCast(data->GetAbstractArray(i));
        if (!array)
            continue;
        for (vtkIdType v = 0; v < array->GetNumberOfValues(); v++)
            all += QString::fromStdString(array->GetValue(v)) + QLatin1Char('\n');
    }
    return all;
}

// Mean measured displacement along x over the solved points of one frame.
// Lives here rather than on CorrelationResult: it is how these cases tell one
// frame from another, not something the application itself needs.
double meanU(const CorrelationResult &result)
{
    double sum = 0.0;
    int counted = 0;
    for (const CorrelationPoint &point : result.points) {
        if (!point.converged)
            continue;
        sum += point.u;
        counted++;
    }
    return counted > 0 ? sum / counted : 0.0;
}

// Everything the point readout panel currently says, as one string. Read from
// the visible labels rather than from the panel's own model, so the case is
// asserting what reaches a reader.
QString pointPanelText(QWidget *root)
{
    auto *panel = root->findChild<PointPanel *>();
    if (!panel)
        return QString();
    QStringList parts;
    for (QLabel *label : panel->findChildren<QLabel *>()) {
        if (label->isVisible())
            parts << label->text();
    }
    return parts.join(QLatin1Char('\n'));
}

// Wait for an action to become enabled, rather than asserting the instant the
// field appears.
//
// ⚑ The field is rendered as soon as the measured frame lands; what a run
// ENABLES follows separately. Asserting immediately after hasField() therefore
// asserts an ordering nothing guarantees, and it holds on a fast machine and
// fails on a loaded CI runner -- which is exactly how it was found, with "a
// measured field still could not be exported as a table" against an
// application that exports it perfectly well a moment later.
//
// This waits for the state the case is actually about, so a slow machine
// reports the same result as a fast one. It is not a sleep: it returns as soon
// as the condition holds.
bool waitForEnabled(QAction *action, int timeoutMs = 5000)
{
    if (!action)
        return false;
    return QTest::qWaitFor([action] { return action->isEnabled(); }, timeoutMs);
}

// The two numbers on the panel's displacement line, as numbers.
//
// Returns nothing when the panel is not showing a measured displacement at all
// -- an unmeasured point, or no point under the pointer -- which is a
// different answer from "showing the wrong numbers" and has to stay
// distinguishable from it.
std::optional<std::pair<double, double>> displacementLine(const QString &panel)
{
    for (const QString &line : panel.split(QLatin1Char('\n'))) {
        if (!line.contains(QStringLiteral("px")))
            continue;
        // "<u>, <v> px" -- two numbers, in that order, on one line.
        static const QRegularExpression pattern(
            QStringLiteral("^\\s*(-?[0-9.eE+-]+)\\s*,\\s*(-?[0-9.eE+-]+)\\s*px\\s*$"));
        const QRegularExpressionMatch match = pattern.match(line);
        if (!match.hasMatch())
            continue;
        bool okU = false;
        bool okV = false;
        const double u = match.captured(1).toDouble(&okU);
        const double v = match.captured(2).toDouble(&okV);
        if (okU && okV)
            return std::make_pair(u, v);
    }
    return std::nullopt;
}

// Where a given image pixel currently sits inside the viewport widget.
//
// This asks the viewport through its real projection rather than recomputing
// the camera's framing here. A first version of this helper DID recompute it,
// assuming ResetCamera frames the image exactly; it does not -- it leaves a
// margin -- and the test failed by 16 px while the application was correct.
// A test that re-derives the code's own arithmetic tests the copy.
//
// Aiming through the projection means this helper cannot, on its own, prove the
// frame is the right way up -- so that is proved separately and independently,
// by moving_down_and_right_on_screen_moves_down_and_right_in_the_image below.
// The foldable section with a given title, found the way a reader finds it:
// by the words on its header.
CollapsibleSection *sectionTitled(QWidget *root, const QString &title)
{
    for (CollapsibleSection *section : root->findChildren<CollapsibleSection *>()) {
        auto *header = section->findChild<QToolButton *>();
        if (header && header->text().contains(title, Qt::CaseInsensitive))
            return section;
    }
    return nullptr;
}

// One entry of the Open Example submenu, found by the name it shows. A test
// that opened an example by path would be reaching past the interface into the
// file system; this opens the one a reader can see and press.
QAction *exampleNamed(QMainWindow *window, const QString &name)
{
    for (QAction *top : window->menuBar()->actions()) {
        QMenu *menu = top->menu();
        if (!menu)
            continue;
        for (QAction *action : menu->actions()) {
            QMenu *examples = action->menu();
            if (!examples || !action->text().contains(QStringLiteral("example"),
                                                      Qt::CaseInsensitive))
                continue;
            for (QAction *entry : examples->actions()) {
                if (entry->isEnabled() && !entry->isSeparator()
                    && entry->text().contains(name, Qt::CaseInsensitive))
                    return entry;
            }
        }
    }
    return nullptr;
}

// Everything a window's visible labels say, as one string. The captions of the
// comparison screen are read this way for the same reason the point panel is:
// what is asserted has to be what reaches a reader.
QString visibleText(QWidget *root)
{
    QStringList parts;
    for (QLabel *label : root->findChildren<QLabel *>()) {
        if (label->isVisible())
            parts << label->text();
    }
    return parts.join(QLatin1Char('\n'));
}

QPoint widgetPointForPixel(ImageViewport *viewport, double px, double py)
{
    QPointF position;
    if (!viewport->widgetPositionForImagePixel(QPointF(px, py), position))
        return QPoint(-1, -1);
    return position.toPoint();
}

}  // namespace

class TestWorkspaceWalkthrough : public QObject
{
    Q_OBJECT

private slots:
    void the_calibration_window_opens_from_the_menu_and_says_where_to_begin();
    void initTestCase();
    void init();

    void the_pipeline_controls_say_what_they_do_before_anything_is_loaded();
    void a_region_cannot_be_started_before_there_is_an_image_to_draw_on();
    void entering_the_mode_puts_its_own_instructions_on_screen();
    void the_mode_bar_names_every_way_to_finish_it();
    void closing_is_refused_until_the_bar_says_it_is_ready();
    void moving_down_and_right_on_screen_moves_down_and_right_in_the_image();
    void a_region_drawn_on_screen_is_reported_in_the_project();
    void cancelling_keeps_the_region_that_was_already_in_force();
    void the_region_says_it_can_be_adjusted_where_the_panel_can_show_it();
    void a_correlation_inside_a_region_recovers_a_known_shift();
    void a_field_measured_without_a_region_says_it_covers_the_whole_image();

    void the_panel_warns_when_the_strain_subregion_cannot_hold_the_fit();
    void the_panel_states_how_far_displacement_and_strain_are_averaged();
    void every_number_on_the_analysis_panel_says_what_it_counts_or_measures();
    void the_log_can_be_narrowed_to_the_lines_that_mention_a_word();
    void the_log_can_be_copied_as_it_is_shown();
    void a_measured_field_can_be_switched_to_strain_from_the_screen();
    void strain_is_shown_as_a_relief_that_cannot_be_taken_for_a_shape();
    void a_measured_field_can_be_shown_as_arrows_pointing_the_way_it_moved();
    void the_field_explanation_does_not_cover_the_field_it_explains();
    void the_colour_scale_is_clear_of_the_legend_the_bar_and_the_field();
    void the_field_bar_fits_a_narrow_viewport_and_names_the_channel_in_full();
    void glare_in_the_photographs_can_be_seen_and_is_counted_where_it_misleads();
    void the_cautions_can_be_marked_over_any_map_and_are_counted_in_view();
    void the_plot_s_axis_titles_and_labels_fit_a_short_panel();
    void the_whole_image_can_be_brought_back_into_view_from_the_menu();
    void the_strain_channels_say_why_they_are_unavailable();
    void exporting_is_refused_with_a_reason_until_there_is_a_field();
    void a_measured_field_leaves_the_application_and_says_where_it_went();
    void an_export_records_the_settings_that_produced_it_not_the_ones_on_screen();
    void the_reliability_of_a_field_is_reachable_and_qualified_on_screen();

    void targets_are_listed_in_frame_order_not_the_order_they_were_chosen();
    void every_frame_of_a_sequence_is_measured_and_listed();
    void a_frame_can_be_picked_from_the_project_and_shows_its_own_field();
    void exporting_a_sequence_writes_one_numbered_file_for_each_frame();
    void re_anchoring_is_offered_off_by_default_and_says_what_it_costs();

    void the_point_panel_says_how_to_read_a_field_before_one_exists();
    void pointing_at_a_measured_point_reads_out_what_it_measured();
    void a_pinned_point_stays_on_screen_when_the_pointer_moves_away();
    void pointing_away_from_the_field_says_so_rather_than_going_blank();

    void a_measured_field_can_also_leave_as_a_table_anything_opens();
    void the_first_screen_shows_the_whole_path_not_only_its_first_step();
    void every_tool_has_an_icon_and_says_its_name_under_the_pointer();
    void the_usual_keys_do_the_usual_things();
    void the_status_bar_says_the_next_step_all_the_way();
    void the_colors_and_the_scale_of_a_map_can_be_chosen();
    void the_shipped_examples_can_be_opened_from_the_menu();
    void a_session_saved_and_reopened_is_the_session_that_was_saved();
    void a_committed_region_can_be_adjusted_without_drawing_it_again();
    void a_corner_can_be_added_to_an_edge_and_taken_out_again_on_the_image();
    void a_refusal_to_remove_a_corner_does_not_take_the_picture_with_it();
    void a_region_moves_bodily_while_a_click_inside_it_still_pins_a_reading();
    void a_click_beside_a_corner_that_moves_nothing_keeps_the_measured_field();
    void the_speckle_estimate_describes_the_image_and_radius_in_force();
    void the_second_pass_is_on_screen_and_says_what_it_does_and_costs();
    void scrolling_the_analysis_panel_does_not_change_what_will_be_measured();
    void the_repaired_points_can_be_seen_on_the_map_and_counted_beside_it();
    void a_hole_can_be_cut_out_of_a_region_from_the_screen();
    void the_viewport_says_which_way_its_axes_run();
    void the_plot_panel_says_what_it_is_for_before_a_sequence_exists();
    void an_extensometer_is_placed_by_clicking_and_plotted_over_the_sequence();
    void a_line_probe_plots_the_map_on_screen_along_the_line_it_was_drawn();

    void a_region_is_built_from_shapes_added_and_cut_in_order();
    void a_crack_is_shown_and_cut_along_from_the_menu();
    void a_shape_selected_in_the_project_can_be_taken_away();
    void dragging_a_rectangle_s_corner_resizes_it_about_the_opposite_one();
    void exporting_a_sequence_as_tables_numbers_them_and_keeps_the_extension();
    void a_series_exported_without_times_is_numbered_by_frame_and_says_so();
    void times_read_from_the_file_names_reach_the_exported_series();
    void the_frame_times_follow_the_images_and_say_what_is_missing();
    void the_record_says_when_an_image_was_taken_or_that_it_does_not_say();
    void a_scale_and_landmarks_are_marked_after_a_run_and_reach_the_file();
    void with_a_wide_font_no_panel_is_cut_off_at_the_right();
    void separate_marks_are_drawn_against_force_and_come_back_with_the_project();
    void scans_of_the_inside_are_drawn_against_time_and_come_back_with_the_project();
    void strain_from_radiographs_is_drawn_against_time_and_comes_back_with_the_project();
    void the_printed_size_of_code_markers_gives_the_scale();
    void a_mark_is_placed_on_the_reference_and_goes_with_it();
    void a_test_record_gives_each_frame_its_force_by_time();
    void a_creep_test_counts_from_the_hung_weight_and_carries_it();
    void forces_are_typed_or_pasted_for_each_frame_and_exported();

    void the_comparison_with_a_known_answer_says_why_it_is_unavailable_before_a_run();
    void an_example_that_states_its_own_answer_is_measured_against_it_on_screen();
    void a_dataset_that_states_no_answer_says_so_rather_than_offering_a_comparison();

    void the_subset_can_be_seen_at_its_real_size_before_any_run();
    void the_points_drawn_in_the_subregion_are_the_ones_the_panel_counts();
    void the_drawn_subset_follows_the_radius_that_will_be_measured();

    void what_the_camera_recorded_is_readable_before_any_correlation();
    void a_camera_reading_can_be_pinned_without_a_field_to_read();
    void the_pixel_read_out_is_the_one_the_file_holds_at_that_position();
    void clicking_another_pixel_moves_the_pin_rather_than_releasing_it();

    void the_window_carries_the_application_icon();
    void the_speckle_estimate_says_what_it_needs_before_any_image_exists();
    void the_empty_workspace_offers_the_examples_it_ships_with();
    void a_panel_section_folds_away_and_says_what_it_still_holds();
    void a_folded_section_still_governs_the_run();
    void subsets_beside_a_cut_are_left_out_and_the_screen_says_so();
    void the_masking_settings_are_saved_with_the_project_and_come_back_with_it();
    void a_target_from_another_session_is_measured_once_the_screen_says_how();
    void ground_is_marked_where_the_screen_says_and_the_run_is_aligned_on_it();
    void a_known_length_is_marked_where_the_screen_says_and_gives_the_scale();
    void ground_that_moved_is_marked_on_the_picture();
    void ground_a_known_length_and_a_tilt_come_back_with_the_project();
    void a_tilted_camera_is_fitted_where_the_screen_says();
    void code_markers_are_marked_as_ground_and_aligned_on();
    void the_separate_sessions_switch_is_saved_with_the_project();

    void the_settings_window_is_on_the_file_menu_and_names_every_default();
    void a_new_project_starts_from_the_defaults_saved_in_settings();
    void a_project_that_is_opened_keeps_its_own_settings_whatever_the_defaults();
    void restoring_surview_s_own_defaults_is_offered_and_takes_effect();
    void a_window_that_starts_from_saved_defaults_says_which_differ();
    void a_damaged_defaults_file_is_reported_rather_than_used();

private:
    // ⚑ The defaults live in the user's own configuration folder, and a test that
    // read or wrote them there would both depend on and damage the developer's
    // own settings. Every case runs against a file of its own, emptied first.
    QTemporaryDir m_defaultsDir;
};

void TestWorkspaceWalkthrough::initTestCase()
{
    QVERIFY2(qApp, "the walkthrough needs a QApplication");
    QVERIFY(m_defaultsDir.isValid());
    setDefaultsPathForTesting(m_defaultsDir.filePath(QStringLiteral("defaults.json")));
}

void TestWorkspaceWalkthrough::init()
{
    QCOMPARE(forgetDefaults(defaultsPath()), QString());
}

void TestWorkspaceWalkthrough::the_pipeline_controls_say_what_they_do_before_anything_is_loaded()
{
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    // Every capability has to be visible; nothing may exist only as a shortcut.
    QVERIFY(actionLabelled(&window, QStringLiteral("Add to Region")));
    QVERIFY(actionLabelled(&window, QStringLiteral("Cut from Region")));
    QVERIFY(actionLabelled(&window, QStringLiteral("Auto-detect ROI")));
    QVERIFY(actionLabelled(&window, QStringLiteral("Clear ROI")));
    QVERIFY(actionLabelled(&window, QStringLiteral("Run Correlation")));

    // A disabled control must explain itself rather than merely refuse.
    QAction *run = actionLabelled(&window, QStringLiteral("Run Correlation"));
    QVERIFY(!run->isEnabled());
    QVERIFY(!run->toolTip().isEmpty());
    QVERIFY(run->toolTip().contains(QStringLiteral("reference"), Qt::CaseInsensitive));

    // And the project must say there is no region, not stay silent about it.
    QVERIFY(projectLine(&window, QStringLiteral("Region of interest"))
                .contains(QStringLiteral("none")));
}

void TestWorkspaceWalkthrough::a_region_cannot_be_started_before_there_is_an_image_to_draw_on()
{
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QAction *define = actionLabelled(&window, QStringLiteral("Add to Region"));
    QVERIFY(!define->isEnabled());
    QVERIFY(define->toolTip().contains(QStringLiteral("image"), Qt::CaseInsensitive));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    QVERIFY(define->isEnabled());
}

void TestWorkspaceWalkthrough::entering_the_mode_puts_its_own_instructions_on_screen()
{
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));

    auto *viewport = window.findChild<ImageViewport *>();
    QVERIFY(viewport);
    QVERIFY(!viewport->isDrawingRoi());

    actionLabelled(&window, QStringLiteral("Add Polygon"))->trigger();
    QVERIFY(viewport->isDrawingRoi());

    // The mode must announce itself. A mode you cannot see you are in is the
    // failure this bar exists to prevent.
    QLabel *instructions =
        byVisibleText<QLabel>(viewport, QStringLiteral("Adding a polygon"));
    QVERIFY2(instructions, "entering ROI mode showed no on-screen instruction");
    QVERIFY(instructions->isVisible());
    QVERIFY(instructions->text().contains(QStringLiteral("click"), Qt::CaseInsensitive));
}

void TestWorkspaceWalkthrough::the_mode_bar_names_every_way_to_finish_it()
{
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));

    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Add Polygon"))->trigger();

    // Buttons, not shortcuts. If the keyboard were the only way out, a user who
    // was never told would be stuck in a mode with no visible exit.
    QVERIFY2(byVisibleText<QPushButton>(viewport, QStringLiteral("Close shape")),
             "no visible control to finish the boundary");
    QVERIFY2(byVisibleText<QPushButton>(viewport, QStringLiteral("Cancel")),
             "no visible control to abandon the boundary");
    QVERIFY2(byVisibleText<QPushButton>(viewport, QStringLiteral("Undo")),
             "no visible control to take back a corner");

    // The keyboard routes are accelerators, and are named on screen so they can
    // be discovered rather than guessed.
    QLabel *instructions =
        byVisibleText<QLabel>(viewport, QStringLiteral("Adding a polygon"));
    QVERIFY(instructions->text().contains(QStringLiteral("Enter")));
    QVERIFY(instructions->text().contains(QStringLiteral("Esc")));
}

void TestWorkspaceWalkthrough::closing_is_refused_until_the_bar_says_it_is_ready()
{
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));

    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Add Polygon"))->trigger();

    QPushButton *close = byVisibleText<QPushButton>(viewport, QStringLiteral("Close shape"));
    QLabel *instructions = byVisibleText<QLabel>(viewport, QStringLiteral("Adding a polygon"));

    // Refusing is not enough on its own: the reason has to be readable.
    QVERIFY(!close->isEnabled());
    QVERIFY(instructions->text().contains(QStringLiteral("at least 3")));

    for (const QPoint &pixel : {QPoint(40, 40), QPoint(180, 40), QPoint(180, 120)}) {
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                          widgetPointForPixel(viewport, pixel.x(), pixel.y()));
    }

    QVERIFY(close->isEnabled());
    QVERIFY(instructions->text().contains(QStringLiteral("ready to close")));
}

void TestWorkspaceWalkthrough::moving_down_and_right_on_screen_moves_down_and_right_in_the_image()
{
    // ⚑ The independent orientation check. Everything else in this file aims
    // through the viewport's own projection, so a mirrored or transposed frame
    // would move the aim and the target together and stay green. This case
    // assumes NOTHING about scale, margin or centring: it clicks two points a
    // fixed distance apart on screen and asserts only the direction of travel.
    //
    // It exists because that exact bug was real. TIFFs were displayed
    // vertically mirrored, and a measured field agreed with the photograph only
    // for one file format, by accident.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));

    auto *viewport = window.findChild<ImageViewport *>();
    QSignalSpy drawn(viewport, &ImageViewport::shapeDrawn);

    // Three corners, placed by pure widget offsets from the widget's centre.
    const QPoint centre(viewport->width() / 2, viewport->height() / 2);
    const QPoint downRight = centre + QPoint(60, 40);

    actionLabelled(&window, QStringLiteral("Add Polygon"))->trigger();
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, centre);
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, downRight);
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                      centre + QPoint(0, 40));
    byVisibleText<QPushButton>(viewport, QStringLiteral("Close shape"))->click();

    QCOMPARE(drawn.count(), 1);
    const auto shape = drawn.first().first().value<RegionShape>();
    QCOMPARE(shape.points.size(), 3);

    const QPoint first = shape.points.at(0);
    const QPoint second = shape.points.at(1);

    // Right on screen must be a LARGER x in the image.
    QVERIFY2(second.x() > first.x(),
             qPrintable(QStringLiteral("moving right on screen gave x %1 then %2")
                            .arg(first.x()).arg(second.x())));
    // Down on screen must be a LARGER y in the image -- the assertion a
    // vertically mirrored frame fails.
    QVERIFY2(second.y() > first.y(),
             qPrintable(QStringLiteral("moving down on screen gave y %1 then %2")
                            .arg(first.y()).arg(second.y())));

    // And the horizontal move must not have leaked into the vertical axis, nor
    // the reverse: a transposed frame passes both tests above.
    const QPoint third = shape.points.at(2);
    QCOMPARE(third.x(), first.x());
    QVERIFY(third.y() > first.y());
}

void TestWorkspaceWalkthrough::a_region_drawn_on_screen_is_reported_in_the_project()
{
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));

    auto *viewport = window.findChild<ImageViewport *>();
    QSignalSpy drawn(viewport, &ImageViewport::shapeDrawn);

    actionLabelled(&window, QStringLiteral("Add Polygon"))->trigger();
    for (const QPoint &pixel : {QPoint(40, 40), QPoint(180, 40),
                                QPoint(180, 120), QPoint(40, 120)}) {
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                          widgetPointForPixel(viewport, pixel.x(), pixel.y()));
    }
    byVisibleText<QPushButton>(viewport, QStringLiteral("Close shape"))->click();

    QCOMPARE(drawn.count(), 1);
    QVERIFY(!viewport->isDrawingRoi());

    const auto shape = drawn.first().first().value<RegionShape>();
    QCOMPARE(shape.points.size(), 4);
    QVERIFY(!shape.isCut());
    const RegionOfInterest roi = window.roi();
    QCOMPARE(roi.shapes.size(), 1);
    QCOMPARE(roi.origin, RegionOfInterest::Drawn);

    // The corners must land where they were aimed. A few pixels of slack for
    // the widget-to-pixel rounding; a mirrored or transposed frame would be off
    // by the whole image, not by two.
    const QRect box = roi.bounds();
    QVERIFY2(qAbs(box.left() - 40) <= 3, qPrintable(QString::number(box.left())));
    QVERIFY2(qAbs(box.top() - 40) <= 3, qPrintable(QString::number(box.top())));
    QVERIFY2(qAbs(box.right() - 180) <= 3, qPrintable(QString::number(box.right())));
    QVERIFY2(qAbs(box.bottom() - 120) <= 3, qPrintable(QString::number(box.bottom())));

    // And the project has to say so, in words, without being asked.
    const QString line = projectLine(&window, QStringLiteral("Region of interest"));
    QVERIFY(!line.contains(QStringLiteral("none")));
    QVERIFY2(line.contains(QStringLiteral("1 shape")), qPrintable(line));
    QVERIFY(line.contains(QStringLiteral("drawn by hand")));
    // The shape itself is listed under it, numbered, with its corners.
    QVERIFY2(line.contains(QStringLiteral("1. + polygon of 4 corners")),
             qPrintable(QStringLiteral("the drawn polygon is not listed in the project "
                                       "with its corners: ") + line));

    // Clearing it is offered only once there is something to clear.
    QAction *clear = actionLabelled(&window, QStringLiteral("Clear ROI"));
    QVERIFY(clear->isEnabled());
    clear->trigger();
    QVERIFY(projectLine(&window, QStringLiteral("Region of interest"))
                .contains(QStringLiteral("none")));
    QVERIFY(!clear->isEnabled());
}

void TestWorkspaceWalkthrough::cancelling_keeps_the_region_that_was_already_in_force()
{
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));

    auto *viewport = window.findChild<ImageViewport *>();

    // Draw one and keep it.
    actionLabelled(&window, QStringLiteral("Add Polygon"))->trigger();
    for (const QPoint &pixel : {QPoint(40, 40), QPoint(180, 40), QPoint(180, 120)}) {
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                          widgetPointForPixel(viewport, pixel.x(), pixel.y()));
    }
    byVisibleText<QPushButton>(viewport, QStringLiteral("Close shape"))->click();
    const QString kept = projectLine(&window, QStringLiteral("Region of interest"));
    QVERIFY(!kept.contains(QStringLiteral("none")));

    // Start another, then abandon it. Abandoning a NEW boundary must not
    // discard the one already in force -- that would lose work the user never
    // asked to lose.
    actionLabelled(&window, QStringLiteral("Add Polygon"))->trigger();
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                      widgetPointForPixel(viewport, 60, 60));
    byVisibleText<QPushButton>(viewport, QStringLiteral("Cancel"))->click();

    QVERIFY(!viewport->isDrawingRoi());
    QCOMPARE(projectLine(&window, QStringLiteral("Region of interest")), kept);
}

void TestWorkspaceWalkthrough::a_correlation_inside_a_region_recovers_a_known_shift()
{
    // End to end, against an answer known independently of the code: the target
    // fixture IS the reference displaced by exactly +3 px in x and 0 in y.
    // Anything that transposes, mirrors or mis-scales the frame between the
    // screen, the region and the engine shows up here as the wrong number.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});

    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Add Polygon"))->trigger();
    for (const QPoint &pixel : {QPoint(60, 50), QPoint(170, 50),
                                QPoint(170, 110), QPoint(60, 110)}) {
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                          widgetPointForPixel(viewport, pixel.x(), pixel.y()));
    }
    byVisibleText<QPushButton>(viewport, QStringLiteral("Close shape"))->click();

    QAction *run = actionLabelled(&window, QStringLiteral("Run Correlation"));
    QVERIFY2(run->isEnabled(), "a matching target and a region were not enough to run");
    run->trigger();

    // The run is on a worker thread; wait for the field to appear.
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");

    const CorrelationResult &result = window.lastResult();
    QVERIFY(result.restrictedToRoi);
    QVERIFY2(result.converged > 100,
             qPrintable(QStringLiteral("only %1 points solved").arg(result.converged)));

    // Every solved point measures the same rigid shift, so the mean is the
    // measurement and the spread is the noise on it.
    double sumU = 0.0, sumV = 0.0;
    int counted = 0;
    for (const CorrelationPoint &point : result.points) {
        if (!point.converged)
            continue;
        sumU += point.u;
        sumV += point.v;
        counted++;
    }
    QVERIFY(counted > 0);
    const double meanU = sumU / counted;
    const double meanV = sumV / counted;

    QVERIFY2(qAbs(meanU - 3.0) < 0.1,
             qPrintable(QStringLiteral("mean u was %1, expected 3").arg(meanU)));
    QVERIFY2(qAbs(meanV) < 0.1,
             qPrintable(QStringLiteral("mean v was %1, expected 0").arg(meanV)));

    // And the points must sit inside the region that was drawn, not over the
    // whole picture. Checked against the region the project actually recorded,
    // so this asserts the restriction held rather than re-asserting where the
    // clicks landed.
    const QRect box = window.roi().bounds();
    QVERIFY(box.width() < 200);          // a real restriction, not the whole image
    for (const CorrelationPoint &point : result.points) {
        QVERIFY(point.x >= box.left() && point.x <= box.right());
        QVERIFY(point.y >= box.top() && point.y <= box.bottom());
    }
}


void TestWorkspaceWalkthrough::the_panel_warns_when_the_strain_subregion_cannot_hold_the_fit()
{
    // The condition this covers is invisible by construction: the engine does
    // not refuse a subregion too small for its minimum, it quietly fits over
    // the nearest points instead. If the panel does not say so while the
    // numbers are being chosen, nothing ever does.
    //
    // NEGATIVE CHECK (2026-08-19): with the advice label forced hidden, this
    // failed on "a strain subregion too small for its minimum drew no warning".
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto *strainRadius =
        controlLabelled<QDoubleSpinBox>(&window, QStringLiteral("Subregion radius"));
    auto *strainMinimum =
        controlLabelled<QSpinBox>(&window, QStringLiteral("Fewest points"));
    auto *gridStep = controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"));
    QVERIFY2(strainRadius && strainMinimum && gridStep,
             "the Analysis panel has no strain controls to set");

    // Defaults must be usable without adjustment, or the first run of every
    // new project starts on a warning.
    QVERIFY2(!somethingOnScreenSays(&window, QStringLiteral("nearest")),
             "the panel's own default strain settings draw a warning");

    // Now ask for something the grid cannot supply.
    gridStep->setValue(20);
    strainRadius->setValue(20.0);
    strainMinimum->setValue(30);

    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("nearest")),
             "a strain subregion too small for its minimum drew no warning");
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("best case")),
             "the warning did not say the count is for a point with grid all around it");

    // And it goes away again when the settings become satisfiable, rather than
    // staying up as permanent background noise.
    //
    // ⚑ Not yet at a radius of exactly one grid step: the engine uses none of
    // the four points sitting ON it, finds one, and fetches the rest from
    // outside. Until 2026-12-23 the panel counted those four and said nothing.
    strainMinimum->setValue(4);
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("nearest")),
             "a subregion holding only its own centre drew no warning");
    strainRadius->setValue(20.5);
    QVERIFY2(!somethingOnScreenSays(&window, QStringLiteral("nearest")),
             "the warning stayed up after the settings were made satisfiable");
}

namespace {

// The log dock's own widgets, found the way a reader finds them: the text
// box by what it invites, the button by what it says.
QLineEdit *logFilterField(QWidget *root)
{
    for (QLineEdit *field : root->findChildren<QLineEdit *>()) {
        if (field->placeholderText().contains(QStringLiteral("Filter the log")))
            return field;
    }
    return nullptr;
}

// A modal message the window raises, read and closed as a reader would: read,
// then its button pressed. Armed BEFORE the step that raises it, since that step
// does not return until the message is closed. Gives up after ten seconds, so a
// message that never comes fails the case instead of hanging it.
class MessageReader
{
public:
    void arm() { poll(200); }
    QString text() const { return m_text; }

private:
    void poll(int attemptsLeft)
    {
        if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
            m_text = box->text();
            box->accept();
            return;
        }
        if (attemptsLeft > 0)
            QTimer::singleShot(50, [this, attemptsLeft] { poll(attemptsLeft - 1); });
    }
    QString m_text;
};

QPlainTextEdit *logView(QWidget *root)
{
    for (QPlainTextEdit *view : root->findChildren<QPlainTextEdit *>()) {
        if (view->isReadOnly())
            return view;
    }
    return nullptr;
}

}  // namespace

void TestWorkspaceWalkthrough::the_log_can_be_narrowed_to_the_lines_that_mention_a_word()
{
    // A sequence run writes a log worth searching, and the panel offered only
    // scrolling. Narrowing is stated as "N of M lines", so a narrowed log is
    // never mistaken for the whole of it.
    //
    // Written red first (2026-10-07). NEGATIVE CHECKS: the count never shown
    // failed on "does not say it is narrowed"; a case-sensitive filter failed
    // on "showed nothing"; a Copy that ignored the filter failed the copy case
    // below, once that case narrowed the log before copying. NOT COVERED: the
    // 1000-line limit this replaced, since nothing on screen can write 1000
    // lines to the log and log() is not reachable from a test.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});

    QLineEdit *filter = logFilterField(&window);
    QPlainTextEdit *view = logView(&window);
    QVERIFY2(filter && filter->isVisible(), "the log offers no way to narrow it");
    QVERIFY(view);
    const QStringList everything = view->toPlainText().split(QLatin1Char('\n'));
    QVERIFY2(everything.size() >= 3, "too little in the log for this to mean anything");

    QTest::keyClicks(filter, QStringLiteral("TARGET"));   // case is not the reader's problem
    const QStringList shown = view->toPlainText().split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    QVERIFY2(!shown.isEmpty(), "narrowing to a word the log contains showed nothing");
    QVERIFY2(shown.size() < everything.size(), "narrowing hid nothing");
    for (const QString &line : shown)
        QVERIFY2(line.contains(QStringLiteral("target"), Qt::CaseInsensitive), qPrintable(line));
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("%1 of %2 lines")
                                                .arg(shown.size()).arg(everything.size())),
             "a narrowed log does not say it is narrowed");

    filter->clear();
    QCOMPARE(view->toPlainText().split(QLatin1Char('\n')), everything);
}

void TestWorkspaceWalkthrough::the_log_can_be_copied_as_it_is_shown()
{
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));

    QPushButton *copy = nullptr;
    for (QPushButton *button : window.findChildren<QPushButton *>()) {
        if (button->text().contains(QStringLiteral("Copy"), Qt::CaseInsensitive))
            copy = button;
    }
    QVERIFY2(copy && copy->isVisible(), "the log offers no Copy");

    // Narrowed first: unnarrowed, "what is shown" and "everything" are the
    // same text and a Copy that ignored the filter would pass.
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});
    QTest::keyClicks(logFilterField(&window), QStringLiteral("target"));
    const QString shown = logView(&window)->toPlainText();
    QVERIFY(!shown.isEmpty());

    QGuiApplication::clipboard()->clear();
    QTest::mouseClick(copy, Qt::LeftButton);
    QCOMPARE(QGuiApplication::clipboard()->text(), shown);
}

void TestWorkspaceWalkthrough::a_field_measured_without_a_region_says_it_covers_the_whole_image()
{
    // With no region drawn the run measures every place on the picture --
    // background, grips, glare -- and some of those correlate and are reported
    // as solved. Drawing a region is the remedy, so a field measured without
    // one says so beside the field and in the run report, and points at the
    // control that draws one. A field measured inside a region does not.
    //
    // Written red first (2026-10-09), failing on the Run tooltip. NEGATIVE
    // CHECKS: the field bar note removed failed on "nothing beside the field";
    // the note shown whatever the region failed on "still says the whole image
    // was measured"; the report line removed failed on "the run report does not
    // say". NOT COVERED: the exported files' own statement of it ("None: the
    // whole image was measured"), which predates this and has no case.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(12);

    auto *viewport = window.findChild<ImageViewport *>();
    QAction *run = actionLabelled(&window, QStringLiteral("Run Correlation"));
    QVERIFY2(run->toolTip().contains(QStringLiteral("whole image")),
             qPrintable(QStringLiteral("before a run without a region, Run says: ")
                        + run->toolTip()));
    run->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");
    QVERIFY(!window.lastResult().restrictedToRoi);

    const QString said = wholeImageMeasuredNote();
    QVERIFY2(said.contains(QStringLiteral("Add to Region")),
             "the note does not name the control that draws a region");
    QVERIFY2(somethingOnScreenSays(viewport, said),
             "nothing beside the field says the whole image was measured");
    QVERIFY2(logView(&window)->toPlainText().contains(said),
             "the run report does not say the whole image was measured");

    // And not once there is a region.
    QVERIFY(waitForEnabled(actionLabelled(&window, QStringLiteral("Add Polygon"))));
    actionLabelled(&window, QStringLiteral("Add Polygon"))->trigger();
    for (const QPoint &pixel : {QPoint(60, 50), QPoint(170, 50),
                                QPoint(170, 110), QPoint(60, 110)}) {
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                          widgetPointForPixel(viewport, pixel.x(), pixel.y()));
    }
    byVisibleText<QPushButton>(viewport, QStringLiteral("Close shape"))->click();
    QVERIFY2(!run->toolTip().contains(QStringLiteral("whole image")),
             qPrintable(QStringLiteral("with a region, Run says: ") + run->toolTip()));
    QVERIFY(waitForEnabled(run));
    run->trigger();
    QVERIFY2(QTest::qWaitFor([&window, viewport] {
                 return window.lastResult().restrictedToRoi && viewport->hasField();
             }, 120000),
             "the run inside the region did not finish");
    QVERIFY2(!somethingOnScreenSays(viewport, said),
             "a field measured inside a region still says the whole image was measured");
}


void TestWorkspaceWalkthrough::every_number_on_the_analysis_panel_says_what_it_counts_or_measures()
{
    // "10" beside "Max iterations" is guessable; "0.70" beside "Try again
    // below this correlation" is a number on a scale the reader has to know.
    // The panel stated units in some places and not others, which is worse
    // than either, so the rule is enforced over every numeric control rather
    // than remembered one control at a time: a unit, a symbol or a counted
    // noun, inside the box, where the number is read.
    //
    // Written red first (2026-10-07): it named six bare boxes, "10", "5",
    // "0.90", "0.70", "0.80" and "20". NEGATIVE CHECK: with the counted noun
    // fixed at its plural, the singular comparison failed.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QStringList bare;
    int checked = 0;
    for (QAbstractSpinBox *box : window.findChildren<QAbstractSpinBox *>()) {
        QString prefix, suffix;
        if (auto *whole = qobject_cast<QSpinBox *>(box)) {
            prefix = whole->prefix();
            suffix = whole->suffix();
        } else if (auto *real = qobject_cast<QDoubleSpinBox *>(box)) {
            prefix = real->prefix();
            suffix = real->suffix();
        } else {
            continue;
        }
        checked++;
        if (prefix.trimmed().isEmpty() && suffix.trimmed().isEmpty())
            bare << QStringLiteral("%1 (%2)").arg(box->objectName(), box->text());
    }
    QVERIFY2(checked >= 8, "found too few numeric controls for this to mean anything");
    QVERIFY2(bare.isEmpty(),
             qPrintable(QStringLiteral("numbers with no unit or noun: %1")
                            .arg(bare.join(QStringLiteral(", ")))));

    // And a counted noun in the right number, which a fixed suffix gets wrong.
    auto *iterations = controlLabelled<QSpinBox>(&window, QStringLiteral("Max iterations"));
    QVERIFY(iterations);
    iterations->setValue(1);
    QCOMPARE(iterations->text(), QStringLiteral("1 iteration"));
    iterations->setValue(12);
    QCOMPARE(iterations->text(), QStringLiteral("12 iterations"));
}

void TestWorkspaceWalkthrough::the_panel_states_how_far_displacement_and_strain_are_averaged()
{
    // The other half of the trade the noise floor reports, said while the
    // numbers that decide it are being chosen, and following them.
    //
    // NEGATIVE CHECK (2026-10-07): with the displacement line written for a
    // fixed 16 px radius instead of the control's, this failed on "the panel
    // does not say how far a displacement is averaged".
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto *subsetRadius = controlLabelled<QSpinBox>(&window, QStringLiteral("Subset radius"));
    auto *gridStep = controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"));
    auto *strainRadius =
        controlLabelled<QDoubleSpinBox>(&window, QStringLiteral("Subregion radius"));
    QVERIFY2(subsetRadius && gridStep && strainRadius,
             "the Analysis panel has no subset, step or subregion control to set");

    // Lopsided, so a subset taken as 2r or a gauge taken as 2R would not
    // produce these numbers: 21 px subset, two 10 px steps either side.
    subsetRadius->setValue(10);
    gridStep->setValue(10);
    strainRadius->setValue(24.0);

    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("average over its 21 px subset")),
             "the panel does not say how far a displacement is averaged");
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("average over 61 px")),
             "the panel does not state the virtual strain gauge");
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("not the smallest feature")),
             "the lengths are stated without saying they are not a resolved feature size");

    // It follows the control, rather than being written once.
    subsetRadius->setValue(16);
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("average over its 33 px subset")),
             "the displacement length did not follow the subset radius");
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("average over 73 px")),
             "the strain gauge did not follow the subset radius");
}

void TestWorkspaceWalkthrough::a_measured_field_can_be_switched_to_strain_from_the_screen()
{
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});

    auto *viewport = window.findChild<ImageViewport *>();

    // A coarser grid than the default, so this stays a UI test rather than a
    // two-minute correlation. Set through the same controls a user would.
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(12);

    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");

    // What is on screen must name the channel being shown. Without that, a
    // strain map and a displacement map are the same picture in the same
    // colours meaning entirely different numbers.
    auto *choice = viewport->findChild<QComboBox *>();
    QVERIFY2(choice, "the field on screen offers no way to see which channel it is");
    QVERIFY2(choice->isVisible(), "the field channel selector is not visible");
    QCOMPARE(viewport->fieldChannel(), FieldChannel::DisplacementMagnitude);
    QVERIFY(choice->currentText().contains(QStringLiteral("Displacement")));

    // Switch to strain the way a user does: by picking its name from the list.
    const int strainIndex = choice->findText(fieldChannelName(FieldChannel::StrainXX));
    QVERIFY2(strainIndex >= 0, "the selector does not offer the strain channel");
    choice->setCurrentIndex(strainIndex);

    QCOMPARE(viewport->fieldChannel(), FieldChannel::StrainXX);
    QVERIFY(viewport->hasField());

    // And the run really did fit strain, so this is a channel with something
    // in it rather than an empty overlay the selector was happy to switch to.
    QVERIFY(window.lastResult().hasStrain());
}

namespace {

// Where the image's four corners land on screen, through the renderer's own
// projection rather than a second copy of the camera arithmetic.
bool imageCornersOnScreen(ImageViewport *viewport, int width, int height,
                          QVector<QPointF> &corners)
{
    corners.clear();
    const QPointF pixels[] = {QPointF(-0.5, -0.5), QPointF(width - 0.5, -0.5),
                              QPointF(-0.5, height - 0.5),
                              QPointF(width - 0.5, height - 0.5)};
    for (const QPointF &pixel : pixels) {
        QPointF position;
        if (!viewport->widgetPositionForImagePixel(pixel, position))
            return false;
        corners << position;
    }
    return true;
}

// The bar a measured field explains itself in: the frame holding the channel
// selector, which is what a reader sees across the top of the picture.
QWidget *fieldExplanationBar(ImageViewport *viewport)
{
    auto *choice = viewport->findChild<QComboBox *>();
    return choice ? choice->parentWidget() : nullptr;
}

}  // namespace

void TestWorkspaceWalkthrough::the_field_explanation_does_not_cover_the_field_it_explains()
{
    // Found by screenshot on DIC Challenge Sample 3: the bar explaining the
    // field was drawn over the top 20 image pixels of it, which is where the
    // first grid row sits. A tall specimen loses more. The picture is fitted
    // into the part of the viewport the bar leaves free.
    //
    // Wide and short on purpose, so the image is fitted by its HEIGHT: a
    // square image in a tall viewport is fitted by its width and would leave
    // room above it by accident.
    //
    // NEGATIVE CHECK (2026-10-07): with the refit left out of the moment the
    // bar appears, this failed on "the image's top edge is at 80 px, under the
    // explanation bar"; it also catches both arithmetic faults in
    // tests/test_view_fit.cpp. With the legend left out of the fit, it failed
    // at 1000 x 1000 on "under the coordinate legend" -- and passed while the
    // case ran at one wide window only, because a square image centred in a
    // wide viewport never reaches the corner the legend sits in.
    //
    // (2026-10-09) It also caught the bar having no height limit: one more
    // sentence in the note grew it to 673 px of a narrow viewport and left the
    // fit nowhere to put the picture. The notes scroll past 40 per cent of the
    // viewport now; with that share set to 1.0 this fails again on "under the
    // explanation bar, which reaches 671 px". Run it through ctest: xvfb-run's
    // own default screen is too small for the 1000 x 1000 window, and there
    // the mutation passes.
    MainWindow window;
    window.resize(1600, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});
    auto *viewport = window.findChild<ImageViewport *>();
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(12);
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");
    QTest::qWait(50);

    QWidget *bar = fieldExplanationBar(viewport);
    QVERIFY2(bar && bar->isVisible(), "the field is shown without its explanation");
    QWidget *legend = nullptr;
    for (QLabel *label : viewport->findChildren<QLabel *>()) {
        if (label->text().contains(QStringLiteral("x right, y down")))
            legend = label->parentWidget() == viewport ? label : label->parentWidget();
    }
    QVERIFY2(legend && legend->isVisible(), "no coordinate-frame legend on screen");

    // Twice: wide and short, where the image is fitted by its height and meets
    // the bar; then narrow and tall, where it is fitted by its width and its
    // bottom corners reach the legend in the corner. The resize also asks the
    // view to refit itself, as it should when nobody has zoomed.
    const ImageRecord &record = viewport->record();
    for (const QSize &size : {QSize(1600, 700), QSize(1000, 1000)}) {
        window.resize(size);
        QTest::qWait(100);
        QVector<QPointF> corners;
        QVERIFY(imageCornersOnScreen(viewport, record.width, record.height, corners));
        const QRectF image(QPointF(std::min(corners[0].x(), corners[2].x()),
                                   std::min(corners[0].y(), corners[1].y())),
                           QPointF(std::max(corners[1].x(), corners[3].x()),
                                   std::max(corners[2].y(), corners[3].y())));
        const QString where = QStringLiteral("at %1 x %2: image (%3, %4) to (%5, %6)")
                                  .arg(size.width()).arg(size.height())
                                  .arg(image.left()).arg(image.top())
                                  .arg(image.right()).arg(image.bottom());
        QVERIFY2(image.top() >= bar->geometry().bottom(),
                 qPrintable(where + QStringLiteral(", under the explanation bar, "
                                                   "which reaches %1 px")
                                        .arg(bar->geometry().bottom())));
        QVERIFY2(QRectF(viewport->rect()).adjusted(-1, -1, 1, 1).contains(image),
                 qPrintable(where + QStringLiteral(", not all inside the viewport")));
        QVERIFY2(!image.intersects(QRectF(legend->geometry())),
                 qPrintable(where + QStringLiteral(", under the coordinate legend at "
                                                   "(%1, %2)")
                                        .arg(legend->geometry().left())
                                        .arg(legend->geometry().top())));
    }
}

void TestWorkspaceWalkthrough::the_colour_scale_is_clear_of_the_legend_the_bar_and_the_field()
{
    // Found by screenshot (2026-10-09): the scale stood at fixed fractions of
    // the viewport, the corner the coordinate legend owns, so in a short
    // viewport the legend covered its lowest labels, and the image was fitted
    // as though the scale were not there. Read back from the scale bar actor
    // and through the renderer's projection, at three window shapes.
    //
    // NEGATIVE CHECKS (2026-10-10): the old fixed placement restored failed on
    // "under the coordinate legend" at 1600 x 700; the fit left blind to the
    // scale failed there too, on "the image runs under the colour scale". The
    // third size is narrower than the scale under ctest (a 78 px viewport), and
    // pins the other rule: hidden only where it cannot fit, with the range
    // still said in words. A legend wider than the viewport, its left edge
    // negative, is pinned in tests/test_view_fit.cpp.
    MainWindow window;
    window.resize(1600, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});
    auto *viewport = window.findChild<ImageViewport *>();
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(12);
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");

    QWidget *bar = fieldExplanationBar(viewport);
    QWidget *legend = nullptr;
    for (QLabel *label : viewport->findChildren<QLabel *>()) {
        if (label->text().contains(QStringLiteral("x right, y down")))
            legend = label->parentWidget() == viewport ? label : label->parentWidget();
    }
    QVERIFY(bar && legend);

    const ImageRecord &record = viewport->record();
    for (const QSize &size : {QSize(1600, 700), QSize(1200, 800), QSize(1000, 1000)}) {
        window.resize(size);
        QTest::qWait(100);
        const QRect scale = viewport->scaleBarOnScreen();
        QVector<QPointF> corners;
        QVERIFY(imageCornersOnScreen(viewport, record.width, record.height, corners));
        const QRectF image(QPointF(std::min(corners[0].x(), corners[2].x()),
                                   std::min(corners[0].y(), corners[1].y())),
                           QPointF(std::max(corners[1].x(), corners[3].x()),
                                   std::max(corners[2].y(), corners[3].y())));
        const QString where = QStringLiteral("at %1 x %2 (viewport %7 x %8): scale "
                                             "(%3, %4) to (%5, %6)")
                                  .arg(size.width()).arg(size.height())
                                  .arg(scale.left()).arg(scale.top())
                                  .arg(scale.right()).arg(scale.bottom())
                                  .arg(viewport->width()).arg(viewport->height());
        if (scale.isEmpty()) {
            // Only where it cannot fit at all, and then the range must still be
            // on screen in words.
            QVERIFY2(viewport->width() < kScaleBarWidth + 2 * kOverlayMargin,
                     qPrintable(where + QStringLiteral(", no scale in a viewport "
                                                       "wide enough for one")));
            QVERIFY2(somethingOnScreenSays(bar, QStringLiteral(" runs from "))
                         || somethingOnScreenSays(bar, QStringLiteral(" at every measured point")),
                     qPrintable(where + QStringLiteral(", no scale and no range "
                                                       "in words either")));
            continue;
        }
        QVERIFY2(viewport->rect().contains(scale),
                 qPrintable(where + QStringLiteral(", not inside the viewport")));
        QVERIFY2(!scale.intersects(legend->geometry()),
                 qPrintable(where + QStringLiteral(", under the coordinate legend")));
        QVERIFY2(!scale.intersects(bar->geometry()),
                 qPrintable(where + QStringLiteral(", under the explanation bar")));
        QVERIFY2(!image.intersects(QRectF(scale)),
                 qPrintable(where + QStringLiteral(", the image runs under the colour "
                                                   "scale (%1, %2) to (%3, %4)")
                                        .arg(image.left()).arg(image.top())
                                        .arg(image.right()).arg(image.bottom())));
    }
}

void TestWorkspaceWalkthrough::the_field_bar_fits_a_narrow_viewport_and_names_the_channel_in_full()
{
    // Found by screenshot (2026-10-09): in a viewport about 330 px wide the
    // bar's first row was wider than the bar and clipped, reading "Showir",
    // "D" and "Arrc". The selector gives way now, eliding its text, and the
    // name it can no longer show in full is on its tooltip and in its list.
    //
    // NEGATIVE CHECKS (2026-10-10): before the change the row overflowed the
    // bar; with the tooltip not kept in step it failed on the comparison.
    // Keeping its full width where there is room was found by screenshot,
    // after a first version elided it at every width; with that version back
    // the case fails on "elided with room to spare".
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});
    auto *viewport = window.findChild<ImageViewport *>();
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(12);
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");

    QWidget *bar = fieldExplanationBar(viewport);
    QVERIFY(bar);
    auto *choice = bar->findChild<QComboBox *>();
    QVERIFY(choice);

    // What the row says it needs must fit a 320 px viewport, and held at that
    // width what is drawn must agree: inside the bar, nothing overlapping,
    // nothing squeezed below its own width. Both, because text size differs
    // between displays -- at this suite's font the row fits with room to
    // spare, and on a display rendering text a quarter larger the same row
    // overlapped itself until the selector's own minimum came down.
    constexpr int kNarrowViewport = 320;
    viewport->setFixedWidth(kNarrowViewport);
    QTest::qWait(150);
    QCOMPARE(viewport->width(), kNarrowViewport);
    const int needed = bar->layout()->minimumSize().width();
    QVERIFY2(needed <= bar->width(),
             qPrintable(QStringLiteral("the bar's controls need %1 px, more than the "
                                       "%2 px a %3 px viewport gives it")
                            .arg(needed).arg(bar->width()).arg(kNarrowViewport)));

    // Every control on the bar, whichever row it sits on: the switches move to
    // a row of their own when the first cannot hold them.
    QList<QWidget *> row;
    for (QWidget *child : bar->findChildren<QWidget *>(Qt::FindDirectChildrenOnly)) {
        if (child->isVisible() && !qobject_cast<QScrollArea *>(child))
            row << child;
    }
    QVERIFY2(row.size() >= 4, "the bar should hold a label, the selector and two switches");
    for (int i = 0; i < row.size(); i++) {
        const QRect a = row[i]->geometry();
        QVERIFY2(bar->rect().contains(a),
                 qPrintable(QStringLiteral("%1 reaches past the bar")
                                .arg(row[i]->metaObject()->className())));
        QVERIFY2(a.width() >= (row[i] == choice ? choice->minimumWidth()
                                                : row[i]->minimumSizeHint().width()),
                 qPrintable(QStringLiteral("%1 squeezed below its own width, clipping it")
                                .arg(row[i]->metaObject()->className())));
        for (int j = i + 1; j < row.size(); j++) {
            QVERIFY2(!a.intersects(row[j]->geometry()),
                     qPrintable(QStringLiteral("%1 and %2 overlap")
                                    .arg(row[i]->metaObject()->className(),
                                         row[j]->metaObject()->className())));
        }
    }

    // The legend is about 200 px wide at its usual size, so it is checked
    // narrower than that, where it used to reach past the left edge.
    viewport->setFixedWidth(180);
    QTest::qWait(150);
    QWidget *legend = nullptr;
    for (QLabel *label : viewport->findChildren<QLabel *>()) {
        if (label->text().contains(QStringLiteral("x right, y down")))
            legend = label->parentWidget();
    }
    QVERIFY(legend);
    QVERIFY2(viewport->rect().contains(legend->geometry()),
             qPrintable(QStringLiteral("the coordinate legend reaches past the viewport, "
                                       "at x %1").arg(legend->geometry().left())));

    viewport->setMinimumWidth(0);
    viewport->setMaximumWidth(QWIDGETSIZE_MAX);

    QCOMPARE(choice->toolTip(), choice->currentText());
    window.resize(1600, 800);
    QTest::qWait(100);
    // With room, the switches stay beside the selector rather than taking a
    // row of their own. Found by putting back a defect that measured the
    // wrong row (2026-10-10): it moved them down at every width, and nothing
    // else here noticed.
    auto *arrows = byVisibleText<QCheckBox>(bar, QStringLiteral("Arrows"));
    QVERIFY(arrows);
    QVERIFY2(arrows->geometry().top() < choice->geometry().bottom()
                 && choice->geometry().top() < arrows->geometry().bottom(),
             qPrintable(QStringLiteral("in a %1 px viewport the switches sit on a row "
                                       "of their own").arg(viewport->width())));
    // Asked of the style, which is what paints the text, rather than of the
    // box's own size hint -- a box that elides everywhere reports a small hint
    // and satisfies it.
    QStyleOptionComboBox option;
    option.initFrom(choice);
    option.editable = false;
    const QRect field = choice->style()->subControlRect(
        QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxEditField, choice);
    const int name = choice->fontMetrics().horizontalAdvance(choice->currentText());
    QVERIFY2(field.width() >= name,
             qPrintable(QStringLiteral("elided with room to spare: %1 px for a name "
                                       "%2 px long, in a %3 px viewport")
                            .arg(field.width()).arg(name).arg(viewport->width())));
}

void TestWorkspaceWalkthrough::glare_in_the_photographs_can_be_seen_and_is_counted_where_it_misleads()
{
    // The glare fixtures carry the same 250 block in both photographs, as
    // glare from the lighting does while the specimen moves under it. Six
    // points at its edge are mostly glare and still solve. The run report
    // counts them and names the map that shows where they are; the map is
    // offered, and when shown it states the count beside the field.
    //
    // Written red first (2026-10-10), on the bar not stating the count. The
    // report line and the offered channel were built before this case and
    // are covered by its first two assertions; with each removed in turn it
    // fails on "does not count" and "is not offered".
    MainWindow window;
    window.resize(1600, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference_glare.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target_glare.tif"))});
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(12);
    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");

    const int mostly = window.lastResult().mostlyClipped;
    QVERIFY2(mostly > 0, "the glare fixture produced no mostly clipped solved point");
    const QString log = logView(&window)->toPlainText();
    const QString name = fieldChannelName(FieldChannel::ClippedShare);
    QVERIFY2(log.contains(QStringLiteral("%1 solved point(s) have more than half").arg(mostly)),
             "the run report does not count the mostly clipped solved points");
    QVERIFY2(log.contains(name), "the run report does not name the map that shows them");

    auto *choice = fieldExplanationBar(viewport)->findChild<QComboBox *>();
    const int index = choice->findText(name);
    QVERIFY2(index >= 0, "the clipped share is not offered as a map");
    choice->setCurrentIndex(index);
    QVERIFY2(somethingOnScreenSays(viewport, QStringLiteral("%1 of the %2 solved points are "
                                                            "more than half clipped")
                                                 .arg(mostly)
                                                 .arg(window.lastResult().converged)),
             qPrintable(QStringLiteral("the bar does not state the count: ")
                        + visibleText(fieldExplanationBar(viewport))));
}

void TestWorkspaceWalkthrough::the_cautions_can_be_marked_over_any_map_and_are_counted_in_view()
{
    // Every caution was already said somewhere, and none of them over the map
    // a reader is actually looking at. One switch beside Arrows marks them all
    // on whatever map is shown and counts them -- over the whole field, or
    // over what is in view once zoomed, and saying which.
    //
    // Written red first (2026-10-10): there was no such switch. NEGATIVE
    // CHECKS: the count taken over the whole field when zoomed failed on "does
    // not say it is of the view"; the marks not recorded failed on the count of
    // marks; the note left on with the switch off failed on the last check.
    // NOT COVERED: refreshing the count when the view is panned by dragging.
    MainWindow window;
    window.resize(1600, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference_glare.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target_glare.tif"))});
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(12);
    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");

    QWidget *bar = fieldExplanationBar(viewport);
    auto *toggle = byVisibleText<QCheckBox>(bar, QStringLiteral("Cautions"));
    QVERIFY2(toggle, "there is no visible switch for marking the cautions");
    QVERIFY2(!toggle->toolTip().isEmpty(), "the switch does not say what it does");
    QVERIFY(viewport->cautionMarksShown().isEmpty());

    toggle->setChecked(true);
    const CautionCount whole = countCautions(window.lastResult());
    QVERIFY2(whole.cautioned > 0, "the glare fixture produced no caution to mark");
    QVERIFY2(somethingOnScreenSays(bar, cautionSummary(whole)),
             qPrintable(QStringLiteral("the bar does not give the whole-field count: ")
                        + visibleText(bar)));
    int pairs = 0;
    for (int n : whole.byCause)
        pairs += n;
    QCOMPARE(viewport->cautionMarksShown().size(), pairs);

    // Over a different map, the same marks: they belong to the points, not to
    // the channel.
    auto *choice = bar->findChild<QComboBox *>();
    choice->setCurrentIndex(choice->findText(fieldChannelName(FieldChannel::DisplacementY)));
    QCOMPARE(viewport->cautionMarksShown().size(), pairs);

    // Zoomed in on the glare, the count is of what is in view, and says so.
    QPointF glare;
    QVERIFY(viewport->widgetPositionForImagePixel(QPointF(175, 60), glare));
    for (int i = 0; i < 6; i++) {
        QWheelEvent wheel(glare, viewport->mapToGlobal(glare), QPoint(), QPoint(0, 120),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(viewport, &wheel);
    }
    QTest::qWait(50);
    QVERIFY2(somethingOnScreenSays(bar, QStringLiteral("In view:")),
             qPrintable(QStringLiteral("zoomed in, the count does not say it is of the "
                                       "view: ") + visibleText(bar)));

    toggle->setChecked(false);
    QVERIFY(viewport->cautionMarksShown().isEmpty());
    QVERIFY2(!somethingOnScreenSays(bar, QStringLiteral("carry no caution")),
             "the count stays on screen with the marks switched off");
}

namespace {

// What a piece of axis text takes on screen, laid flat, in the render
// window's own pixels: VTK's text renderer at the window's DPI, which is what
// draws it.
QSize textExtent(vtkTextProperty *properties, const QString &text, int dpi)
{
    vtkNew<vtkTextProperty> flat;
    flat->ShallowCopy(properties);
    flat->SetOrientation(0.0);
    int box[4] = {0, 0, 0, 0};
    if (text.isEmpty()
        || !vtkTextRenderer::GetInstance()->GetBoundingBox(flat, text.toStdString(), box, dpi))
        return QSize();
    return QSize(box[1] - box[0] + 1, box[3] - box[2] + 1);
}

}  // namespace

void TestWorkspaceWalkthrough::the_plot_s_axis_titles_and_labels_fit_a_short_panel()
{
    // Found by screenshot (2026-10-10): in a short Plot panel the y title read
    // "placement magnitu" and the x title was cut through its middle. The
    // chart's borders were fixed pixel counts while its text is sized from the
    // font and the display's DPI. Checked here against the chart's own plot
    // area, measured with VTK's text renderer at the window's DPI.
    //
    // Written red first (2026-10-10), failing on a 372 px y title along a 177 px
    // axis. NEGATIVE CHECKS: fixed borders were checked and change nothing,
    // because VTK widens the bands for labels and titles itself, which is why
    // the fix is the title alone. The layout measured against the render
    // window's own size, which lags a resize, fails the tall case on a title
    // shortened with room to spare; the note's sentence removed fails on
    // "nothing says so"; no shortening at all fails as this case first did.
    MainWindow window;
    window.resize(1300, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(12);
    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");

    auto *plot = window.findChild<PlotPanel *>();
    auto *view = plot->findChild<QVTKOpenGLNativeWidget *>();
    QVERIFY(plot && view);

    // At two heights: a panel squeezed short, where the full y title cannot
    // fit along the axis, and a taller one where it can and must be shown whole.
    // Then again with the axis text made larger, as a display that scales its
    // fonts does: the borders must follow the text, which fixed ones cannot.
    for (int fontSize : {0, 22}) {
    if (fontSize > 0) {
        for (int axis : {vtkAxis::LEFT, vtkAxis::BOTTOM}) {
            plot->chart()->GetAxis(axis)->GetLabelProperties()->SetFontSize(fontSize);
            plot->chart()->GetAxis(axis)->GetTitleProperties()->SetFontSize(fontSize);
        }
    }
    for (int height : {230, 520}) {
        // The PANEL squeezed, as a short dock squeezes it: the chart gets what
        // the selector and the note leave, and must stay inside the panel.
        plot->setFixedHeight(height);
        QTest::qWait(150);
        view->renderWindow()->Render();

        vtkChartXY *chart = plot->chart();
        const int dpi = view->renderWindow()->GetDPI();
        vtkAxis *left = chart->GetAxis(vtkAxis::LEFT);
        vtkAxis *bottom = chart->GetAxis(vtkAxis::BOTTOM);
        const int *low = chart->GetPoint1();    // plot area, scene pixels, y up
        const int *high = chart->GetPoint2();
        const int plotHeight = high[1] - low[1];
        const QString where = QStringLiteral("at %1 px, font %5 (plot area %2 high, left band "
                                             "%3, bottom band %4)")
                                  .arg(height).arg(plotHeight).arg(low[0]).arg(low[1])
                                  .arg(fontSize);

        QVERIFY2(view->geometry().bottom() < plot->height(),
                 qPrintable(where + QStringLiteral(": the chart runs %1 px past the bottom "
                                                   "of the panel, so its lower edge is cut off")
                                        .arg(view->geometry().bottom() - plot->height() + 1)));

        const QString yTitle = QString::fromStdString(left->GetTitle());
        const QSize yTitleSize = textExtent(left->GetTitleProperties(), yTitle, dpi);
        QVERIFY2(!yTitle.isEmpty(), qPrintable(where + QStringLiteral(": no y title at all")));
        QVERIFY2(yTitleSize.width() <= plotHeight,
                 qPrintable(where + QStringLiteral(": the y title \"%1\" is %2 px long")
                                        .arg(yTitle).arg(yTitleSize.width())));

        const QString xTitle = QString::fromStdString(bottom->GetTitle());
        const int xNeeded = textExtent(bottom->GetLabelProperties(), QStringLiteral("0"), dpi).height()
                            + textExtent(bottom->GetTitleProperties(), xTitle, dpi).height();
        QVERIFY2(xNeeded <= low[1],
                 qPrintable(where + QStringLiteral(": the x labels and title need %1 px")
                                        .arg(xNeeded)));
        // The labels the axis actually drew, widest of them.
        int widestLabel = 0;
        if (vtkStringArray *labels = left->GetTickLabels()) {
            for (vtkIdType i = 0; i < labels->GetNumberOfValues(); i++)
                widestLabel = std::max(widestLabel,
                                       textExtent(left->GetLabelProperties(),
                                                  QString::fromStdString(labels->GetValue(i)),
                                                  dpi).width());
        }
        QVERIFY2(widestLabel > 0, qPrintable(where + QStringLiteral(": the y axis drew no labels")));
        QVERIFY2(yTitleSize.height() + widestLabel <= low[0],
                 qPrintable(where + QStringLiteral(": the y labels and title do not fit left "
                                                   "of the plot")));

        // Shortened, the note says so and names what the axis shows.
        if (yTitle.length() < 6) {
            QVERIFY2(somethingOnScreenSays(plot, QStringLiteral("carries the unit alone")),
                     qPrintable(where + QStringLiteral(": the y title was shortened to \"%1\" "
                                                       "and nothing says so").arg(yTitle)));
        }
        if (height == 520) {
            const Series series = plot->currentSeries();
            if (fontSize == 0)
                QVERIFY2(yTitle.contains(series.quantity),
                         qPrintable(where + QStringLiteral(": with room for it, the y title is "
                                                           "still shortened to \"%1\"").arg(yTitle)));
        }
    }
    }
}

void TestWorkspaceWalkthrough::the_whole_image_can_be_brought_back_into_view_from_the_menu()
{
    // Zooming is one wheel turn; coming back out had no command at all, so a
    // reader who zoomed in to look at a few points had no way to see the
    // whole field again short of reloading the image.
    MainWindow window;
    window.resize(1600, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    auto *viewport = window.findChild<ImageViewport *>();
    const ImageRecord &record = viewport->record();

    QAction *fit = actionLabelled(&window, QStringLiteral("Fit Image to Window"));
    QVERIFY2(fit, "no command brings the whole image back into view");

    // Zoom in the way a reader does, with the wheel over the picture.
    const QPoint middle = viewport->rect().center();
    for (int i = 0; i < 6; i++) {
        QWheelEvent wheel(QPointF(middle), viewport->mapToGlobal(QPointF(middle)),
                          QPoint(), QPoint(0, 120), Qt::NoButton, Qt::NoModifier,
                          Qt::NoScrollPhase, false);
        QApplication::sendEvent(viewport, &wheel);
    }
    QVector<QPointF> corners;
    QVERIFY(imageCornersOnScreen(viewport, record.width, record.height, corners));
    QVERIFY2(corners[0].y() < 0 || corners[0].x() < 0,
             "zooming in did not take the image's corner off screen, so this "
             "case would pass without the command doing anything");

    fit->trigger();
    QVERIFY(imageCornersOnScreen(viewport, record.width, record.height, corners));
    for (const QPointF &corner : corners) {
        QVERIFY2(viewport->rect().adjusted(-1, -1, 1, 1).contains(corner.toPoint()),
                 qPrintable(QStringLiteral("after fitting, an image corner is at "
                                           "(%1, %2), outside the viewport")
                                .arg(corner.x()).arg(corner.y())));
    }
}

void TestWorkspaceWalkthrough::a_measured_field_can_be_shown_as_arrows_pointing_the_way_it_moved()
{
    // Direction is legible from none of the scalar maps. The fixture's target
    // is its reference shifted +3 px in x and not at all in y, so every arrow
    // must point right and not up or down -- a swapped or negated component
    // would show here as arrows pointing anywhere else.
    //
    // NEGATIVE CHECK (2026-10-08), three mutations, each caught: the switch
    // drawing nothing; no redraw on zoom ("left the arrows at every 5 point");
    // the scale note never written. Direction faults are caught one level
    // down, in tests/test_displacement_arrows.cpp.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});
    auto *viewport = window.findChild<ImageViewport *>();
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(4);
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");

    QCheckBox *arrows = nullptr;
    for (QCheckBox *box : viewport->findChildren<QCheckBox *>()) {
        if (box->text().contains(QStringLiteral("Arrows")))
            arrows = box;
    }
    QVERIFY2(arrows && arrows->isVisible(), "the field offers no arrows");
    QVERIFY(viewport->arrowsShown().arrows.isEmpty());
    QTest::mouseClick(arrows, Qt::LeftButton);

    const ArrowLayout shown = viewport->arrowsShown();
    QVERIFY2(!shown.arrows.isEmpty(), "switching arrows on drew none");
    for (const DisplacementArrow &a : shown.arrows) {
        QVERIFY2(a.dx > 0.0 && std::abs(a.dy) < 0.1 * a.dx,
                 qPrintable(QStringLiteral("an arrow at (%1, %2) points (%3, %4) for "
                                           "a shift of +3 px in x")
                                .arg(a.x).arg(a.y).arg(a.dx).arg(a.dy)));
    }
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("times their true length")),
             "the arrows are drawn without saying at what scale");

    // ⚑ The note grows the bar, and the field must still clear it. Found by
    // screenshot: switching arrows on pushed the bar down over the top of the
    // field, the defect the view fit had just removed, one switch along.
    {
        QWidget *bar = fieldExplanationBar(viewport);
        QVector<QPointF> corners;
        QVERIFY(imageCornersOnScreen(viewport, viewport->record().width,
                                     viewport->record().height, corners));
        QVERIFY2(std::min(corners[0].y(), corners[1].y()) >= bar->geometry().bottom(),
                 qPrintable(QStringLiteral("with arrows on, the image's top edge is at "
                                           "%1 px, under the bar reaching %2 px")
                                .arg(std::min(corners[0].y(), corners[1].y()))
                                .arg(bar->geometry().bottom())));
    }

    // Zooming in opens the grid on screen, so more of it can carry arrows.
    QVERIFY2(shown.stride > 1, "the arrows were not thinned at a fitted view, so "
                               "this case cannot see thinning follow the zoom");
    const QPoint middle = viewport->rect().center();
    for (int i = 0; i < 8; i++) {
        QWheelEvent wheel(QPointF(middle), viewport->mapToGlobal(QPointF(middle)),
                          QPoint(), QPoint(0, 120), Qt::NoButton, Qt::NoModifier,
                          Qt::NoScrollPhase, false);
        QApplication::sendEvent(viewport, &wheel);
    }
    QVERIFY2(viewport->arrowsShown().stride < shown.stride,
             qPrintable(QStringLiteral("zooming in left the arrows at every %1 point")
                            .arg(viewport->arrowsShown().stride)));

    QTest::mouseClick(arrows, Qt::LeftButton);
    QVERIFY(viewport->arrowsShown().arrows.isEmpty());
}

void TestWorkspaceWalkthrough::the_strain_channels_say_why_they_are_unavailable()
{
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});

    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(12);

    // Turn strain off through the visible control.
    auto *strainOn = byVisibleText<QCheckBox>(&window, QStringLiteral("Fit strain"));
    QVERIFY2(strainOn, "there is no visible control for whether strain is fitted");
    strainOn->setChecked(false);

    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");

    QVERIFY(!window.lastResult().hasStrain());

    // The strain entries must be unselectable AND accounted for. A control
    // that is merely greyed out cannot say whether it is broken, not yet
    // reached, or not applicable.
    //
    // NEGATIVE CHECK (2026-08-19): with the entries left enabled, this failed
    // on "a strain channel was selectable after a run that fitted no strain".
    auto *choice = viewport->findChild<QComboBox *>();
    QVERIFY(choice);
    const int strainIndex = choice->findText(fieldChannelName(FieldChannel::StrainXX));
    QVERIFY(strainIndex >= 0);
    QVERIFY2(!(choice->model()->flags(choice->model()->index(strainIndex, 0))
               & Qt::ItemIsEnabled),
             "a strain channel was selectable after a run that fitted no strain");
    QVERIFY2(somethingOnScreenSays(viewport, QStringLiteral("Strain was not fitted")),
             "nothing on screen says why the strain channels cannot be picked");
}


void TestWorkspaceWalkthrough::exporting_is_refused_with_a_reason_until_there_is_a_field()
{
    // The menu item existed for weeks and answered "not implemented yet" when
    // clicked, which is the worst of the three possible states: it looks like
    // a capability, behaves like a bug, and teaches the reader to distrust the
    // rest of the menu. Disabled with a stated reason is the honest version.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QAction *exportAction =
        actionLabelled(&window, QStringLiteral("Export Results (.vtu)"));
    QVERIFY2(exportAction, "there is no way to get results out of the application");
    QVERIFY(!exportAction->isEnabled());
    QVERIFY2(exportAction->toolTip().contains(QStringLiteral("correlation"),
                                              Qt::CaseInsensitive),
             "the disabled export does not say what is missing");

    // NEGATIVE CHECK (2026-08-19): this case does NOT catch the export being
    // unbuilt, and it was written believing it did. With the action forced
    // disabled and its tooltip restored to "not implemented yet", it still
    // passed -- because before a run the tooltip takes the "run a correlation
    // first" branch either way. The assertion that has teeth against that
    // state lives in the case below, where a result exists.
}

void TestWorkspaceWalkthrough::a_measured_field_leaves_the_application_and_says_where_it_went()
{
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(12);

    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");

    QAction *exportAction = actionLabelled(&window, QStringLiteral("Export"));
    QVERIFY2(waitForEnabled(exportAction),
             "a measured field still could not be exported");
    QVERIFY2(!exportAction->toolTip().contains(QStringLiteral("not implemented"),
                                               Qt::CaseInsensitive),
             "the export still describes itself as unbuilt");

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("walkthrough.vtu"));
    QVERIFY2(window.exportFieldTo(path), "the export reported failure");
    QVERIFY2(QFile::exists(path), "the export reported success and wrote nothing");
    QVERIFY(QFileInfo(path).size() > 0);

    // Where it went has to be visible afterwards. A file written silently to a
    // path chosen in a dialog that has since closed is a file the user cannot
    // find again.
    auto *log = window.findChild<QPlainTextEdit *>();
    QVERIFY(log);
    QVERIFY2(log->toPlainText().contains(QStringLiteral("walkthrough.vtu")),
             "nothing on screen says where the export went");
}


void TestWorkspaceWalkthrough::an_export_records_the_settings_that_produced_it_not_the_ones_on_screen()
{
    // The Analysis panel keeps taking input after a run finishes, so the
    // settings on screen at export time are not necessarily the ones that
    // measured the field on screen. Reading the panel at export would write a
    // file that states, with full confidence and a SHA-256 beside it, a
    // configuration that never produced anything -- which is worse than
    // omitting provenance, because it is provenance that cannot be doubted by
    // looking.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});

    auto *subsetRadius =
        controlLabelled<QSpinBox>(&window, QStringLiteral("Subset radius"));
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(12);
    subsetRadius->setValue(16);

    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");

    // Change the panel after the run, the way anyone setting up the next one
    // would, and only then export.
    subsetRadius->setValue(31);

    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("provenance.vtu"));
    QVERIFY(window.exportFieldTo(path));

    // Read back through a reader rather than by searching the file's bytes:
    // the writer stores field data in binary, so the provenance is base64 and
    // compressed on disk. A first version of this case grepped the raw text and
    // failed against correct code, which is its own small lesson -- the file is
    // for programs, and the test has to be one.
    const QString stated = provenanceIn(path);

    QVERIFY2(stated.contains(QStringLiteral("subset radius 16 px")),
             "the file does not state the subset radius the field was measured with");
    QVERIFY2(!stated.contains(QStringLiteral("subset radius 31 px")),
             "the file states a subset radius that never measured anything");
}


void TestWorkspaceWalkthrough::the_reliability_of_a_field_is_reachable_and_qualified_on_screen()
{
    // Tenet 9 as something a test can enforce. It is not enough for the numbers
    // to exist: a noise floor shown without the sentence that says what it is
    // NOT will be read as a total error bar by everyone, which is worse than
    // showing nothing, because it looks like due diligence.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(12);

    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");

    // Nobody had to ask for this, and there is no setting to have forgotten.
    const CorrelationResult &result = window.lastResult();
    QCOMPARE(result.noiseFloorMeasured, result.converged);

    // Reachable by name from the screen, like any other channel.
    auto *choice = viewport->findChild<QComboBox *>();
    const int index = choice->findText(fieldChannelName(FieldChannel::NoiseFloor));
    QVERIFY2(index >= 0, "the field's reliability cannot be reached from the screen");
    choice->setCurrentIndex(index);
    QCOMPARE(viewport->fieldChannel(), FieldChannel::NoiseFloor);

    // And qualified where it is shown, not in documentation nobody has open.
    QVERIFY2(somethingOnScreenSays(viewport, QStringLiteral("not a total error bar")),
             "the noise floor is on screen without saying it is not an error bar");
    QVERIFY2(somethingOnScreenSays(viewport, QStringLiteral("Larger is worse")),
             "nothing says which direction of this scale is the bad one");
    QVERIFY2(somethingOnScreenSays(viewport, QStringLiteral("one part in")),
             "the noise floor is not put against the movement it qualifies");
}


// The two fixture images, imported in the WRONG order on purpose: as targets
// they are a two-frame sequence whose frame order is alphabetical, and
// shift_reference sorts before shift_target.
static QStringList outOfOrderFrames()
{
    return {fixture(QStringLiteral("shift_target.tif")),
            fixture(QStringLiteral("shift_reference.tif"))};
}

void TestWorkspaceWalkthrough::targets_are_listed_in_frame_order_not_the_order_they_were_chosen()
{
    // A sequence is a time axis, and the project has to show the order it will
    // actually be measured in. If the list on screen and the order of
    // measurement disagree, every frame is right and the series is nonsense --
    // and there is nothing on screen that could reveal it.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages(outOfOrderFrames());

    QStringList listed;
    for (QTreeWidget *tree : window.findChildren<QTreeWidget *>()) {
        for (int i = 0; i < tree->topLevelItemCount(); i++) {
            QTreeWidgetItem *top = tree->topLevelItem(i);
            if (!top->text(0).startsWith(QStringLiteral("Target")))
                continue;
            for (int c = 0; c < top->childCount(); c++)
                listed << top->child(c)->text(0);
        }
    }

    QCOMPARE(listed.size(), 2);
    QVERIFY2(listed.at(0).startsWith(QStringLiteral("shift_reference")),
             qPrintable(QStringLiteral("the project lists %1 first, but frame "
                                       "order puts shift_reference there")
                            .arg(listed.at(0))));
    QVERIFY2(listed.at(1).startsWith(QStringLiteral("shift_target")),
             qPrintable(listed.at(1)));
}

void TestWorkspaceWalkthrough::every_frame_of_a_sequence_is_measured_and_listed()
{
    // The interface has accepted several targets since the first window and
    // measured exactly one of them. That is the gap this closes.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages(outOfOrderFrames());
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(20);

    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY2(QTest::qWaitFor([&window] { return window.measuredFrames() == 2; }, 180000),
             "the run did not measure both frames within three minutes");
    QVERIFY(viewport->hasField());

    // Frame order, verified by the measurement rather than by the label: frame
    // 0 is the reference against itself and cannot have moved, frame 1 is the
    // +3 px target. Measured in the other order, both numbers land on the
    // wrong frame and nothing else would show it.
    QVERIFY2(qAbs(meanU(window.frameResult(0))) < 0.05,
             "frame 0 should be the reference against itself, which does not move");
    QVERIFY2(qAbs(meanU(window.frameResult(1)) - 3.0) < 0.1,
             "frame 1 should be the +3 px target");

    // ⚑ Wait for the RUN to be finished, not merely for the last frame to have
    // arrived. The frames counter rises as each frame lands; the project line
    // below is written when the sequence ends, so between the two there is a
    // window where two frames are measured and the tree still says "none".
    // Seen as a one-off failure on a loaded machine, 2026-09-08 -- the same
    // lesson waitForEnabled() above was written for, in a case that had not
    // learned it.
    QVERIFY(waitForEnabled(actionLabelled(&window, QStringLiteral("Run Correlation")),
                           30000));

    // And the project says so, with both frames on it rather than one result.
    QVERIFY2(projectLine(&window, QStringLiteral("Results"))
                     .contains(QStringLiteral("2"))
                 || projectLine(&window, QStringLiteral("Displacement"))
                        .contains(QStringLiteral("2")),
             qPrintable(QStringLiteral("the project does not report two frames: %1")
                            .arg(projectLine(&window, QStringLiteral("Results")))));
}

void TestWorkspaceWalkthrough::a_frame_can_be_picked_from_the_project_and_shows_its_own_field()
{
    // A sequence nobody can step through is a sequence that measured itself for
    // nothing. Each frame has to be reachable, and reachable by pointing at it.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages(outOfOrderFrames());
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(20);

    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY(QTest::qWaitFor([&window] { return window.measuredFrames() == 2; }, 180000));

    // Find the frame entries under Results and click the first one, the way a
    // user picks a frame. ⚑ Waited for, not looked for once: the entries are
    // written when the sequence ends, a moment after the second frame is
    // counted, and on a loaded machine (2026-10-10, during a mutation run) the
    // single look found none.
    QTreeWidgetItem *firstFrame = nullptr;
    const auto findFirstFrame = [&window, &firstFrame] {
        for (QTreeWidget *tree : window.findChildren<QTreeWidget *>()) {
            for (int i = 0; i < tree->topLevelItemCount(); i++) {
                QTreeWidgetItem *top = tree->topLevelItem(i);
                if (top->childCount() > 0 && top->text(0).contains(QStringLiteral("frame"),
                                                                   Qt::CaseInsensitive)) {
                    firstFrame = top->child(0);
                }
            }
        }
        return firstFrame != nullptr;
    };
    QVERIFY2(QTest::qWaitFor(findFirstFrame, 10000),
             "no frame of the sequence can be picked from the project");

    firstFrame->treeWidget()->setCurrentItem(firstFrame);

    QVERIFY(viewport->hasField());
    QVERIFY2(qAbs(meanU(window.displayedResult())) < 0.05,
             "picking frame 0 did not put frame 0 on screen");
}

void TestWorkspaceWalkthrough::exporting_a_sequence_writes_one_numbered_file_for_each_frame()
{
    // One file per frame, numbered, because that is what ParaView opens as a
    // time series. A single file holding the last frame would silently discard
    // everything the sequence was run for.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages(outOfOrderFrames());
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(20);

    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY(QTest::qWaitFor([&window] { return window.measuredFrames() == 2; }, 180000));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVERIFY(window.exportFieldTo(dir.filePath(QStringLiteral("run.vtu"))));

    const QStringList written =
        QDir(dir.path()).entryList({QStringLiteral("*.vtu")}, QDir::Files, QDir::Name);
    QCOMPARE(written.size(), 2);
    QVERIFY2(written.at(0).contains(QStringLiteral("_0001.")),
             qPrintable(QStringLiteral("frames are not numbered for a time "
                                       "series: %1").arg(written.join(QLatin1Char(' ')))));

    // Numbered so that they sort into frame order as filenames, which is how
    // ParaView groups them: unpadded, frame 10 would open before frame 2.
    QVERIFY(precedesInSequence(written.at(0), written.at(1)));

    // And each says which frame it is, one-based like the run log beside it.
    for (int i = 0; i < 2; i++) {
        vtkNew<vtkXMLUnstructuredGridReader> reader;
        reader->SetFileName(dir.filePath(written.at(i)).toLocal8Bit().constData());
        reader->Update();
        auto *frame = vtkIntArray::SafeDownCast(
            reader->GetOutput()->GetFieldData()->GetAbstractArray("frame"));
        QVERIFY2(frame, "an exported frame does not say which frame it is");
        QCOMPARE(int(frame->GetValue(0)), i + 1);
    }
}


void TestWorkspaceWalkthrough::re_anchoring_is_offered_off_by_default_and_says_what_it_costs()
{
    // Re-anchoring changes what every later frame is compared against. That is
    // the right answer for a specimen that deforms far, and the wrong one for a
    // specimen that does not - it resets each point's baseline and abandons any
    // point that could not be measured on the frame it happens. So it is
    // offered, defaulted OFF, and explained where it is switched on rather than
    // in documentation nobody has open.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto *reanchor = byVisibleText<QCheckBox>(&window, QStringLiteral("Re-anchor"));
    QVERIFY2(reanchor, "the panel offers no way to re-anchor the reference");
    QVERIFY2(!reanchor->isChecked(),
             "re-anchoring is on by default, which changes every sequence "
             "silently");

    // ⚑ The section is FOLDED to start with, and that is allowed here for one
    // reason: re-anchoring is off, so nothing can happen without unfolding it
    // first, and unfolding is what puts the caution on screen. What a fold may
    // never do is hide behaviour that is already running -- see the second
    // pass, which stays open for exactly that reason. Folded, the header still
    // states what the run will do.
    CollapsibleSection *reference = sectionTitled(&window, QStringLiteral("Reference"));
    QVERIFY2(reference, "the reference settings are in no findable section");
    QVERIFY2(visibleText(reference).contains(QStringLiteral("original reference")),
             qPrintable(QStringLiteral("a folded Reference section does not say "
                                       "what the run does:\n%1")
                            .arg(visibleText(reference))));

    // Opened from its own header, as a reader opens it.
    auto *header = reference->findChild<QToolButton *>();
    QVERIFY(header);
    QTest::mouseClick(header, Qt::LeftButton);
    QVERIFY2(!reference->isCollapsed(), "pressing the header did not open the section");

    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("original reference")),
             "nothing says what the reference is measured against by default");
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("lost")),
             "nothing says that re-anchoring abandons points it cannot measure");

    // The two numbers that decide it are only meaningful while it is on, and
    // must be reachable by the label a reader sees.
    auto *threshold =
        controlLabelled<QDoubleSpinBox>(&window, QStringLiteral("Correlation a point"));
    auto *share =
        controlLabelled<QSpinBox>(&window, QStringLiteral("Share of points"));
    QVERIFY2(threshold && share, "the re-anchor rule has no visible settings");
    QVERIFY2(!threshold->isEnabled() && !share->isEnabled(),
             "the re-anchor settings are live while re-anchoring is off");

    reanchor->setChecked(true);
    QVERIFY2(threshold->isEnabled() && share->isEnabled(),
             "switching re-anchoring on did not enable its own settings");
}

// --- reading one point out of the field ------------------------------------
//
// A field could only be read as colour before this. These cases are written the
// way the rules require: everything they do is something the screen tells them
// to do, and the FIRST case is what licenses the other three -- if the panel did
// not say "move the pointer over the field, click to pin", then hovering and
// clicking would be tribal knowledge and the test would be cheating.
//
// NEGATIVE CHECK (2026-08-31): five breaks, each reverted after. All five
// turned the case named for them red -- the panel omitting its own
// instructions, clicking not pinning, a pinned reading still following the
// pointer, the viewport no longer tracking the pointer, and a position off the
// picture reporting the point nearest the border.
//
// ⚑ That last one did NOT redden at first, and the reason is worth keeping.
// The POI grid is inset from the image edge by one SUBSET RADIUS, while a point
// is read out to one GRID STEP. At the defaults (16 and 5) a position held to
// the border can never reach a measured point, so the inset was doing the work
// and the case was reporting on a guard it never touched. It now sets the two
// controls to 8 and 20, where the guard is the only thing between a pointer
// off the picture and a real measurement attributed to it, and the break goes
// red as it should.

void TestWorkspaceWalkthrough::the_point_panel_says_how_to_read_a_field_before_one_exists()
{
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    const QString said = pointPanelText(&window);
    QVERIFY2(!said.isEmpty(), "there is no point panel on screen at all");

    // Both gestures have to be visible before they are needed. A readout that
    // only appears once you happen to hover is a hidden mode: nothing would
    // ever tell a reader the capability exists.
    QVERIFY2(said.contains(QStringLiteral("pointer"), Qt::CaseInsensitive),
             qPrintable(said));
    QVERIFY2(said.contains(QStringLiteral("click"), Qt::CaseInsensitive),
             qPrintable(said));
    QVERIFY2(said.contains(QStringLiteral("pin"), Qt::CaseInsensitive),
             qPrintable(said));
}

void TestWorkspaceWalkthrough::pointing_at_a_measured_point_reads_out_what_it_measured()
{
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});

    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");

    // Let the window finish arriving before reading it, as the pinned-point
    // case does: the field appears as soon as the frame lands, the panel
    // follows.
    QTest::qWait(300);

    // Ask the result where a measured point IS, and point at that, rather than
    // at the middle of the picture and trusting one to be there. The middle
    // falls between grid nodes as easily as on one, and pointNearestTo answers
    // about the RESULT while the panel answers about the position actually
    // under the pointer -- so the two could disagree while both were right.
    const ImageRecord &record = viewport->record();
    const CorrelationResult &result = window.lastResult();
    const int index = pointNearestTo(result, float(record.width / 2.0),
                                     float(record.height / 2.0));
    QVERIFY2(index >= 0, "no measured point near the middle of the picture");
    const CorrelationPoint &point = result.points[index];
    QVERIFY(point.converged);

    // Click to pin, as the panel says, rather than reading a hover. ⚑ A
    // synthetic pointer move races with the X server's own and the last one
    // wins, which is not something this case is about: it is about whether the
    // panel carries this point's own measurement. Read from a hover, it failed
    // on CI with "no point measured here" while the pointer sat somewhere else
    // entirely. The pinned-point case beside this one already took a click for
    // exactly this reason; this one had not been changed to match.
    const QPoint at = widgetPointForPixel(viewport, double(point.x), double(point.y));
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, at);

    // Waited for rather than slept past, so a slow machine reports the same
    // result as a fast one.
    QVERIFY2(QTest::qWaitFor([&window] {
                 return displacementLine(pointPanelText(&window)).has_value();
             }, 5000),
             qPrintable(QStringLiteral("panel never showed a displacement:\n%1")
                            .arg(pointPanelText(&window))));

    const QString said = pointPanelText(&window);

    // The screen must carry this point's OWN measurement, not a summary and
    // not a placeholder.
    //
    // ⚑ Read as NUMBERS out of the displacement line, not as a substring of
    // the whole panel. The substring form looked strict and was nearly
    // vacuous: on this fixture u is exactly 3 px, so it asserted that the
    // panel contained the character "3" somewhere -- which it does in a
    // coordinate, a noise floor, or a correlation. Negative-checked by making
    // the panel report DOUBLE the displacement: the substring version passed,
    // this version fails and says by how much.
    //
    // Compared numerically rather than against a re-formatted string so the
    // test states the property (the panel carries this point's measurement)
    // without restating how the panel is allowed to format it. The tolerance
    // is the display's own: four significant digits.
    const auto shown = displacementLine(said);
    QVERIFY2(shown.has_value(), qPrintable(said));
    const double tolerance = 1e-3;
    QVERIFY2(qAbs(shown->first - double(point.u))
                 <= tolerance * qMax(1.0, qAbs(double(point.u))),
             qPrintable(QStringLiteral("panel said u = %1, measured u was %2\npanel:\n%3")
                            .arg(shown->first).arg(double(point.u)).arg(said)));
    QVERIFY2(qAbs(shown->second - double(point.v))
                 <= tolerance * qMax(1.0, qAbs(double(point.v))),
             qPrintable(QStringLiteral("panel said v = %1, measured v was %2\npanel:\n%3")
                            .arg(shown->second).arg(double(point.v)).arg(said)));
    QVERIFY2(said.contains(QStringLiteral("Displacement"), Qt::CaseInsensitive),
             qPrintable(said));

    // And the reliability half, which is the thing no colour map could show:
    // a number a reader can put against the displacement beside it.
    QVERIFY2(said.contains(QStringLiteral("Noise floor"), Qt::CaseInsensitive),
             qPrintable(said));
    QVERIFY2(said.contains(fieldChannelNote(FieldChannel::NoiseFloor)),
             qPrintable(said));
}

void TestWorkspaceWalkthrough::a_pinned_point_stays_on_screen_when_the_pointer_moves_away()
{
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});

    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");

    // Let the window finish arriving before reading it. The field appears as
    // soon as the frame lands; the project tree and the status line follow.
    QTest::qWait(300);

    const ImageRecord &record = viewport->record();
    const QPoint at = widgetPointForPixel(viewport, record.width / 2.0,
                                          record.height / 2.0);
    // Click to pin, as the panel says. The reading is taken from the pinned
    // state rather than from a hover beforehand: a synthetic pointer move races
    // with the X server's own, so which of them lands last is not something
    // this case is about. A click is unambiguous.
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, at);
    QTest::qWait(50);
    const QString hovered = pointPanelText(&window);
    QVERIFY2(hovered.contains(QStringLiteral("pinned"), Qt::CaseInsensitive),
             qPrintable(hovered));
    QVERIFY2(hovered.contains(QStringLiteral("Displacement"), Qt::CaseInsensitive),
             qPrintable(hovered));

    // Now leave. Without pinning, a readout that follows the pointer cannot be
    // read and written down at the same time: looking away is what erases it.
    QTest::mouseMove(viewport, QPoint(4, 4));
    QTest::qWait(50);

    const QString afterLeaving = pointPanelText(&window);
    QVERIFY2(afterLeaving.contains(hovered.section(QLatin1Char('\n'), 1, 4)),
             qPrintable(QStringLiteral("pinned readout changed when the pointer "
                                       "left:\nwas:\n%1\nnow:\n%2")
                            .arg(hovered, afterLeaving)));

    // And the way out is stated, not remembered.
    QVERIFY2(afterLeaving.contains(QStringLiteral("release"), Qt::CaseInsensitive)
                 || afterLeaving.contains(QStringLiteral("unpin"), Qt::CaseInsensitive),
             qPrintable(afterLeaving));
}

void TestWorkspaceWalkthrough::pointing_away_from_the_field_says_so_rather_than_going_blank()
{
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});

    // ⚑ These two numbers are the case, not decoration. The grid is inset from
    // the image edge by one SUBSET RADIUS, and a point is read out to a
    // distance of one GRID STEP, so a position held to the border only reaches
    // a measured point when the step is the larger of the two. At the default
    // 16 and 5 it never does, and an earlier version of this case passed
    // against a build with the guard removed: the inset was doing the work, and
    // the case was reporting on a mechanism it never touched.
    controlLabelled<QSpinBox>(&window, QStringLiteral("Subset radius"))->setValue(8);
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(20);

    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");
    QTest::qWait(300);

    // The very corner of the widget, which is off the picture entirely.
    QTest::mouseMove(viewport, QPoint(2, 2));
    QTest::qWait(50);
    QTest::mouseMove(viewport, QPoint(2, 2));
    QTest::qWait(50);

    const QString said = pointPanelText(&window);
    QVERIFY2(!said.trimmed().isEmpty(),
             "the panel emptied itself, which reads as broken software rather "
             "than as an absence of measurement");

    // And it must not report on the point nearest the edge instead. A position
    // off the picture is held to the border everywhere else in this widget,
    // which is right for a region corner and wrong here: it would attribute a
    // real measurement to a place the pointer is not.
    QVERIFY2(said.contains(QStringLiteral("no point measured here")),
             qPrintable(said));
    QVERIFY2(!said.contains(QStringLiteral("Displacement"), Qt::CaseInsensitive),
             qPrintable(said));
}

// --- the field as a table ---------------------------------------------------
//
// NEGATIVE CHECK (2026-08-31): three breaks. Two of them stayed GREEN at first
// and both were real gaps, of the same kind: a case reporting on a mechanism it
// never touched.
//
//   - removing the export from the File menu did not redden anything, because
//     the case looked the action up with findChildren<QAction*>, which finds an
//     action that was constructed and added to nothing. That is exactly a
//     capability no user can reach. menuActionLabelled() now walks the menu bar.
//   - writing the frame number and extension together as "_%1.vtu" meant a
//     sequence exported as tables would write VTK files, and no case noticed,
//     because every sequence export case used the .vtu path. Covered now.
//
// The third (the table export writing a .vtu) reddened immediately, and reddens
// both cases now.

void TestWorkspaceWalkthrough::a_measured_field_can_also_leave_as_a_table_anything_opens()
{
    // The .vtu needs a VTK-aware tool to open at all. A reader checking three
    // numbers should not have to install ParaView, so the same field goes out
    // as a table too -- and the capability has to be VISIBLE, not a matter of
    // typing a different extension into the save dialog and hoping.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(12);

    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");

    // Looked up through the MENU BAR, not among the window's children: an
    // action that exists but sits in no menu is a capability nobody can reach.
    QAction *csv = menuActionLabelled(&window, QStringLiteral(".csv"));
    QVERIFY2(csv, "no menu offers the field as a table");
    QVERIFY2(waitForEnabled(csv),
             "a measured field still could not be exported as a table");
    QVERIFY2(!csv->toolTip().isEmpty(), "the action does not say what it does");

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("walkthrough.csv"));
    QVERIFY2(window.exportFieldCsvTo(path), "the export reported failure");
    QVERIFY2(QFile::exists(path), "the export reported success and wrote nothing");

    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString text = QString::fromUtf8(file.readAll());

    // Unlike the .vtu's, this provenance is greppable -- which is most of why
    // the format is worth having beside it.
    QVERIFY2(text.contains(QStringLiteral("shift_reference.tif")), qPrintable(text.left(600)));
    QVERIFY2(text.contains(QStringLiteral("x_px,y_px")), qPrintable(text.left(600)));

    // And where it went has to be visible afterwards, as with the .vtu.
    auto *log = window.findChild<QPlainTextEdit *>();
    QVERIFY2(log->toPlainText().contains(QStringLiteral("walkthrough.csv")),
             "nothing on screen says where the table went");
}

void TestWorkspaceWalkthrough::a_line_probe_plots_the_map_on_screen_along_the_line_it_was_drawn()
{
    // The other half of what a loading curve gives: a quantity ALONG the
    // specimen at one frame. Driven only by what the screen offers -- the
    // toolbar action, the bar it raises, two clicks -- and checked against the
    // fixture's own answer: the target is the reference shifted +3 px in x and
    // 0 in y, so the profile reads 3 px of magnitude everywhere it reads, and
    // nothing in y.
    //
    // Written red first (2026-10-10): there was no such action.
    MainWindow window;
    window.resize(1300, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});
    auto *viewport = window.findChild<ImageViewport *>();
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(12);
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");

    QAction *probe = actionLabelled(&window, QStringLiteral("Line Probe"));
    QVERIFY2(probe, "there is no visible action for a line probe");
    QVERIFY2(!probe->toolTip().isEmpty(), "the action does not say what it does");
    probe->trigger();
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("START of the line")),
             "placing a probe does not say what to click");

    // Diagonal, so a profile that measured distance along one axis reads short.
    const QVector<QPointF> ends{QPointF(30, 40), QPointF(190, 120)};
    for (const QPointF &end : ends) {
        QPointF at;
        QVERIFY(viewport->widgetPositionForImagePixel(end, at));
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, at.toPoint());
    }
    QVERIFY2(!viewport->isPlacingExtensometer(), "the second click did not finish the probe");

    auto *plot = window.findChild<PlotPanel *>();
    const Series profile = plot->currentSeries();
    QCOMPARE(profile.axis, SeriesAxis::Distance);
    QVERIFY2(profile.name.contains(QStringLiteral("along P")), qPrintable(profile.name));
    QVERIFY2(profile.name.contains(fieldChannelName(FieldChannel::DisplacementMagnitude)),
             qPrintable(QStringLiteral("the profile is not of the map on screen: ") + profile.name));
    QVERIFY2(profile.measuredCount() >= 10, qPrintable(QString::number(profile.measuredCount())));
    QVERIFY(std::abs(profile.points.last().distance - std::hypot(160.0, 80.0)) < 1e-6);
    for (const SeriesPoint &point : profile.points) {
        if (point.measured)
            QVERIFY2(std::abs(point.value - 3.0) < 0.05,
                     qPrintable(QStringLiteral("read %1 px at %2 px along").arg(point.value)
                                    .arg(point.distance)));
    }
    QVERIFY2(somethingOnScreenSays(plot, QStringLiteral("along P")),
             "the plot does not say what it is showing");

    // The ticks on the line are the samples plotted.
    QCOMPARE(viewport->probeSamplesShown(), int(profile.points.size()));

    // It follows the map: switch to v, and the profile is of v.
    auto *choice = fieldExplanationBar(viewport)->findChild<QComboBox *>();
    choice->setCurrentIndex(choice->findText(fieldChannelName(FieldChannel::DisplacementY)));
    const Series moved = plot->currentSeries();
    QVERIFY2(moved.name.contains(fieldChannelName(FieldChannel::DisplacementY)),
             qPrintable(QStringLiteral("the profile did not follow the map: ") + moved.name));
    for (const SeriesPoint &point : moved.points) {
        if (point.measured)
            QVERIFY2(std::abs(point.value) < 0.05, qPrintable(QString::number(point.value)));
    }
}

namespace {

void clickPixels(ImageViewport *viewport, const QVector<QPoint> &pixels)
{
    for (const QPoint &pixel : pixels)
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                          widgetPointForPixel(viewport, pixel.x(), pixel.y()));
}

}  // namespace

void TestWorkspaceWalkthrough::a_region_is_built_from_shapes_added_and_cut_in_order()
{
    // Driven only by what the screen offers: the two drop-down buttons, the bar
    // each shape raises, two clicks for a box. A rectangle added, an ellipse cut
    // out of it, and the run measuring the rectangle around the ellipse and
    // nothing inside it.
    //
    // Written alongside the shapes (2026-10-10), not before them; red first only
    // on its last check, the run report naming the region it measured.
    // NEGATIVE CHECKS (2026-10-10), here and in the two cases below, each red:
    // a cut offered with no region; a box that waits for a third click; shapes
    // numbered from zero in the project; Remove Shape taking the last shape
    // instead of the selected one; a dragged box corner keeping the wrong
    // corner fixed. The engine side is in tests/test_roi_engine_boundary.cpp.
    MainWindow window;
    window.resize(1300, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});
    auto *viewport = window.findChild<ImageViewport *>();

    // Nothing to cut from yet, and the cut says so rather than failing.
    QAction *cutFrom = actionLabelled(&window, QStringLiteral("Cut from Region"));
    QVERIFY(cutFrom);
    QVERIFY(!cutFrom->isEnabled());
    QVERIFY2(cutFrom->toolTip().contains(QStringLiteral("first")), qPrintable(cutFrom->toolTip()));
    QVERIFY(!actionLabelled(&window, QStringLiteral("Cut Ellipse"))->isEnabled());

    actionLabelled(&window, QStringLiteral("Add Rectangle"))->trigger();
    QVERIFY2(somethingOnScreenSays(viewport, QStringLiteral("opposite corner")),
             "drawing a rectangle does not say what to click");
    // Corners given bottom-right first: the box is the same either way.
    clickPixels(viewport, {QPoint(200, 140), QPoint(30, 20)});
    QVERIFY2(!viewport->isDrawingRoi(), "the second corner did not finish the rectangle");
    QCOMPARE(window.roi().shapes.size(), 1);
    QCOMPARE(window.roi().shapes.first().kind, RegionShape::Rectangle);

    QVERIFY(waitForEnabled(cutFrom));
    actionLabelled(&window, QStringLiteral("Cut Ellipse"))->trigger();
    QVERIFY(viewport->isDrawingCut());
    clickPixels(viewport, {QPoint(70, 45), QPoint(160, 115)});
    QCOMPARE(window.roi().shapes.size(), 2);
    QVERIFY(window.roi().shapes.at(1).isCut());

    const QString line = projectLine(&window, QStringLiteral("Region of interest"));
    QVERIFY2(line.contains(QStringLiteral("1. + rectangle")) && line.contains(QStringLiteral("2. - ellipse")),
             qPrintable(line));

    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(8);
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");
    int around = 0;
    for (const CorrelationPoint &point : window.lastResult().points) {
        const double dx = (point.x - 115.0) / 45.0;
        const double dy = (point.y - 80.0) / 35.0;
        QVERIFY2(dx * dx + dy * dy > 1.0,
                 qPrintable(QStringLiteral("a point at (%1, %2) was measured inside the cut")
                                .arg(point.x).arg(point.y)));
        around++;
    }
    QVERIFY2(around > 30, qPrintable(QString::number(around)));
    QVERIFY2(logView(&window)->toPlainText().contains(QStringLiteral("2 shapes, applied in order")),
             "the run report does not describe the region it measured");
}

void TestWorkspaceWalkthrough::a_shape_selected_in_the_project_can_be_taken_away()
{
    MainWindow window;
    window.resize(1300, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    auto *viewport = window.findChild<ImageViewport *>();

    actionLabelled(&window, QStringLiteral("Add Rectangle"))->trigger();
    clickPixels(viewport, {QPoint(30, 20), QPoint(200, 140)});
    QVERIFY(waitForEnabled(actionLabelled(&window, QStringLiteral("Cut Polygon"))));
    actionLabelled(&window, QStringLiteral("Cut Polygon"))->trigger();
    clickPixels(viewport, {QPoint(80, 50), QPoint(150, 50), QPoint(115, 110)});
    byVisibleText<QPushButton>(viewport, QStringLiteral("Close shape"))->click();
    // A third shape after the cut, so the one removed is in the MIDDLE: removing
    // whichever shape is last would otherwise pass for removing the selected one.
    actionLabelled(&window, QStringLiteral("Add Ellipse"))->trigger();
    clickPixels(viewport, {QPoint(150, 100), QPoint(220, 150)});
    QCOMPARE(window.roi().shapes.size(), 3);

    // Nothing selected: the action is there, disabled, and says what it needs.
    QAction *remove = actionLabelled(&window, QStringLiteral("Remove Shape"));
    QVERIFY(remove);
    QVERIFY(!remove->isEnabled());
    QVERIFY2(remove->toolTip().contains(QStringLiteral("Select a shape")), qPrintable(remove->toolTip()));
    // And the project list says where it is.
    QVERIFY(projectLine(&window, QStringLiteral("Region of interest"))
                .contains(QStringLiteral("Remove Shape")));

    // Select the cut in the project list, the way a reader would.
    QTreeWidgetItem *cutLine = nullptr;
    for (QTreeWidget *tree : window.findChildren<QTreeWidget *>()) {
        for (QTreeWidgetItem *item : tree->findItems(QStringLiteral("2. - polygon"),
                                                     Qt::MatchStartsWith | Qt::MatchRecursive))
            cutLine = item;
        if (cutLine)
            tree->setCurrentItem(cutLine);
    }
    QVERIFY2(cutLine, "the cut is not listed in the project");
    QVERIFY(waitForEnabled(remove));
    remove->trigger();

    QCOMPARE(window.roi().shapes.size(), 2);
    QVERIFY2(!window.roi().hasCuts(), "a shape other than the selected cut was removed");
    QCOMPARE(window.roi().shapes.at(1).kind, RegionShape::Ellipse);
    QVERIFY2(logView(&window)->toPlainText().contains(QStringLiteral("Removed shape 2")),
             "removing a shape was not recorded in the log");
}

void TestWorkspaceWalkthrough::dragging_a_rectangle_s_corner_resizes_it_about_the_opposite_one()
{
    MainWindow window;
    window.resize(1300, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    auto *viewport = window.findChild<ImageViewport *>();

    actionLabelled(&window, QStringLiteral("Add Rectangle"))->trigger();
    clickPixels(viewport, {QPoint(60, 50), QPoint(170, 110)});
    QCOMPARE(window.roi().shapes.first().bounds(), QRect(QPoint(60, 50), QPoint(170, 110)));

    // The top-right corner, which is not one of the two corners stored: all
    // four have handles.
    const QPoint from = widgetPointForPixel(viewport, 170, 50);
    const QPoint to = widgetPointForPixel(viewport, 200, 30);
    QTest::mousePress(viewport, Qt::LeftButton, Qt::NoModifier, from);
    QTest::mouseMove(viewport, to);
    QTest::qWait(30);
    QTest::mouseRelease(viewport, Qt::LeftButton, Qt::NoModifier, to);
    QTest::qWait(50);

    const QRect box = window.roi().shapes.first().bounds();
    QVERIFY2(qAbs(box.right() - 200) <= 2 && qAbs(box.top() - 30) <= 2,
             qPrintable(QStringLiteral("the dragged corner landed at %1, %2")
                            .arg(box.right()).arg(box.top())));
    // The bottom-left corner, diagonally across, did not move.
    QCOMPARE(box.left(), 60);
    QCOMPARE(box.bottom(), 110);
    QCOMPARE(window.roi().shapes.first().kind, RegionShape::Rectangle);
}

void TestWorkspaceWalkthrough::exporting_a_sequence_as_tables_numbers_them_and_keeps_the_extension()
{
    // The same numbering rule as the .vtu sequence, in the other format. Found
    // by a negative check: the frame number and the extension were formatted
    // together as "_%1.vtu", so a sequence exported as tables would have
    // written .vtu files, and no case noticed because none exported a sequence
    // as anything but a .vtu.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages(outOfOrderFrames());
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(20);

    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY(QTest::qWaitFor([&window] { return window.measuredFrames() == 2; }, 180000));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVERIFY(window.exportFieldCsvTo(dir.filePath(QStringLiteral("run.csv"))));

    const QStringList written =
        QDir(dir.path()).entryList({QStringLiteral("*.csv")}, QDir::Files, QDir::Name);
    QCOMPARE(written.size(), 2);
    QVERIFY2(written.at(0).contains(QStringLiteral("_0001.")),
             qPrintable(written.join(QLatin1Char(' '))));
    QVERIFY(precedesInSequence(written.at(0), written.at(1)));

    // And nothing of the other format was left in the folder.
    QVERIFY2(QDir(dir.path()).entryList({QStringLiteral("*.vtu")}, QDir::Files).isEmpty(),
             "exporting tables wrote VTK files as well");
}

// Every DataSet of a series file, as "file@timestep".
static QStringList seriesEntries(const QString &path)
{
    QStringList entries;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return entries;
    QXmlStreamReader xml(&file);
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QLatin1String("DataSet")) {
            entries << xml.attributes().value(QLatin1String("file")).toString()
                           + QLatin1Char('@')
                           + xml.attributes().value(QLatin1String("timestep")).toString();
        }
    }
    return entries;
}

// Two targets whose names carry a time, the second before the first in the
// dialog's order. Returned in that order.
static QStringList timedCopies(const QTemporaryDir &dir)
{
    const QStringList copies{dir.filePath(QStringLiteral("creep_90.5s.tif")),
                             dir.filePath(QStringLiteral("creep_7s.tif"))};
    QFile::copy(fixture(QStringLiteral("shift_target.tif")), copies.at(0));
    QFile::copy(fixture(QStringLiteral("shift_reference.tif")), copies.at(1));
    return copies;
}

static void chooseText(QComboBox *box, const QString &text)
{
    box->setCurrentIndex(box->findText(text, Qt::MatchContains));
}

void TestWorkspaceWalkthrough::a_series_exported_without_times_is_numbered_by_frame_and_says_so()
{
    // Frame numbers on an axis a viewer labels "Time" read as seconds, so the
    // log and the file both say what they are.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages(outOfOrderFrames());
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(20);
    QAction *run = actionLabelled(&window, QStringLiteral("Run Correlation"));
    run->trigger();
    QVERIFY(QTest::qWaitFor([&] { return window.measuredFrames() == 2 && run->isEnabled(); },
                            180000));

    QTemporaryDir dir;
    QVERIFY(window.exportFieldTo(dir.filePath(QStringLiteral("run.pvd"))));
    QCOMPARE(seriesEntries(dir.filePath(QStringLiteral("run.pvd"))),
             (QStringList{QStringLiteral("run_0001.vtu@1"), QStringLiteral("run_0002.vtu@2")}));
    const QString said = logView(&window)->toPlainText();
    QVERIFY2(said.contains(QStringLiteral("run.pvd opens them"))
                 && said.contains(QStringLiteral("no frame times were given")),
             qPrintable(said));
}

void TestWorkspaceWalkthrough::times_read_from_the_file_names_reach_the_exported_series()
{
    // Chosen AFTER the run: a time is a fact about an image, not about how it
    // was measured, so it must not cost another correlation.
    QTemporaryDir images;
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages(timedCopies(images));
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(20);
    QAction *run = actionLabelled(&window, QStringLiteral("Run Correlation"));
    run->trigger();
    QVERIFY(QTest::qWaitFor([&] { return window.measuredFrames() == 2 && run->isEnabled(); },
                            180000));

    CollapsibleSection *section = sectionTitled(&window, QStringLiteral("Frame times"));
    QVERIFY2(section && section->isCollapsed(), "frame times do nothing until one is chosen");
    section->setCollapsed(false);
    chooseText(controlLabelled<QComboBox>(&window, QStringLiteral("Time of each frame")),
               QStringLiteral("file names"));
    auto *pattern = controlLabelled<QLineEdit>(&window, QStringLiteral("Pattern in the name"));
    QVERIFY(pattern && pattern->isVisible());
    QCOMPARE(pattern->text(), QStringLiteral("*_{s}s"));

    QTemporaryDir dir;
    QVERIFY(window.exportFieldTo(dir.filePath(QStringLiteral("creep.pvd"))));
    QCOMPARE(seriesEntries(dir.filePath(QStringLiteral("creep.pvd"))),
             (QStringList{QStringLiteral("creep_0001.vtu@7"),
                          QStringLiteral("creep_0002.vtu@90.5")}));

    vtkNew<vtkXMLUnstructuredGridReader> reader;
    reader->SetFileName(
        dir.filePath(QStringLiteral("creep_0002.vtu")).toLocal8Bit().constData());
    reader->Update();
    auto *time = vtkDoubleArray::SafeDownCast(
        reader->GetOutput()->GetFieldData()->GetAbstractArray("frame_time_s"));
    QVERIFY2(time, "an exported frame does not say when it was taken");
    QCOMPARE(time->GetValue(0), 90.5);

    // And a pattern that fits neither: the frames are numbered again, the log
    // says why, and no file claims a time.
    pattern->setText(QStringLiteral("t{s}"));
    QVERIFY(window.exportFieldTo(dir.filePath(QStringLiteral("creep.pvd"))));
    QCOMPARE(seriesEntries(dir.filePath(QStringLiteral("creep.pvd"))),
             (QStringList{QStringLiteral("creep_0001.vtu@1"),
                          QStringLiteral("creep_0002.vtu@2")}));
    QVERIFY(logView(&window)->toPlainText().contains(QStringLiteral("not seconds")));
    vtkNew<vtkXMLUnstructuredGridReader> again;
    again->SetFileName(
        dir.filePath(QStringLiteral("creep_0002.vtu")).toLocal8Bit().constData());
    again->Update();
    QVERIFY(!again->GetOutput()->GetFieldData()->GetAbstractArray("frame_time_s"));
}

void TestWorkspaceWalkthrough::the_frame_times_follow_the_images_and_say_what_is_missing()
{
    QTemporaryDir images;
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    CollapsibleSection *section = sectionTitled(&window, QStringLiteral("Frame times"));
    section->setCollapsed(false);
    const auto says = [section](const QString &text) {
        for (QLabel *label : section->findChildren<QLabel *>()) {
            if (label->isVisible() && label->text().contains(text))
                return true;
        }
        return false;
    };
    QVERIFY(says(QStringLiteral("numbered and carry no time")));

    auto *source = controlLabelled<QComboBox>(&window, QStringLiteral("Time of each frame"));
    chooseText(source, QStringLiteral("frame rate"));
    auto *rate = controlLabelled<QDoubleSpinBox>(&window, QStringLiteral("Frame rate"));
    auto *gap = controlLabelled<QDoubleSpinBox>(&window, QStringLiteral("Time between frames"));
    QVERIFY(rate->isVisible() && !gap->isVisible());
    QVERIFY(says(QStringLiteral("Import target images")));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages(timedCopies(images));
    // Before anything else is touched: importing is what moved the times.
    QVERIFY(says(QStringLiteral("1 s to 2 s")));
    rate->setValue(4.0);
    QVERIFY(says(QStringLiteral("0.25 s to 0.5 s")));

    chooseText(source, QStringLiteral("file names"));
    QVERIFY(says(QStringLiteral("7 s to 90.5 s")));

    chooseText(source, QStringLiteral("Date taken"));
    QVERIFY(says(QStringLiteral("record no date taken")));

    // A new project takes its images away, and what was said about them.
    actionLabelled(&window, QStringLiteral("New Project"))->trigger();
    QVERIFY(says(QStringLiteral("numbered and carry no time")));
}

void TestWorkspaceWalkthrough::the_record_says_when_an_image_was_taken_or_that_it_does_not_say()
{
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    const auto shows = [&window](const QString &text) {
        for (QLabel *label : window.findChildren<QLabel *>()) {
            if (label->text() == text)
                return true;
        }
        return false;
    };
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    QVERIFY(shows(QStringLiteral("not recorded in the file")));
    window.openReferenceImage(fixture(QStringLiteral("taken_a.jpg")));
    QVERIFY(shows(QStringLiteral("2026-03-01 23:59:58.25 (UTC+01:00)")));
}

void TestWorkspaceWalkthrough::a_scale_and_landmarks_are_marked_after_a_run_and_reach_the_file()
{
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(20);
    QAction *run = actionLabelled(&window, QStringLiteral("Run Correlation"));
    run->trigger();
    QVERIFY(QTest::qWaitFor([&] { return window.measuredFrames() == 1 && run->isEnabled(); },
                            180000));

    CollapsibleSection *section = sectionTitled(&window, QStringLiteral("Scale and landmarks"));
    QVERIFY2(section, "the panel offers no scale");
    section->setCollapsed(false);
    auto *length = controlLabelled<QDoubleSpinBox>(&window, QStringLiteral("Real length"));
    QVERIFY2(length && !length->isEnabled(), "a real length can be typed for no length");
    auto *viewport = window.findChild<ImageViewport *>();
    const auto click = [viewport](double x, double y) {
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                          widgetPointForPixel(viewport, x, y));
    };

    // With sessions off the bar asks for a length one KNOWS, and marking it
    // leaves the field measured alone: nothing in it changes.
    actionLabelled(&window, markKnownLengthLabel())->trigger();
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("whose real length you know")));
    click(60, 40);
    click(160, 40);
    QVERIFY2(viewport->hasField(), "marking a scale threw the measurement away");
    QVERIFY(length->isEnabled());
    const QString unused = projectLine(&window, QStringLiteral("Region of interest"));
    QVERIFY2(unused.contains(QStringLiteral("no real length given")), qPrintable(unused));
    const double marked = window.roi().knownLength.length();
    length->setValue(marked * 0.05);
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("1 px is 0.05 mm")));
    QVERIFY(!projectLine(&window, QStringLiteral("Region of interest"))
                 .contains(QStringLiteral("unused")));

    QAction *mark = actionLabelled(&window, QStringLiteral("Mark Landmark"));
    mark->trigger();
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("find on the part")));
    click(50, 90);
    QVERIFY2(!viewport->isPlacingLandmark(), "one click is one landmark");
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("at least two")));
    mark->trigger();
    click(190, 110);
    QVERIFY2(viewport->hasField(), "marking a landmark threw the measurement away");
    auto *table = section->findChild<QTableWidget *>();
    QCOMPARE(table->rowCount(), 2);
    table->item(0, 0)->setText(QStringLiteral("left hole"));
    table->item(0, 1)->setText(QStringLiteral("50.25"));
    // Refused, and put back: a second one of the same name, one off the image.
    table->item(1, 0)->setText(QStringLiteral("Left hole"));
    QCOMPARE(table->item(1, 0)->text(), QStringLiteral("L2"));
    table->item(1, 2)->setText(QStringLiteral("5000"));
    QVERIFY(table->item(1, 2)->text().toDouble() < 160.0);
    QVERIFY(logView(&window)->toPlainText().contains(QStringLiteral("already a landmark named")));

    QTemporaryDir dir;
    const auto exported = [&] {
        const QString path = dir.filePath(QStringLiteral("f.vtu"));
        vtkNew<vtkXMLUnstructuredGridReader> reader;
        if (window.exportFieldTo(path)) {
            reader->SetFileName(path.toLocal8Bit().constData());
            reader->Update();
        }
        return vtkSmartPointer<vtkFieldData>(reader->GetOutput()->GetFieldData());
    };
    const auto data = exported();
    QVERIFY2(data->GetArray("mm_per_px"), "the export carries no scale");
    QVERIFY(std::abs(data->GetArray("mm_per_px")->GetTuple1(0) - 0.05) < 1e-6);
    auto *names = vtkStringArray::SafeDownCast(data->GetAbstractArray("landmark_names"));
    QVERIFY(names && names->GetNumberOfValues() == 2);
    QCOMPARE(names->GetValue(0), std::string("left hole"));
    QCOMPARE(data->GetArray("landmark_px")->GetComponent(0, 0), 50.25);

    // A length marked anew is another length: the millimeters do not carry over.
    actionLabelled(&window, markKnownLengthLabel())->trigger();
    click(60, 60);
    click(90, 60);
    QCOMPARE(length->value(), 0.0);
    QVERIFY(!exported()->GetArray("mm_per_px"));

    table->selectRow(0);
    QAction *remove = actionLabelled(&window, QStringLiteral("Remove Landmark"));
    QVERIFY(remove->isEnabled());
    remove->trigger();
    QCOMPARE(table->rowCount(), 1);
    QCOMPARE(table->item(0, 0)->text(), QStringLiteral("L2"));
}

void TestWorkspaceWalkthrough::the_printed_size_of_code_markers_gives_the_scale()
{
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    CollapsibleSection *section = sectionTitled(&window, QStringLiteral("Scale and landmarks"));
    section->setCollapsed(false);
    auto *side = controlLabelled<QDoubleSpinBox>(&window, QStringLiteral("Or code marker side"));
    QVERIFY2(side && !side->isEnabled(), "a marker's size can be typed with no photograph");
    window.openReferenceImage(fixture(QStringLiteral("marker_reference.tif")));
    QVERIFY(side->isEnabled());

    // A known length first, then the markers: one scale at a time, and said.
    auto *viewport = window.findChild<ImageViewport *>();
    auto *length = controlLabelled<QDoubleSpinBox>(&window, QStringLiteral("Real length"));
    actionLabelled(&window, markKnownLengthLabel())->trigger();
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, widgetPointForPixel(viewport, 90, 80));
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, widgetPointForPixel(viewport, 150, 80));
    length->setValue(7.0);
    side->setValue(6.0);
    QCOMPARE(length->value(), 0.0);
    QVERIFY(logView(&window)->toPlainText().contains(QStringLiteral("not from the known length")));
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("from code markers 3, 7, 11 and 19")));

    // Saved and reopened with the project; a new one starts without.
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("s.svproj"));
    QVERIFY(window.saveProjectTo(path));
    actionLabelled(&window, QStringLiteral("New Project"))->trigger();
    QCOMPARE(side->value(), 0.0);
    QVERIFY(window.openProjectFrom(path));
    QCOMPARE(side->value(), 6.0);
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("from code markers 3, 7, 11 and 19")));

    // On ground they stand on the bench, which may lie at another distance.
    CollapsibleSection *reference = sectionTitled(&window, QStringLiteral("Reference"));
    if (reference->isCollapsed())
        reference->findChild<QToolButton *>()->click();
    byVisibleText<QCheckBox>(&window, separateSessionsLabel())->click();
    actionLabelled(&window, markCodeMarkersLabel())->trigger();
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("Every code marker in the reference image is on ground")));

    // And the length takes the scale back.
    length->setValue(7.0);
    QCOMPARE(side->value(), 0.0);

    // Another picture is another scale.
    side->setValue(6.0);
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    QCOMPARE(side->value(), 0.0);
    side->setValue(6.0);
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("No code marker was read")));
}

void TestWorkspaceWalkthrough::a_mark_is_placed_on_the_reference_and_goes_with_it()
{
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});
    auto *viewport = window.findChild<ImageViewport *>();

    // A target on screen: the tool shows the reference before it takes a click.
    for (QTreeWidget *tree : window.findChildren<QTreeWidget *>()) {
        for (QTreeWidgetItem *item :
             tree->findItems(QStringLiteral("shift_target"), Qt::MatchContains | Qt::MatchRecursive))
            tree->setCurrentItem(item);
    }
    QCOMPARE(viewport->record().fileName, QStringLiteral("shift_target.tif"));
    actionLabelled(&window, QStringLiteral("Mark Landmark"))->trigger();
    QCOMPARE(viewport->record().fileName, QStringLiteral("shift_reference.tif"));
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                      widgetPointForPixel(viewport, 100, 70));
    CollapsibleSection *section = sectionTitled(&window, QStringLiteral("Scale and landmarks"));
    auto *table = section->findChild<QTableWidget *>();
    QCOMPARE(table->rowCount(), 1);

    // Saved and reopened with the project.
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("s.svproj"));
    QVERIFY(window.saveProjectTo(path));
    actionLabelled(&window, QStringLiteral("New Project"))->trigger();
    QCOMPARE(table->rowCount(), 0);
    QVERIFY(window.openProjectFrom(path));
    QCOMPARE(table->rowCount(), 1);

    // The same picture again keeps it; another takes it off, and says so.
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    QCOMPARE(table->rowCount(), 1);
    window.openReferenceImage(fixture(QStringLiteral("shift_target.tif")));
    QCOMPARE(table->rowCount(), 0);
    QVERIFY(logView(&window)->toPlainText().contains(QStringLiteral("they describe that picture")));
}

static double exportedForce(const QString &path, const char *name = "frame_force_N")
{
    vtkNew<vtkXMLUnstructuredGridReader> reader;
    reader->SetFileName(path.toLocal8Bit().constData());
    reader->Update();
    auto *force = reader->GetOutput()->GetFieldData()->GetArray(name);
    return force ? force->GetTuple1(0) : std::nan("");
}

void TestWorkspaceWalkthrough::a_test_record_gives_each_frame_its_force_by_time()
{
    QTemporaryDir copies;
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages(timedCopies(copies));
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(20);
    QAction *run = actionLabelled(&window, QStringLiteral("Run Correlation"));
    run->trigger();
    QVERIFY(QTest::qWaitFor([&] { return window.measuredFrames() == 2 && run->isEnabled(); },
                            180000));

    CollapsibleSection *section = sectionTitled(&window, QStringLiteral("Frame forces"));
    QVERIFY(section);
    section->setCollapsed(false);
    auto *source = controlLabelled<QComboBox>(&window, QStringLiteral("Force on each frame"));
    chooseText(source, QStringLiteral("by time"));
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("Open the test record")));
    QVERIFY(window.openForceRecord(fixture(QStringLiteral("tensense_record/manifest.tsrec"))));
    // The frames have no times yet, and the panel says where to give them.
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("Give them under Frame times")));
    // The route this record cannot serve is listed, greyed, with the reason.
    const int byImage = source->findText(QStringLiteral("by image"), Qt::MatchContains);
    QVERIFY(source->itemText(byImage).contains(QStringLiteral("lists no images")));
    QVERIFY(!(source->model()->flags(source->model()->index(byImage, 0)) & Qt::ItemIsEnabled));

    sectionTitled(&window, QStringLiteral("Frame times"))->setCollapsed(false);
    chooseText(controlLabelled<QComboBox>(&window, QStringLiteral("Time of each frame")),
               QStringLiteral("file names"));
    // 7 s is in the record; 90.5 s is past its end, and gets no force.
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("1 of 2 frames have a force, 5497.8 N")));
    auto *clock = controlLabelled<QDoubleSpinBox>(
        &window, QStringLiteral("Record's clock at frame time 0"));
    QVERIFY(clock && clock->isVisible());
    clock->setValue(-7.0);
    auto *table = section->findChild<QTableWidget *>();
    QCOMPARE(table->item(1, 1)->text(), QStringLiteral("0"));
    QVERIFY(!(table->item(1, 1)->flags() & Qt::ItemIsEditable));
    clock->setValue(3.0);
    // The reference's name fits no pattern, so its force is not known, and is
    // said so rather than read at time zero.
    QCOMPARE(table->item(0, 1)->text(), QString());
    QVERIFY(table->item(0, 0)->text().startsWith(QStringLiteral("Reference: ")));
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("does not take it as zero")));

    QTemporaryDir dir;
    QVERIFY(window.exportFieldTo(dir.filePath(QStringLiteral("r.pvd"))));
    QVERIFY(std::abs(exportedForce(dir.filePath(QStringLiteral("r_0001.vtu"))) - 7854.0) < 0.01);
    QVERIFY(std::isnan(exportedForce(dir.filePath(QStringLiteral("r_0002.vtu")))));
    QVERIFY(logView(&window)->toPlainText().contains(
        QStringLiteral("without a force on every frame")));
}

// The combo box that offers exactly this entry.
static QComboBox *comboOffering(QWidget *inside, const QString &entry)
{
    for (auto *box : inside->findChildren<QComboBox *>()) {
        if (box->findText(entry) >= 0)
            return box;
    }
    return nullptr;
}

// Found on a bare Ubuntu, where the font was DejaVu Sans: the Analysis panel's notes
// lost the ends of their lines.
void TestWorkspaceWalkthrough::with_a_wide_font_no_panel_is_cut_off_at_the_right()
{
    const QFont before = QApplication::font();
    const auto restore = qScopeGuard([&before] { QApplication::setFont(before); });
    QFont wide = before;
    wide.setStretch(125);
    QApplication::setFont(wide);
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    for (const char *title : {"Follow Separate Marks…", "Measure Inside a Specimen…", "Strain from Two Radiographs…", "Calibrate Two Cameras…"})
        actionLabelled(&window, QString::fromUtf8(title))->trigger();
    for (CollapsibleSection *section : window.findChildren<CollapsibleSection *>())
        section->setCollapsed(false);
    QTest::qWait(50);
    int seen = 0;
    for (QScrollArea *area : window.findChildren<QScrollArea *>()) {
        if (!area->isVisible() || !area->widget() || area->horizontalScrollBarPolicy() != Qt::ScrollBarAlwaysOff)
            continue;
        seen++;
        QVERIFY2(area->widget()->width() <= area->viewport()->width(),
                 qPrintable(QStringLiteral("%1 px of %2 in %3").arg(area->widget()->width()).arg(area->viewport()->width())
                                .arg(area->window()->windowTitle())));
    }
    QVERIFY2(seen >= 4, qPrintable(QString::number(seen)));
}

void TestWorkspaceWalkthrough::strain_is_shown_as_a_relief_that_cannot_be_taken_for_a_shape()
{
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QAction *show = actionLabelled(&window, QStringLiteral("Show Strain as a Relief…"));
    QVERIFY(show && !show->isEnabled());
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});
    auto *viewport = window.findChild<ImageViewport *>();
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(12);
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY(QTest::qWaitFor([&] { return viewport->hasField() && show->isEnabled(); }, 120000));

    // On a map of displacement it says what it is for, and draws nothing.
    show->trigger();
    auto *relief = window.findChild<ReliefWindow *>();
    QVERIFY(relief && QTest::qWaitForWindowExposed(relief));
    QVERIFY(relief->relief().isEmpty());
    const auto says = [&](const QString &text) {
        for (auto *label : relief->findChildren<QLabel *>())
            if (label->isVisible() && label->text().contains(text))
                return true;
        return false;
    };
    QVERIFY(says(QStringLiteral("Choose a map of strain in the main window")));
    auto *choice = viewport->findChild<QComboBox *>();
    chooseText(choice, fieldChannelName(FieldChannel::StrainXX));
    QVERIFY(!relief->relief().isEmpty());
    QVERIFY(says(QStringLiteral("NOT the shape")));
    QVERIFY(says(QStringLiteral("Frame 1")));

    // Everything the measured surface is drawn as, this is not.
    vtkRenderer *drawn = relief->renderer();
    QVERIFY(drawn->GetActiveCamera()->GetParallelProjection());
    int lattices = 0;
    vtkActorCollection *actors = drawn->GetActors();
    actors->InitTraversal();
    while (vtkActor *actor = actors->GetNextActor()) {
        // the words are pictures of words, on one tile each
        auto *shape = vtkDataSet::SafeDownCast(actor->GetMapper()->GetInputDataObject(0, 0));
        if (shape && shape->GetNumberOfCells() <= 2)
            continue;
        QVERIFY(!actor->GetTexture());
        QVERIFY(!actor->GetProperty()->GetLighting());
        lattices += actor->GetProperty()->GetRepresentation() == VTK_WIREFRAME;
    }
    QCOMPARE(lattices, 1);
    // and how tall it is drawn stands in the picture itself
    const auto words = [&] {
        vtkActor2DCollection *all = drawn->GetActors2D();
        all->InitTraversal();
        while (vtkActor2D *one = all->GetNextActor2D())
            if (auto *text = vtkTextActor::SafeDownCast(one))
                return QString::fromUtf8(text->GetInput());
        return QString();
    };
    QVERIFY(words().contains(reliefScale(relief->tallness())));
    QVERIFY(words().contains(QStringLiteral("not a shape")));

    // From above it lies as the map does: right is right, and down is down.
    byVisibleText<QPushButton>(relief, QStringLiteral("From Above"))->click();
    const auto onScreen = [&](double x, double y, double z) {
        drawn->SetWorldPoint(x, -y, z, 1);
        drawn->WorldToDisplay();
        const double *p = drawn->GetDisplayPoint();
        return QPointF(p[0], -p[1]);
    };
    const auto &points = window.lastResult().points;
    const auto &from = points.first(), &to = points.last();
    QVERIFY(onScreen(to.x, to.y, 0).x() > onScreen(from.x, from.y, 0).x() + 50);
    QVERIFY(onScreen(to.x, to.y, 0).y() > onScreen(from.x, from.y, 0).y() + 50);
    const QPointF moved = onScreen(from.x, from.y, 100) - onScreen(from.x, from.y, 0);
    QVERIFY(std::hypot(moved.x(), moved.y()) < 0.1);

    // Drawn taller, it says so; another map starts from a fit of its own.
    auto *tall = relief->findChild<QDoubleSpinBox *>();
    const double fits = tall->value();
    tall->setValue(fits / 7);
    QVERIFY2(words().contains(reliefScale(fits / 7)), qPrintable(QStringLiteral("%1: %2").arg(fits).arg(words())));
    chooseText(choice, fieldChannelName(FieldChannel::StrainYY));
    QVERIFY(words().contains(reliefScale(tall->value())));
    QVERIFY(tall->value() != fits / 7);
}

void TestWorkspaceWalkthrough::separate_marks_are_drawn_against_force_and_come_back_with_the_project()
{
    QTemporaryDir dir;
    MarkScene scene;
    for (cv::Point2d at : {cv::Point2d(60, 60), {350, 80}, {90, 250}}) {
        DrawnMark m;
        m.at = at;
        scene.marks.push_back(m);
    }
    const QString reference = saveScene(scene, dir.filePath(QStringLiteral("m0.png")));
    QStringList targets;
    for (int f = 1; f <= 2; f++) {
        MarkScene now = scene;
        now.marks[1].moved = {2.0 * f, 0};
        targets << saveScene(now, dir.filePath(QStringLiteral("m%1.png").arg(f)));
    }
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(reference);
    window.addTargetImages(targets);
    sectionTitled(&window, QStringLiteral("Frame forces"))->setCollapsed(false);
    chooseText(controlLabelled<QComboBox>(&window, QStringLiteral("Force on each frame")), QStringLiteral("Typed"));
    auto *forces = sectionTitled(&window, QStringLiteral("Frame forces"))->findChild<QTableWidget *>();
    forces->item(1, 1)->setText(QStringLiteral("10"));

    actionLabelled(&window, QStringLiteral("Follow Separate Marks…"))->trigger();
    auto *marks = window.findChild<MarksWindow *>();
    QVERIFY(marks && marks->isVisible());
    byVisibleText<QPushButton>(marks, QStringLiteral("Find Dots and Code Markers"))->click();
    QTRY_VERIFY(!marks->isBusy());
    QCOMPARE(marks->marks().size(), qsizetype(3));
    auto *table = marks->findChild<QTableWidget *>();
    for (int row : {0, 1})
        for (int column = 0; column < table->columnCount(); column++)
            table->item(row, column)->setSelected(true);
    byVisibleText<QPushButton>(marks, QStringLiteral("Measure Between Two"))->click();
    byVisibleText<QPushButton>(marks, QStringLiteral("Follow"))->click();
    QTRY_VERIFY(!marks->isBusy());
    QCOMPARE(marks->frames().size(), qsizetype(2));

    // No field has been measured, and the curves are there all the same.
    auto *plot = window.findChild<PlotPanel *>();
    QVERIFY(comboOffering(plot, QStringLiteral("Marks: M1 to M2, Elongation")));
    chooseText(comboOffering(plot, QStringLiteral("Marks: M1 to M2, Elongation")), QStringLiteral("Marks: M1 to M2, Elongation"));
    chooseText(comboOffering(plot, QStringLiteral("Force")), QStringLiteral("Force"));
    const Series one = plot->currentSeries();
    QCOMPARE(one.drawnCount(), 1);
    QCOMPARE(one.points.at(0).force.newtons, 10.0);
    QVERIFY(std::abs(one.points.at(1).value - 4.0) < 0.05);
    // a force typed now reaches the curve that is there
    forces->item(2, 1)->setText(QStringLiteral("20"));
    QCOMPARE(plot->currentSeries().drawnCount(), 2);

    const QString path = dir.filePath(QStringLiteral("s.svproj"));
    QVERIFY(window.saveProjectTo(path));
    actionLabelled(&window, QStringLiteral("New Project"))->trigger();
    QVERIFY(marks->marks().isEmpty());
    QVERIFY(!comboOffering(plot, QStringLiteral("Marks: M1 to M2, Elongation")));
    QVERIFY(window.openProjectFrom(path));
    QCOMPARE(marks->marks().size(), qsizetype(3));
    QCOMPARE(marks->gauges().size(), qsizetype(1));
}

void TestWorkspaceWalkthrough::scans_of_the_inside_are_drawn_against_time_and_come_back_with_the_project()
{
    QTemporaryDir dir;
    const SimulatedMaterial material;
    QStringList files;
    for (int i = 0; i < 3; i++) {
        const Volume v = scan(material, {50, 46, 42}, [i](Place p) { return Place{p[0] - 0.6 * i, p[1], p[2]}; });
        std::vector<cv::Mat> pages;
        for (int z = 0; z < 42; z++) {
            pages.emplace_back(46, 50, CV_32F);
            for (int y = 0; y < 46; y++)
                for (int x = 0; x < 50; x++)
                    pages.back().at<float>(y, x) = v.at(x, y, z);
        }
        files << dir.filePath(QStringLiteral("scan%1.tif").arg(i));
        QVERIFY(cv::imwritemulti(files.last().toStdString(), pages));
    }
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    actionLabelled(&window, QStringLiteral("Measure Inside a Specimen…"))->trigger();
    auto *inside = window.findChild<VolumeWindow *>();
    QVERIFY(inside && inside->isVisible());
    inside->openReference({files.at(0)});
    QTRY_VERIFY(!inside->isBusy());
    inside->addScans(files.mid(1));
    QTRY_VERIFY(!inside->isBusy());
    controlLabelled<QSpinBox>(inside, QStringLiteral("Subset radius"))->setValue(8);
    controlLabelled<QSpinBox>(inside, QStringLiteral("Grid step"))->setValue(9);
    byVisibleText<QPushButton>(inside, QStringLiteral("Measure"))->click();
    QTRY_VERIFY_WITH_TIMEOUT(!inside->isBusy(), 30000);
    QCOMPARE(inside->results().size(), qsizetype(2));

    auto *plot = window.findChild<PlotPanel *>();
    const QString average = QStringLiteral("Inside: Movement along x, average");
    QVERIFY(comboOffering(plot, average));
    chooseText(comboOffering(plot, average), average);
    auto *list = inside->findChild<QTableWidget *>();
    list->item(1, 1)->setText(QStringLiteral("24"));
    list->item(2, 1)->setText(QStringLiteral("48"));
    // typing a time, or looking elsewhere, does not change which curve is drawn
    QCOMPARE(comboOffering(plot, average)->currentText(), average);
    chooseText(comboOffering(plot, QStringLiteral("Time")), QStringLiteral("Time"));
    const Series curve = plot->currentSeries();
    QCOMPARE(curve.drawnCount(), 2);
    QCOMPARE(curve.points.at(1).time.seconds, 172800.0);
    QVERIFY(std::abs(curve.points.at(1).value - 1.2) < 0.03);
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("in 2 of 2 scans")));

    const QString path = dir.filePath(QStringLiteral("s.svproj"));
    QVERIFY(window.saveProjectTo(path));
    actionLabelled(&window, QStringLiteral("New Project"))->trigger();
    QVERIFY(inside->scans().isEmpty());
    QVERIFY(!comboOffering(plot, average));
    QVERIFY(QFile::rename(files.at(2), dir.filePath(QStringLiteral("elsewhere.tif"))));
    QVERIFY(window.openProjectFrom(path));
    QTRY_VERIFY(!inside->isBusy());
    // the scan that is away keeps its place and the time typed for it
    QCOMPARE(inside->scans().size(), qsizetype(2));
    QCOMPARE(inside->scans().at(1).seconds, std::optional(172800.0));
    QCOMPARE(inside->settings().step, 9);
    QVERIFY(logView(&window)->toPlainText().contains(QStringLiteral("not where it was: scan2.tif")));
    byVisibleText<QPushButton>(inside, QStringLiteral("Measure"))->click();
    QTRY_VERIFY_WITH_TIMEOUT(!inside->isBusy(), 30000);
    QVERIFY(inside->results().at(0).solved > 0);
    QVERIFY(!inside->results().at(1).failure.isEmpty());
}

void TestWorkspaceWalkthrough::strain_from_radiographs_is_drawn_against_time_and_comes_back_with_the_project()
{
    namespace rf = radiograph_files;
    QTemporaryDir dir;
    const auto blobs = rf::specimen(4);
    const auto write = [&](const char *name, const std::vector<rf::Shot> &shots) {
        QFile out(dir.filePath(QLatin1String(name)));
        if (!out.open(QIODevice::WriteOnly) || out.write(rf::file(blobs, shots, {})) < 0)
            qFatal("cannot write");
        return out.fileName();
    };
    const Volume v = rf::scanInAir(blobs);
    std::vector<cv::Mat> pages;
    for (int z = 0; z < v.record().z; z++) {
        pages.emplace_back(v.record().y, v.record().x, CV_16U);
        for (int y = 0; y < v.record().y; y++)
            for (int x = 0; x < v.record().x; x++)
                pages.back().at<ushort>(y, x) = cv::saturate_cast<ushort>(v.at(x, y, z));
    }
    const QString tiff = dir.filePath(QStringLiteral("scan.tif"));
    QVERIFY(cv::imwritemulti(tiff.toStdString(), pages));
    const QString own = write("own.txrm", rf::ownShots(QStringLiteral("08/02/2022 18:00:00.000")));
    QStringList visits;
    const QString days[] = {QStringLiteral("08/12/2022 18:00:00.000"), QStringLiteral("09/01/2022 18:00:00.000")};
    for (int i = 0; i < 2; i++)
        visits << write(i ? "second.txrm" : "first.txrm", {{20, rf::stretched(0.004 * (i + 1)), days[i]}, {112, rf::stretched(0.004 * (i + 1)), days[i]}});

    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    actionLabelled(&window, QStringLiteral("Strain from Two Radiographs…"))->trigger();
    auto *shadows = window.findChild<RadiographWindow *>();
    QVERIFY(shadows && shadows->isVisible());
    shadows->openScan({tiff});
    QTRY_VERIFY(!shadows->isBusy());
    shadows->openOwn(own);
    controlLabelled<QDoubleSpinBox>(shadows, QStringLiteral("Voxel size"))->setValue(rf::kVoxelUm);
    shadows->addVisits(visits);
    byVisibleText<QPushButton>(shadows, QStringLiteral("Measure"))->click();
    QTRY_VERIFY_WITH_TIMEOUT(!shadows->isBusy(), 240000);    // a minute under the sanitizers

    auto *plot = window.findChild<PlotPanel *>();
    QComboBox *offered = comboOffering(plot, QStringLiteral("Radiographs: Strain along the specimen"));
    QVERIFY(offered);
    chooseText(offered, QStringLiteral("Radiographs: Strain along the specimen"));
    chooseText(comboOffering(plot, QStringLiteral("Time")), QStringLiteral("Time"));
    const Series curve = plot->currentSeries();
    QCOMPARE(curve.drawnCount(), 2);
    QCOMPARE(curve.points.at(1).time.seconds, 30 * 86400.0);
    QVERIFY(std::abs(curve.points.at(1).value - 0.008) < 2e-4);
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("at 2 of 2 visits")));

    const QString path = dir.filePath(QStringLiteral("s.svproj"));
    QVERIFY(window.saveProjectTo(path));
    actionLabelled(&window, QStringLiteral("New Project"))->trigger();
    QVERIFY(shadows->visits().isEmpty());
    QVERIFY(!comboOffering(plot, QStringLiteral("Radiographs: Strain along the specimen")));
    QVERIFY(QFile::rename(visits.at(0), dir.filePath(QStringLiteral("elsewhere.txrm"))));
    QVERIFY(window.openProjectFrom(path));
    QTRY_VERIFY(!shadows->isBusy());
    QCOMPARE(shadows->visits().size(), qsizetype(2));
    QVERIFY(logView(&window)->toPlainText().contains(QStringLiteral("not where it was: first.txrm")));
    // the visit that is away costs only itself
    byVisibleText<QPushButton>(shadows, QStringLiteral("Measure"))->click();
    QTRY_VERIFY_WITH_TIMEOUT(!shadows->isBusy(), 240000);    // a minute under the sanitizers
    QVERIFY(!shadows->result().visits.at(0).trouble.isEmpty());
    QVERIFY(std::abs(shadows->result().visits.at(1).strain - 0.008) < 2e-4);
}

void TestWorkspaceWalkthrough::a_creep_test_counts_from_the_hung_weight_and_carries_it()
{
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("taken_a.jpg")));
    window.addTargetImages({fixture(QStringLiteral("taken_b.png")),
                            fixture(QStringLiteral("taken_c.tif"))});
    sectionTitled(&window, QStringLiteral("Frame times"))->setCollapsed(false);
    chooseText(controlLabelled<QComboBox>(&window, QStringLiteral("Time of each frame")),
               QStringLiteral("Date taken"));
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("after the reference image")));

    CollapsibleSection *section = sectionTitled(&window, QStringLiteral("Frame forces"));
    section->setCollapsed(false);
    chooseText(controlLabelled<QComboBox>(&window, QStringLiteral("Force on each frame")),
               QStringLiteral("One hung weight"));
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("Give the mass")));
    auto *mass = controlLabelled<QDoubleSpinBox>(&window, QStringLiteral("Hung mass"));
    QVERIFY(mass && mass->isVisible());
    mass->setValue(20.0);
    auto *onReference = byVisibleText<QCheckBox>(&window, QStringLiteral("Already hanging"));
    QVERIFY(onReference && onReference->isVisible());
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("taken at 0 N")));

    auto *fromLoading =
        byVisibleText<QCheckBox>(&window, QStringLiteral("Count from when the load"));
    QVERIFY(fromLoading && fromLoading->isVisible());
    fromLoading->click();
    auto *loaded = controlLabelled<QDateTimeEdit>(&window, QStringLiteral("Load applied at"));
    QVERIFY(loaded && loaded->isVisible());
    // It starts at the reference image, whose time the fixture states.
    QCOMPARE(loaded->text(), QStringLiteral("2026-03-01 23:59:58"));
    QVERIFY(!onReference->isVisible());
    // Between the two frames, taken 2.8 and 5.75 s after the reference.
    loaded->setDateTime(loaded->dateTime().addSecs(4));
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("after the load was applied")));
    auto *table = section->findChild<QTableWidget *>();
    QCOMPARE(table->item(0, 1)->text(), QStringLiteral("0"));
    QCOMPARE(table->item(1, 1)->text(), QStringLiteral("0"));
    QVERIFY(table->item(2, 1)->text().startsWith(QStringLiteral("196")));
}

void TestWorkspaceWalkthrough::forces_are_typed_or_pasted_for_each_frame_and_exported()
{
    QTemporaryDir copies;
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    // Neither frame a copy of the reference: one picture has one force.
    const QStringList frames{copies.filePath(QStringLiteral("creep_90.5s.tif")),
                             copies.filePath(QStringLiteral("creep_7s.tif"))};
    QFile::copy(fixture(QStringLiteral("shift_target.tif")), frames.at(0));
    QFile::copy(fixture(QStringLiteral("shift_target_glare.tif")), frames.at(1));
    window.addTargetImages(frames);
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(20);
    QAction *run = actionLabelled(&window, QStringLiteral("Run Correlation"));
    run->trigger();
    QVERIFY(QTest::qWaitFor([&] { return window.measuredFrames() == 2 && run->isEnabled(); },
                            180000));

    CollapsibleSection *section = sectionTitled(&window, QStringLiteral("Frame forces"));
    section->setCollapsed(false);
    chooseText(controlLabelled<QComboBox>(&window, QStringLiteral("Force on each frame")),
               QStringLiteral("Typed"));
    auto *table = section->findChild<QTableWidget *>();
    QCOMPARE(table->rowCount(), 3);
    QVERIFY(table->item(1, 0)->text().contains(QStringLiteral("creep_7s")));
    table->item(2, 1)->setText(QStringLiteral("2500.5"));
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("1 of 2 frames have a force")));
    table->item(2, 1)->setText(QStringLiteral("lots"));
    QCOMPARE(table->item(2, 1)->text().toDouble(), 2500.5);

    auto *paste = byVisibleText<QPushButton>(&window, QStringLiteral("Paste Forces"));
    QVERIFY(paste && paste->isVisible());
    table->setCurrentCell(2, 1);
    QGuiApplication::clipboard()->setText(QStringLiteral("10\n20\n"));
    paste->click();
    QVERIFY2(logView(&window)->toPlainText().contains(QStringLiteral("Forces not pasted")),
             "a column longer than the frames left was pasted");
    QCOMPARE(table->item(2, 1)->text().toDouble(), 2500.5);
    // With no row picked, a force a frame starts at frame 1, not the reference.
    // Taking the keyboard makes the first row current, and picks nothing.
    table->clearSelection();
    table->setCurrentCell(0, 1, QItemSelectionModel::NoUpdate);
    paste->click();
    QCOMPARE(table->item(1, 1)->text(), QStringLiteral("10"));
    QCOMPARE(table->item(0, 1)->text(), QString());
    table->item(0, 1)->setText(QStringLiteral("5"));
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("reference image was taken at 5 N")));

    QTemporaryDir dir;
    QVERIFY(window.exportFieldTo(dir.filePath(QStringLiteral("t.pvd"))));
    QCOMPARE(exportedForce(dir.filePath(QStringLiteral("t_0001.vtu"))), 10.0);
    QCOMPARE(exportedForce(dir.filePath(QStringLiteral("t_0002.vtu"))), 20.0);
    QCOMPARE(exportedForce(dir.filePath(QStringLiteral("t_0002.vtu")), "reference_force_N"), 5.0);

    // And the curve can be drawn against it, force upright.
    auto *plot = window.findChild<PlotPanel *>();
    auto *against = comboOffering(plot, QStringLiteral("Force"));
    QVERIFY(against && against->isVisible());
    QVERIFY(comboOffering(plot, QStringLiteral("Time (give it in Analysis, Frame times)")));
    chooseText(against, QStringLiteral("Force"));
    QCOMPARE(QString::fromStdString(plot->chart()->GetAxis(vtkAxis::LEFT)->GetTitle()),
             QStringLiteral("Force (N)"));
    QCOMPARE(plot->currentSeries().drawnCount(), 2);
    QCOMPARE(plot->currentSeries().points.last().force.newtons, 20.0);
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("already at 5 N")));
    // However many lines the note wraps to, the chart stays inside the panel.
    // (Red with a plain QLabel for the note, 2026-12-24.)
    // 226 px is the height the panel gets where the fonts are other ones; there it
    // failed, on GitHub's machine, with a chart that refused to go under 140 px.
    plot->parentWidget()->setMaximumWidth(420);
    plot->setMaximumHeight(226);
    QTest::qWait(50);
    auto *view = plot->findChild<QVTKOpenGLNativeWidget *>();
    QVERIFY2(view->geometry().bottom() < plot->height(),
             qPrintable(QStringLiteral("the chart ends at %1 in a panel %2 high")
                            .arg(view->geometry().bottom()).arg(plot->height())));
    // It follows what is typed now, and says what it cannot place.
    table->item(1, 1)->setText(QString());
    QCOMPARE(plot->currentSeries().drawnCount(), 1);
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("1 more have no force")));
    table->item(1, 1)->setText(QStringLiteral("10"));

    // Kept with the project, and gone with it.
    const QString path = dir.filePath(QStringLiteral("s.svproj"));
    QVERIFY(window.saveProjectTo(path));
    actionLabelled(&window, QStringLiteral("New Project"))->trigger();
    QCOMPARE(table->rowCount(), 0);
    QVERIFY(window.openProjectFrom(path));
    QCOMPARE(table->item(2, 1)->text(), QStringLiteral("20"));
    QCOMPARE(table->item(0, 1)->text(), QStringLiteral("5"));
}

// --- approachability -------------------------------------------------------
//
// The rules already forbid a capability that can only be reached by knowing it
// is there. These two cases are the weaker cousin of that: a capability that is
// reachable, and that a first-time reader has no reason to look for.

void TestWorkspaceWalkthrough::the_first_screen_shows_the_whole_path_not_only_its_first_step()
{
    // An empty workspace used to say "No image loaded" and name one menu item.
    // That is enough to take the first step and nothing else: a reader learns
    // the shape of the work only by discovering it a step at a time. The whole
    // path is four steps and it costs nothing to show all four.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto *viewport = window.findChild<ImageViewport *>();
    QVERIFY(viewport);

    QStringList said;
    for (QLabel *label : viewport->findChildren<QLabel *>()) {
        if (label->isVisible())
            said << label->text();
    }
    const QString all = said.join(QLatin1Char('\n'));

    for (const QString &step : {QStringLiteral("reference"), QStringLiteral("target"),
                                QStringLiteral("region"), QStringLiteral("correlation")}) {
        QVERIFY2(all.contains(step, Qt::CaseInsensitive),
                 qPrintable(QStringLiteral("the empty workspace never mentions "
                                           "'%1':\n%2").arg(step, all)));
    }

    // And the first step is offered as something to press, not only described.
    QVERIFY2(byVisibleText<QPushButton>(viewport, QStringLiteral("reference")),
             "the first step is described but cannot be taken from where it is described");
}

void TestWorkspaceWalkthrough::every_tool_has_an_icon_and_says_its_name_under_the_pointer()
{
    // The toolbars show icons alone, so what each does has to be said some other way, and
    // each has to be in the menus by name as well.
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    int actions = 0;
    for (QToolBar *bar : window.findChildren<QToolBar *>()) {
        for (QAction *action : bar->actions()) {
            if (action->isSeparator())
                continue;
            actions++;
            const QString name = QString(action->text()).remove(QLatin1Char('&')).remove(QStringLiteral("…"));
            QVERIFY2(!action->icon().isNull() && !action->icon().pixmap(24, 24).isNull(), qPrintable(name));
            QVERIFY2(!action->toolTip().isEmpty(), qPrintable(name));
            QVERIFY2(menuActionLabelled(&window, name), qPrintable(name + QStringLiteral(" is in no menu")));
        }
    }
    QVERIFY2(actions >= 15, "the toolbars lost actions");
}

void TestWorkspaceWalkthrough::the_usual_keys_do_the_usual_things()
{
    // The same as in GridForge, and shown beside each in the menus.
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    const auto keyOf = [&](const char *name) { return menuActionLabelled(&window, QLatin1String(name))->shortcut(); };
    QCOMPARE(keyOf("New Project"), QKeySequence(QKeySequence::New));
    QCOMPARE(keyOf("Open Project"), QKeySequence(QKeySequence::Open));
    QCOMPARE(keyOf("Save Project"), QKeySequence(QKeySequence::Save));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});
    window.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    QTest::keyClick(&window, Qt::Key_F5);
    QTRY_VERIFY_WITH_TIMEOUT(window.lastResult().converged > 0, 20000);
}

void TestWorkspaceWalkthrough::the_status_bar_says_the_next_step_all_the_way()
{
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    const auto says = [&](const QString &text) {
        // a message of the moment lies over it for a while
        window.statusBar()->clearMessage();
        return somethingOnScreenSays(window.statusBar(), text);
    };
    QVERIFY(says(QStringLiteral("import a reference image")));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    QVERIFY(says(QStringLiteral("import the target images")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});
    QVERIFY(says(QStringLiteral("or run over the whole image")));
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(window.measuredFrames() == 1, 60000);
    QTRY_VERIFY(says(QStringLiteral("Click a point of the map")));
}

// Negative checks, 2026-12-31, each red: a scale over all frames that ignored the others, a set
// range that was never let go or whose excess went untold, and a new map that was not drawn.
void TestWorkspaceWalkthrough::the_colors_and_the_scale_of_a_map_can_be_chosen()
{
    MainWindow window;
    window.resize(1400, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto *viewport = window.findChild<ImageViewport *>();
    const QString examples = QStringLiteral(SURVIEW_EXAMPLES "/synthetic/");
    window.openReferenceImage(examples + QStringLiteral("tension_00.tif"));
    window.addTargetImages({examples + QStringLiteral("tension_01.tif"), examples + QStringLiteral("tension_04.tif")});
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(window.measuredFrames() == 2, 100000);
    QTRY_VERIFY(actionLabelled(&window, QStringLiteral("Run Correlation"))->isEnabled());
    const auto menuOf = [&](const char *name) { return viewport->findChild<QToolButton *>(QLatin1String(name))->menu(); };
    const auto choose = [&](const char *name, const QString &text) {
        for (QAction *action : menuOf(name)->actions())
            if (action->text().contains(text))
                return action->trigger(), true;
        return false;
    };
    const auto save = [&](const QString &name) {
        const QString path = QDir::temp().filePath(name);
        window.savePicture(path);
        const QImage picture(path);
        QFile::remove(path);
        return picture;
    };

    // Another map, another picture; the usual one says it is the usual one.
    const QImage usual = save(QStringLiteral("usual.png"));
    QVERIFY(!usual.isNull());
    QCOMPARE(save(QStringLiteral("again.png")), usual);
    QVERIFY(choose("colorMap", QStringLiteral("viridis")));
    QVERIFY(save(QStringLiteral("viridis.png")) != usual);
    QVERIFY(choose("colorMap", QStringLiteral("the usual")));
    QCOMPARE(save(QStringLiteral("back.png")), usual);

    // Over all frames both are drawn on the scale of the one that moved most.
    double low[2], high[2];
    for (const char *step : {"First Frame", "Last Frame"}) {
        const int i = step[0] == 'L';
        if (QAction *go = actionLabelled(&window, QLatin1String(step)); go->isEnabled())
            go->trigger();
        QVERIFY(viewport->scaleRange(low[i], high[i]));
    }
    QVERIFY2(high[0] < high[1], "the example moves no further in its later frame");
    QVERIFY(choose("scaleRange", QStringLiteral("Over All Frames")));
    actionLabelled(&window, QStringLiteral("First Frame"))->trigger();
    double from = 0, to = 0;
    QVERIFY(viewport->scaleRange(from, to));
    QCOMPARE(to, high[1]);
    QCOMPARE(from, std::min(low[0], low[1]));

    // A range that was set, and what lies beyond it is told.
    QVERIFY(choose("scaleRange", QStringLiteral("Set the Range")));
    QDialog *asked = nullptr;
    QTRY_VERIFY((asked = window.findChild<QDialog *>(QString(), Qt::FindDirectChildrenOnly)) && asked->isVisible());
    controlLabelled<QLineEdit>(asked, QStringLiteral("To"))->setText(QString::number(high[0] / 2));
    byVisibleText<QPushButton>(asked, QStringLiteral("OK"))->click();
    QVERIFY(viewport->scaleRange(from, to));
    QVERIFY(std::abs(to - high[0] / 2) < 1e-6 * high[0]);
    QVERIFY(somethingOnScreenSays(viewport, QStringLiteral("On this scale, yellow is above")));
    QVERIFY(choose("scaleRange", QStringLiteral("Over This Frame")));
    QVERIFY(viewport->scaleRange(from, to));
    QCOMPARE(to, high[0]);
}

void TestWorkspaceWalkthrough::the_shipped_examples_can_be_opened_from_the_menu()
{
    // The examples were in the repository and reachable from nothing. A reader
    // who installs SurView should be able to measure something before going to
    // find speckle images of their own.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QMenu *examples = nullptr;
    for (QAction *top : window.menuBar()->actions()) {
        QMenu *menu = top->menu();
        if (!menu)
            continue;
        for (QAction *action : menu->actions()) {
            if (action->menu() && action->text().contains(QStringLiteral("example"),
                                                          Qt::CaseInsensitive))
                examples = action->menu();
        }
    }
    QVERIFY2(examples, "no menu offers the examples that ship with SurView");

    QList<QAction *> entries;
    for (QAction *action : examples->actions()) {
        if (!action->isSeparator() && action->isEnabled())
            entries << action;
    }
    // Headings are disabled, so this counts openable examples only.
    QVERIFY2(entries.size() >= 5,
             qPrintable(QStringLiteral("only %1 example(s) offered").arg(entries.size())));

    // Each says how many frames it has, so a reader knows whether they are
    // opening a pair or a sequence before they open it.
    for (QAction *action : entries) {
        QVERIFY2(!action->toolTip().isEmpty(), qPrintable(action->text()));
        QVERIFY2(action->toolTip().contains(QStringLiteral("frames")),
                 qPrintable(action->toolTip()));
    }

    // And opening one actually loads it: a reference and at least one target,
    // with the run now possible.
    entries.first()->trigger();
    QVERIFY2(QTest::qWaitFor([&window] { return window.measuredFrames() >= 0
                                                && !window.roi().isValid(); }, 5000),
             "opening an example did nothing");

    QVERIFY2(projectLine(&window, QStringLiteral("Reference image"))
                 .contains(QStringLiteral("none")) == false,
             qPrintable(projectLine(&window, QStringLiteral("Reference image"))));
    QVERIFY2(!projectLine(&window, QStringLiteral("Target images"))
                  .contains(QStringLiteral("none")),
             qPrintable(projectLine(&window, QStringLiteral("Target images"))));
    QVERIFY2(actionLabelled(&window, QStringLiteral("Run Correlation"))->isEnabled(),
             "an opened example still cannot be run");
}

void TestWorkspaceWalkthrough::a_session_saved_and_reopened_is_the_session_that_was_saved()
{
    // New, Open and Save Project sat on the File menu from the first window and
    // reported themselves unimplemented. A control that does nothing is worse
    // than one that is not there: it is a promise the application makes and
    // does not keep.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});
    controlLabelled<QSpinBox>(&window, QStringLiteral("Subset radius"))->setValue(19);
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(13);

    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Add Polygon"))->trigger();
    for (const QPoint &pixel : {QPoint(60, 50), QPoint(170, 50),
                                QPoint(170, 110), QPoint(60, 110)}) {
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                          widgetPointForPixel(viewport, pixel.x(), pixel.y()));
    }
    byVisibleText<QPushButton>(viewport, QStringLiteral("Close shape"))->click();
    const RegionOfInterest saved = window.roi();
    QVERIFY(saved.isValid());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("session.svproj"));
    QVERIFY2(window.saveProjectTo(path), "saving the project reported failure");
    QVERIFY(QFile::exists(path));

    // A new project clears the session, so what comes back afterwards came from
    // the file rather than from what happened to still be on screen.
    QMenu *fileMenu = window.menuBar()->actions().first()->menu();
    QAction *fresh = nullptr;
    for (QAction *action : fileMenu->actions()) {
        if (action->text().contains(QStringLiteral("New Project")))
            fresh = action;
    }
    QVERIFY2(fresh, "there is no New Project");
    fresh->trigger();
    QVERIFY2(!window.roi().isValid(), "a new project kept the old region");
    QVERIFY2(projectLine(&window, QStringLiteral("Reference image"))
                 .contains(QStringLiteral("none")),
             "a new project kept the old reference image");

    QVERIFY2(window.openProjectFrom(path), "opening the project reported failure");

    QCOMPARE(outlineOf(window.roi()), outlineOf(saved));
    QCOMPARE(controlLabelled<QSpinBox>(&window, QStringLiteral("Subset radius"))->value(), 19);
    QCOMPARE(controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->value(), 13);
    QVERIFY2(!projectLine(&window, QStringLiteral("Reference image"))
                  .contains(QStringLiteral("none")),
             "the reopened project has no reference image");
    QVERIFY2(actionLabelled(&window, QStringLiteral("Run Correlation"))->isEnabled(),
             "the reopened session cannot be run");
}

void TestWorkspaceWalkthrough::a_committed_region_can_be_adjusted_without_drawing_it_again()
{
    // A region could only be redrawn from scratch: one corner slightly wrong
    // meant placing every corner again.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));

    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Add Polygon"))->trigger();
    for (const QPoint &pixel : {QPoint(60, 50), QPoint(170, 50),
                                QPoint(170, 110), QPoint(60, 110)}) {
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                          widgetPointForPixel(viewport, pixel.x(), pixel.y()));
    }
    byVisibleText<QPushButton>(viewport, QStringLiteral("Close shape"))->click();
    QCOMPARE(outlineOf(window.roi()).size(), 4);
    QCOMPARE(outlineOf(window.roi()).at(1), QPoint(170, 50));

    // The screen has to say this is possible before a test may do it.
    QVERIFY2(projectLine(&window, QStringLiteral("Region of interest"))
                 .contains(QStringLiteral("drag"), Qt::CaseInsensitive),
             qPrintable(projectLine(&window, QStringLiteral("Region of interest"))));

    // Drag the second corner to a new place.
    const QPoint from = widgetPointForPixel(viewport, 170, 50);
    const QPoint to = widgetPointForPixel(viewport, 190, 40);
    QTest::mousePress(viewport, Qt::LeftButton, Qt::NoModifier, from);
    QTest::mouseMove(viewport, to);
    QTest::qWait(30);
    QTest::mouseRelease(viewport, Qt::LeftButton, Qt::NoModifier, to);
    QTest::qWait(50);

    const RegionOfInterest adjusted = window.roi();
    QCOMPARE(outlineOf(adjusted).size(), 4);
    QVERIFY2(outlineOf(adjusted).at(1) != QPoint(170, 50),
             "the corner did not move");
    QVERIFY2(qAbs(outlineOf(adjusted).at(1).x() - 190) <= 2
                 && qAbs(outlineOf(adjusted).at(1).y() - 40) <= 2,
             qPrintable(QStringLiteral("corner landed at %1,%2")
                            .arg(outlineOf(adjusted).at(1).x())
                            .arg(outlineOf(adjusted).at(1).y())));

    // And the corners nobody touched stayed exactly where they were.
    QCOMPARE(outlineOf(adjusted).at(0), QPoint(60, 50));
    QCOMPARE(outlineOf(adjusted).at(2), QPoint(170, 110));
    QCOMPARE(outlineOf(adjusted).at(3), QPoint(60, 110));
}

void TestWorkspaceWalkthrough::the_second_pass_is_on_screen_and_says_what_it_does_and_costs()
{
    // ⚑ THE ONE FEATURE HERE THAT IS ON BY DEFAULT AND CHANGES THE RESULT.
    // Everything else the panel does happens because somebody asked for it. A
    // user who never opens this group still gets a fuller field than the solver
    // alone would produce, so the group has to be findable, has to say what it
    // does, and has to say what it costs -- otherwise it is exactly the hidden
    // behaviour the "can only use what he sees" rule forbids.
    MainWindow window;
    window.resize(1200, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto *retryBelow = controlLabelled<QDoubleSpinBox>(
        &window, QStringLiteral("Try again below this correlation"));
    auto *fitFrom = controlLabelled<QDoubleSpinBox>(
        &window, QStringLiteral("Fit from points at or above"));
    auto *rounds =
        controlLabelled<QSpinBox>(&window, QStringLiteral("Most rounds to try"));
    QVERIFY2(retryBelow && fitFrom && rounds,
             "the second pass has no controls on the Analysis panel, so a user "
             "cannot see that it runs or change how forgiving it is");

    // It says what it does, in the panel rather than in documentation nobody
    // has open.
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("starting guess")),
             "the panel does not say why a point is worth trying again");
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("rounds")),
             "the panel does not say the pass repeats");

    // And it says what it costs, which is the part nobody expects: that a
    // repaired point is a real measurement, marked, and that a worse answer is
    // never kept.
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("marked as recovered")),
             "the panel does not say a repaired point is marked");
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("better than the one it "
                                                          "replaces")),
             "the panel does not say the pass cannot spoil a point");

    // The neighbourhood is derived rather than typed, so it has to state where
    // its numbers came from -- and restate them when the grid step changes,
    // since that is what they are derived from.
    auto *gridStep = controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"));
    QVERIFY(gridStep);
    gridStep->setValue(3);
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("within 12 px")),
             "the derived neighbourhood is not stated for a 3 px grid step");
    gridStep->setValue(5);
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("within 20 px")),
             "the stated neighbourhood did not follow the grid step it is "
             "derived from, so the panel is describing a run that will not "
             "happen");
}

void TestWorkspaceWalkthrough::scrolling_the_analysis_panel_does_not_change_what_will_be_measured()
{
    // ⚑ FOUND BY SCREENSHOT, NOT BY TEST, 2026-09-02. The Analysis panel is
    // taller than its dock, so reaching the lower groups means scrolling -- and
    // a wheel event over a Qt spin box adjusts the spin box. Scrolling down to
    // READ the panel therefore silently changed the strain subregion radius
    // from 25.0 px to 11.0 px, with nothing on screen to say a setting had
    // moved and no reason for anyone to look.
    //
    // That is the worst shape of defect this application can have: not a wrong
    // answer, but a run quietly conducted under settings nobody chose. It gets
    // worse with every group added to the panel, because every group added
    // makes scrolling more necessary.
    MainWindow window;
    window.resize(1200, 700);   // deliberately short, so the panel must scroll
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto *subsetRadius =
        controlLabelled<QSpinBox>(&window, QStringLiteral("Subset radius"));
    auto *strainRadius =
        controlLabelled<QDoubleSpinBox>(&window, QStringLiteral("Subregion radius"));
    auto *measure =
        controlLabelled<QComboBox>(&window, QStringLiteral("Strain measure"));
    QVERIFY(subsetRadius && strainRadius && measure);

    const int subsetBefore = subsetRadius->value();
    const double strainBefore = strainRadius->value();
    const int measureBefore = measure->currentIndex();

    // A wheel roll over each control, as it arrives while scrolling past.
    for (QWidget *control : {static_cast<QWidget *>(subsetRadius),
                             static_cast<QWidget *>(strainRadius),
                             static_cast<QWidget *>(measure)}) {
        for (int i = 0; i < 5; i++) {
            QWheelEvent wheel(QPointF(control->rect().center()),
                              control->mapToGlobal(control->rect().center()),
                              QPoint(0, -40), QPoint(0, -120),
                              Qt::NoButton, Qt::NoModifier,
                              Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(control, &wheel);
        }
    }

    QVERIFY2(subsetRadius->value() == subsetBefore,
             qPrintable(QStringLiteral("scrolling changed the subset radius "
                                       "from %1 to %2 px")
                            .arg(subsetBefore).arg(subsetRadius->value())));
    QVERIFY2(qFuzzyCompare(strainRadius->value(), strainBefore),
             qPrintable(QStringLiteral("scrolling changed the strain subregion "
                                       "from %1 to %2 px")
                            .arg(strainBefore).arg(strainRadius->value())));
    QVERIFY2(measure->currentIndex() == measureBefore,
             "scrolling changed the strain measure");

    // ...and the controls must still be usable deliberately, or the fix has
    // simply broken them. Clicking in gives focus, and a focused control keeps
    // its wheel.
    strainRadius->setFocus();
    QWheelEvent deliberate(QPointF(strainRadius->rect().center()),
                           strainRadius->mapToGlobal(strainRadius->rect().center()),
                           QPoint(0, -40), QPoint(0, -120),
                           Qt::NoButton, Qt::NoModifier,
                           Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(strainRadius, &deliberate);
    QVERIFY2(!qFuzzyCompare(strainRadius->value(), strainBefore),
             "a control the user has clicked into no longer takes the wheel, "
             "so the fix removed a way of setting it rather than protecting it");
}

void TestWorkspaceWalkthrough::the_repaired_points_can_be_seen_on_the_map_and_counted_beside_it()
{
    // The run report says HOW MANY points the second pass repaired. A reader's
    // next question is WHERE: repaired points clustered along one edge mean a
    // specimen problem, and repaired points scattered evenly mean a settings
    // one. Only a map answers that.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});

    auto *viewport = window.findChild<ImageViewport *>();
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(12);

    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");

    auto *choice = viewport->findChild<QComboBox *>();
    QVERIFY(choice);

    const int index =
        choice->findText(fieldChannelName(FieldChannel::RecoveredOnSecondPass));
    QVERIFY2(index >= 0,
             "the selector does not offer the map of repaired points, so a "
             "reader can be told how many there were but never shown where");
    choice->setCurrentIndex(index);
    QCOMPARE(viewport->fieldChannel(), FieldChannel::RecoveredOnSecondPass);
    QVERIFY(viewport->hasField());

    // ⚑ And a count beside it, because the map alone cannot be read. On a pair
    // this easy almost nothing is repaired, so the map is very nearly uniform
    // -- and a uniform two-colour map is exactly as consistent with "nothing
    // needed repair" as with "the channel is broken". The number settles it,
    // which is the same reasoning as stating a field's range beside its colours.
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("second pass")),
             "the repair map is on screen with no count beside it, so a nearly "
             "uniform map cannot be told from a broken one");
}

void TestWorkspaceWalkthrough::the_plot_panel_says_what_it_is_for_before_a_sequence_exists()
{
    // An empty chart is the least informative thing a panel can show. Before
    // anything has been measured this one has to say what would appear in it
    // and how to make that happen, or a reader meets a blank rectangle with no
    // way to tell whether it is broken, unimplemented, or waiting for them.
    MainWindow window;
    window.resize(1300, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QVERIFY2(window.findChild<PlotPanel *>(),
             "there is no plot panel, so a sequence cannot be read as a curve");
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("against frame")),
             "the empty plot does not say what it would plot");
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("extensometer")),
             "the empty plot does not say an extensometer can be placed, so "
             "the feature exists only for somebody who already knows it does");

    // And the way to place one is on the toolbar, in words, not behind a
    // gesture nobody would guess.
    QVERIFY2(actionLabelled(&window, QStringLiteral("Extensometer")),
             "nothing on the toolbar places an extensometer");
}

void TestWorkspaceWalkthrough::an_extensometer_is_placed_by_clicking_and_plotted_over_the_sequence()
{
    // ⚑ Driven only by what the screen offers: press the toolbar action, read
    // the bar that appears, click the two points it asks for. If any step here
    // needed a coordinate or an order that nothing on screen describes, that
    // would be a UI defect found at the moment this was written.
    MainWindow window;
    window.resize(1300, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});

    auto *viewport = window.findChild<ImageViewport *>();
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(12);

    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");

    // Place the gauge the way the toolbar offers it.
    actionLabelled(&window, QStringLiteral("Extensometer"))->trigger();
    QVERIFY2(viewport->isPlacingExtensometer(),
             "pressing the toolbar action did not enter placement");
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("FIRST point")),
             "placement mode does not say what to click, so the mode is a "
             "dead end for anyone who has not done it before");

    // Two clicks, well inside the picture so both anchors have measured points
    // all around them.
    const QVector<QPointF> anchors{QPointF(40, 60), QPointF(160, 60)};
    for (const QPointF &anchor : anchors) {
        QPointF at;
        QVERIFY2(viewport->widgetPositionForImagePixel(anchor, at),
                 "the anchor does not map onto the widget");
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, at.toPoint());
    }

    QVERIFY2(!viewport->isPlacingExtensometer(),
             "the second click did not finish the gauge, so placement never ends");

    auto *plot = window.findChild<PlotPanel *>();
    QVERIFY(plot);

    // The gauge is on the plot's selector by name, and picking it produces a
    // curve with a reading in it.
    auto *choice = plot->findChild<QComboBox *>();
    QVERIFY2(choice, "the plot panel offers no way to choose what it plots");
    const int index = choice->findText(QStringLiteral("E1"), Qt::MatchContains);
    QVERIFY2(index >= 0,
             qPrintable(QStringLiteral("the placed gauge is not on the plot's "
                                       "selector; it offers: %1")
                            .arg([choice] {
                                QStringList all;
                                for (int i = 0; i < choice->count(); i++)
                                    all << choice->itemText(i);
                                return all.join(QStringLiteral(", "));
                            }())));
    choice->setCurrentIndex(index);

    const Series series = plot->currentSeries();
    QVERIFY2(series.measuredCount() > 0,
             "the gauge read no frame at all, so placing it did nothing");
    QCOMPARE(series.points.size(), 1);   // one target was measured

    // ⚑ And the answer is RIGHT, not merely present. The fixture's target is
    // the reference shifted by a known +3 px in x, which is a rigid translation
    // - so a gauge across it must read a strain of ZERO. A gauge that reported
    // one anchor's displacement instead of the change in distance would read a
    // large strain here, and it would look entirely plausible on a curve.
    QVERIFY2(std::abs(series.points.first().value) < 1e-3,
             qPrintable(QStringLiteral("a rigid 3 px shift read as strain %1")
                            .arg(series.points.first().value)));

    // Whole-field curves are offered alongside, so a sequence can be read
    // without placing anything at all.
    QVERIFY2(choice->findText(QStringLiteral("Mean"), Qt::MatchContains) >= 0,
             "the plot offers no whole-field curve, so reading a sequence "
             "always requires placing a gauge first");
}

void TestWorkspaceWalkthrough::a_hole_can_be_cut_out_of_a_region_from_the_screen()
{
    // ⚑ The specimen this exists for ships with the application: the open-hole
    // tension example has two holes through it, and until now the region could
    // not say "not there" about anything. A point measured in a hole correlates
    // the background against itself and reports that nothing moved, which on a
    // strain map is a cold spot exactly where the stress concentrates.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});

    auto *viewport = window.findChild<ImageViewport *>();
    auto *addHole = actionLabelled(&window, QStringLiteral("Cut Polygon"));
    QVERIFY2(addHole, "nothing on the toolbar cuts a hole out of a region");

    // ⚑ Dead until there is a region to cut it out of, and DISABLED rather than
    // failing when pressed: a control that does nothing when you press it is
    // indistinguishable from a broken one.
    QVERIFY2(!addHole->isEnabled(),
             "Add Hole is offered before any region exists");

    // Draw the outer boundary the way a user does.
    actionLabelled(&window, QStringLiteral("Add Polygon"))->trigger();
    const QVector<QPointF> outer{QPointF(30, 30), QPointF(170, 30),
                                 QPointF(170, 120), QPointF(30, 120)};
    for (const QPointF &corner : outer) {
        QPointF at;
        QVERIFY(viewport->widgetPositionForImagePixel(corner, at));
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, at.toPoint());
    }
    // Finished from the mode bar's own button, as a user does. The bar carries
    // every way out of the mode, which is why the test never needs a shortcut.
    byVisibleText<QPushButton>(viewport, QStringLiteral("Close shape"))->click();
    QVERIFY(window.roi().isValid());
    QVERIFY2(!window.roi().hasCuts(), "a fresh region has no holes");
    QVERIFY2(addHole->isEnabled(), "Add Hole stays dead once a region exists");

    // Now cut a hole out of it, with the same gesture.
    addHole->trigger();
    QVERIFY2(viewport->isDrawingCut(),
             "pressing Add Hole did not enter a drawing mode the user can see");
    const QVector<QPointF> hole{QPointF(80, 60), QPointF(120, 60),
                                QPointF(120, 90), QPointF(80, 90)};
    for (const QPointF &corner : hole) {
        QPointF at;
        QVERIFY(viewport->widgetPositionForImagePixel(corner, at));
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, at.toPoint());
    }
    byVisibleText<QPushButton>(viewport, QStringLiteral("Close shape"))->click();

    QVERIFY2(window.roi().hasCuts(), "the ring did not become a hole");
    QCOMPARE(outlineOf(window.roi()).size(), 4);   // the outer boundary is untouched

    // ⚑ A SECOND hole, because a specimen usually has more than one -- and
    // because the moment BEFORE its first corner is placed once corrupted VTK's
    // memory outright. With a hole already committed and none of the new ring
    // placed yet, moving the pointer drew a rubber band from corner "-1", and
    // the next render aborted the process with "double free or corruption".
    //
    // Found by driving the real application, not here: QTest::mouseClick jumps
    // straight to the press, so the suite never generated the pointer motion
    // that triggers it. The move below is what this case adds.
    //
    // NEGATIVE CHECK: with the `placed >= 1` guard removed this case does not
    // fail cleanly, it HANGS -- a corrupted heap does not abort on a schedule.
    // Worth knowing, because in CI that reads as a stuck runner rather than as
    // a defect.
    addHole->trigger();
    QVERIFY(viewport->isDrawingCut());
    {
        QPointF over;
        QVERIFY(viewport->widgetPositionForImagePixel(QPointF(70, 100), over));
        QTest::mouseMove(viewport, over.toPoint());
        QCoreApplication::processEvents();
    }
    const QVector<QPointF> second{QPointF(60, 95), QPointF(90, 95),
                                  QPointF(90, 110), QPointF(60, 110)};
    for (const QPointF &corner : second) {
        QPointF at;
        QVERIFY(viewport->widgetPositionForImagePixel(corner, at));
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, at.toPoint());
    }
    byVisibleText<QPushButton>(viewport, QStringLiteral("Close shape"))->click();
    QCOMPARE(std::count_if(window.roi().shapes.begin(), window.roi().shapes.end(),
                           [](const RegionShape &shape) { return shape.isCut(); }),
             2);
    QVERIFY(!regionContains(window.roi(), 75, 100));

    // And the hole excludes: a point in it is outside the region, a point
    // beside it is not.
    QVERIFY(!regionContains(window.roi(), 100, 75));
    QVERIFY(regionContains(window.roi(), 50, 75));

    // Measure, and the run must actually place no point inside the hole.
    //
    // ⚑ A coarse grid on purpose. This case asks whether the ENGINE honours the
    // holes, not how dense a field can be, and the pre-commit hook builds
    // without optimisation -- at a fine step this one case took the hook from
    // two minutes to longer than anybody will wait, which is how a suite trains
    // its own authors to pass --no-verify. The hole is 40 by 30 px, so a 20 px
    // step still puts points in it if nothing excludes them.
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(20);
    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");

    for (const CorrelationPoint &point : window.lastResult().points) {
        QVERIFY2(!(point.x > 80 && point.x < 120 && point.y > 60 && point.y < 90),
                 qPrintable(QStringLiteral("a point was measured at (%1, %2), "
                                           "inside the hole")
                                .arg(double(point.x)).arg(double(point.y))));
    }
    QVERIFY2(window.lastResult().total() > 0, "and points were measured elsewhere");
}

void TestWorkspaceWalkthrough::the_viewport_says_which_way_its_axes_run()
{
    // ⚑ The convention every number in the application is expressed in, and
    // the one a reader is likeliest to assume wrongly, because every graph
    // they have ever met counts y upward and images count it down. CLAUDE.md
    // explains why it had to be pinned down and the manual has a chapter on
    // it; both are prose somebody has to go and find. This is the same fact
    // beside the picture it describes.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    // Nothing to orient before an image exists, and a convention with nothing
    // to apply it to would be trivia sitting on an empty workspace.
    QVERIFY2(!somethingOnScreenSays(&window, QStringLiteral("y down")),
             "the frame legend is shown before there is any picture to orient");

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));

    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("y down")),
             "nothing on screen says which way y runs once an image is shown");
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("x right")),
             "nothing on screen says which way x runs");
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("top-left")),
             "nothing on screen says where the origin sits, and two directions "
             "without an origin still leave a point unplaceable");

    // ⚑ And it must not be drawn over the picture it describes. The legend is
    // an overlay, and every overlay in this viewport has at some point grown
    // over the specimen it was explaining - the field bar and the region bar
    // both did, and both were found by looking rather than by a test.
    auto *viewport = window.findChild<ImageViewport *>();
    QVERIFY(viewport);
    for (QFrame *frame : viewport->findChildren<QFrame *>()) {
        if (!frame->isVisible() || frame->height() == 0)
            continue;
        QVERIFY2(frame->height() < viewport->height() / 3,
                 qPrintable(QStringLiteral("an overlay is %1 px tall in a %2 px "
                                           "viewport, which is eating the picture")
                                .arg(frame->height()).arg(viewport->height())));
    }
}


void TestWorkspaceWalkthrough::the_comparison_with_a_known_answer_says_why_it_is_unavailable_before_a_run()
{
    // ⚑ Visible before it is usable, and explaining itself while it is not. A
    // capability that appears only once its preconditions happen to be met is
    // one nobody can find on purpose -- the rule this suite is written under.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QAction *compare = menuActionLabelled(&window, QStringLiteral("known answer"));
    QVERIFY2(compare, "no menu offers a comparison with the known answer");
    QVERIFY(!compare->isEnabled());
    QVERIFY2(compare->toolTip().contains(QStringLiteral("correlation"),
                                         Qt::CaseInsensitive),
             qPrintable(compare->toolTip()));
}

void TestWorkspaceWalkthrough::an_example_that_states_its_own_answer_is_measured_against_it_on_screen()
{
    // The claim this screen exists to make: what SurView measured, the answer
    // the example states, and the difference between them, all visible at once.
    MainWindow window;
    window.resize(1400, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QAction *translation = exampleNamed(&window, QStringLiteral("Translation"));
    QVERIFY2(translation, "the synthetic translation example is not on the menu");
    translation->trigger();

    // Coarse, from the control on screen: this case is about the comparison,
    // not about how dense a field can be.
    auto *gridStep = controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"));
    QVERIFY(gridStep);
    gridStep->setValue(20);

    QAction *run = actionLabelled(&window, QStringLiteral("Run Correlation"));
    QVERIFY(waitForEnabled(run));
    run->trigger();

    QAction *compare = menuActionLabelled(&window, QStringLiteral("known answer"));
    QVERIFY(compare);
    QVERIFY2(waitForEnabled(compare, 120000),
             qPrintable(QStringLiteral("the comparison stayed unavailable: %1")
                            .arg(compare->toolTip())));
    compare->trigger();

    auto *comparison = window.findChild<ComparisonWindow *>();
    QVERIFY2(comparison, "nothing opened");
    QVERIFY(QTest::qWaitForWindowExposed(comparison));

    const QString said = visibleText(comparison);

    // It names the frame it is comparing, so a reader knows which answer this
    // is. Without that the screen is three pictures of an unnamed experiment.
    QVERIFY2(said.contains(QStringLiteral("translation_0")), qPrintable(said));

    // All three panels are labelled, including the one whose meaning is least
    // guessable.
    QVERIFY2(said.contains(QStringLiteral("Measured minus stated")), qPrintable(said));
    QVERIFY2(said.contains(QStringLiteral("Stated by the example")), qPrintable(said));

    // ⚑ And it says why the stated answer is exact, in the example's own words.
    // Without that sentence a reader has no reason to read the third panel as
    // an ERROR rather than as a disagreement between two estimates.
    QVERIFY2(said.contains(QStringLiteral("resampled")), qPrintable(said));

    // The comparison the screen made, asserted as a measurement rather than as
    // text: this example is a rigid sub-pixel translation, and SurView measures
    // it to well inside a tenth of a pixel.
    const AccuracyReport report = comparison->report();
    QVERIFY2(report.valid, "the screen compared nothing");
    QVERIFY2(report.compared > 100,
             qPrintable(QStringLiteral("only %1 points compared").arg(report.compared)));
    QVERIFY2(report.worstAbsolute < 0.1,
             qPrintable(QStringLiteral("worst point %1 px from the stated answer")
                            .arg(report.worstAbsolute)));

    // The counts reach the screen too, not only the pictures.
    QVERIFY2(said.contains(QString::number(report.compared)), qPrintable(said));
}

void TestWorkspaceWalkthrough::a_dataset_that_states_no_answer_says_so_rather_than_offering_a_comparison()
{
    // ⚑ The real examples are photographs of real specimens, and nothing states
    // what they did. Offered a comparison anyway, against a default answer of no
    // deformation, the screen would report the specimen's entire movement as the
    // instrument's error -- a confident, plausible, completely wrong verdict.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});

    QAction *run = actionLabelled(&window, QStringLiteral("Run Correlation"));
    QVERIFY(waitForEnabled(run));
    run->trigger();

    QAction *exportAction = actionLabelled(&window, QStringLiteral("Export Results (.vtu)"));
    QVERIFY(waitForEnabled(exportAction, 120000));

    QAction *compare = menuActionLabelled(&window, QStringLiteral("known answer"));
    QVERIFY(compare);
    QVERIFY2(!compare->isEnabled(),
             "a comparison was offered against data that states no answer");
    QVERIFY2(compare->toolTip().contains(QStringLiteral("states no answer"),
                                         Qt::CaseInsensitive)
                 || compare->toolTip().contains(QStringLiteral("no stated answer"),
                                                Qt::CaseInsensitive),
             qPrintable(compare->toolTip()));
}


void TestWorkspaceWalkthrough::the_subset_can_be_seen_at_its_real_size_before_any_run()
{
    // ⚑ BEFORE a run, which is the whole point: the question it answers -- is
    // this square big enough to hold distinct pattern -- has to be answerable
    // while the settings are being chosen, not after a correlation has been sat
    // through.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("speckle_patch.tif")));

    auto *viewport = window.findChild<ImageViewport *>();
    QVERIFY(viewport);
    QVERIFY2(!viewport->settingsPreview().valid,
             "the subset was drawn before anything asked for it");

    // Found the way a reader finds it: by the words on the switch.
    auto *show = byVisibleText<QCheckBox>(&window, QStringLiteral("Show the subset"));
    QVERIFY2(show, "nothing on the panel offers to show the subset");
    QVERIFY(!show->isChecked());
    QVERIFY(!show->toolTip().isEmpty());

    show->setChecked(true);

    const SubsetOverlay drawn = viewport->settingsPreview();
    QVERIFY2(drawn.valid, "the switch was turned on and nothing was drawn");

    // The square is the subset the engine will correlate: 2r + 1 px across.
    auto *radius = controlLabelled<QSpinBox>(&window, QStringLiteral("Subset radius"));
    QVERIFY(radius);
    QCOMPARE(drawn.subsetRadius, radius->value());
    QCOMPARE(drawn.subsetSide(), 2.0 * radius->value() + 1.0);
}

void TestWorkspaceWalkthrough::the_drawn_subset_follows_the_radius_that_will_be_measured()
{
    // A preview that kept the size it was switched on at would be the most
    // misleading thing on the screen: it would show one subset while the run
    // measured another, and look right doing it.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("speckle_patch.tif")));

    auto *viewport = window.findChild<ImageViewport *>();
    auto *show = byVisibleText<QCheckBox>(&window, QStringLiteral("Show the subset"));
    auto *radius = controlLabelled<QSpinBox>(&window, QStringLiteral("Subset radius"));
    QVERIFY(viewport && show && radius);

    show->setChecked(true);
    radius->setValue(9);
    QCOMPARE(viewport->settingsPreview().subsetRadius, 9);
    QCOMPARE(viewport->settingsPreview().subsetSide(), 19.0);

    radius->setValue(24);
    QCOMPARE(viewport->settingsPreview().subsetRadius, 24);
}

void TestWorkspaceWalkthrough::the_points_drawn_in_the_subregion_are_the_ones_the_panel_counts()
{
    // ⚑ THE CASE THIS FEATURE MOST NEEDS. The panel states how many points the
    // strain fit has in words and the image draws them as dots, so the same
    // fact is now on screen twice. Two statements of one number that can
    // disagree are worse than one, because a reader has no way to tell which is
    // lying.
    MainWindow window;
    window.resize(1200, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("speckle_patch.tif")));

    auto *viewport = window.findChild<ImageViewport *>();
    auto *show = byVisibleText<QCheckBox>(&window, QStringLiteral("Show the subregion"));
    QVERIFY(viewport);
    QVERIFY2(show, "nothing on the panel offers to show the strain subregion");

    auto *radius = controlLabelled<QDoubleSpinBox>(&window,
                                                   QStringLiteral("Subregion radius"));
    auto *step = controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"));
    QVERIFY(radius && step);
    // Wide enough that the neighbourhood is several rings, and a step that
    // divides it unevenly, so a count that was estimated rather than walked
    // would differ.
    step->setValue(7);
    radius->setValue(30.0);
    show->setChecked(true);

    const SubsetOverlay drawn = viewport->settingsPreview();
    QVERIFY(drawn.valid);
    QVERIFY(drawn.hasSubregion);
    QVERIFY(!drawn.neighbours.isEmpty());

    // The number the panel states, read off the panel rather than recomputed.
    const int stated = gridPointsInSubregion(30.0, 7);
    QVERIFY2(somethingOnScreenSays(&window, QString::number(stated)),
             "the panel does not say how many points the subregion holds");
    QCOMPARE(int(drawn.neighbours.size()), stated);

    // ⚑ The marks appear only while the grid is open enough on screen to tell
    // them apart. At a fine step a subregion holds dozens of points inside a
    // circle a few dozen pixels wide, and drawing them all turned the
    // neighbourhood into one solid blob that hid the speckle it was drawn over.
    // Found by looking at the screen; pinned here through the two states one
    // screen can be in rather than by re-deriving the projection.
    step->setValue(40);
    QVERIFY2(viewport->settingsPreviewShowsNeighbours(),
             "a wide-open grid still refused to mark its points");
    // The finest step there is: at 2 px it hung on how much of the window the picture was
    // given, and with another computer's letters that was enough to open the grid.
    step->setValue(1);
    QVERIFY2(!viewport->settingsPreviewShowsNeighbours(),
             "a grid too fine to tell apart was drawn point by point anyway");
    // The count on the panel is exact either way, which is what makes hiding
    // the marks honest rather than a loss.
    QVERIFY(somethingOnScreenSays(&window, QString::number(gridPointsInSubregion(30.0, 1))));

    step->setValue(7);

    // And switching strain off takes the subregion with it: a circle drawn
    // while nothing will be fitted would show a neighbourhood nobody averages
    // over.
    auto *strain = byVisibleText<QCheckBox>(&window, QStringLiteral("Fit strain"));
    QVERIFY(strain);
    strain->setChecked(false);
    QVERIFY(!viewport->settingsPreview().hasSubregion);
}


void TestWorkspaceWalkthrough::what_the_camera_recorded_is_readable_before_any_correlation()
{
    // ⚑ BEFORE a run. The point panel could say nothing at all until a
    // correlation had been sat through, and the question that comes first is
    // about the photograph: is this exposed properly, does the speckle here
    // carry contrast? The Record panel answers that for the image as a whole
    // and cannot answer it anywhere in particular.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    // The panel names the gesture before there is anything to use it on.
    QVERIFY2(pointPanelText(&window).contains(QStringLiteral("camera"),
                                              Qt::CaseInsensitive),
             qPrintable(pointPanelText(&window)));

    window.openReferenceImage(fixture(QStringLiteral("speckle_patch.tif")));

    auto *viewport = window.findChild<ImageViewport *>();
    QVERIFY(viewport);
    const ImageRecord &record = viewport->record();
    QVERIFY(record.isValid());

    // ⚑ READ FROM A CLICK, NEVER A HOVER. A synthetic mouse move races with the
    // X server's own pointer motion and the last one wins, so the panel answers
    // about wherever the pointer actually sat - which is how this case came to
    // fail on a loaded machine while passing on a quiet one. The rule was
    // established on 2026-09-02 and applied to every other reading in this
    // suite; this case was missed, and went on reading a hover until it was
    // caught here on 2026-09-11.
    //
    // A click is unambiguous, and it is what the panel itself instructs: "Click
    // to pin a reading so it stays while you look away". The walkthrough is
    // still only doing what the screen tells it to.
    const QPoint at = widgetPointForPixel(viewport, record.width / 2.0,
                                          record.height / 2.0);

    // ⚑ What the panel says BEFORE anything is pinned, which is where it tells a
    // reader what comes next. Once a reading is pinned the panel is showing that
    // reading and the invitation it replaced is no longer on screen, so the
    // sentence about a run adding a measurement is asked for here, in the state
    // that carries it, rather than demanded of a state that does not.
    const QString inviting = pointPanelText(&window);
    QVERIFY2(inviting.contains(QStringLiteral("measure"), Qt::CaseInsensitive),
             qPrintable(QStringLiteral("before a run, the panel does not say a "
                                       "correlation will add a measurement at "
                                       "the same point:\n%1").arg(inviting)));

    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, at);
    QTest::qWait(80);

    const QString said = pointPanelText(&window);

    // The value the FILE holds, and the type it is stored in -- not the
    // stretched brightness on screen. Checked against the pixel read straight
    // from the viewport, which is the same number correlation would use.
    //
    // ⚑ Sampled at the pixel the PANEL says it is reporting on, not at the one
    // this case aimed for: a synthetic pointer lands on whichever pixel the
    // projection puts under it, and comparing against a different pixel would
    // make this case fail for a reason that has nothing to do with the readout.
    static const QRegularExpression pixelLine(
        QStringLiteral("[Aa]t pixel (\\d+), (\\d+)"));
    int readX = -1;
    int readY = -1;
    const QRegularExpressionMatch match = pixelLine.match(said);
    if (match.hasMatch()) {
        readX = match.captured(1).toInt();
        readY = match.captured(2).toInt();
    }
    QVERIFY2(readX >= 0, qPrintable(QStringLiteral("the panel names no pixel:\n%1")
                                        .arg(said)));

    const QVector<double> sampled = viewport->sampleImageAt(readX, readY);
    QVERIFY2(!sampled.isEmpty(), "the viewport could not sample its own image");
    QVERIFY2(said.contains(QString::number(qint64(sampled.first()))),
             qPrintable(QStringLiteral("the panel does not report the file's own "
                                       "value (%1):\n%2")
                            .arg(sampled.first()).arg(said)));
    QVERIFY2(said.contains(record.pixelTypeName()), qPrintable(said));

    // And the pinned reading says it is pinned, so the reader knows why it is
    // staying put and how to let it go.
    QVERIFY2(said.contains(QStringLiteral("pinned"), Qt::CaseInsensitive),
             qPrintable(said));
}

void TestWorkspaceWalkthrough::a_camera_reading_can_be_pinned_without_a_field_to_read()
{
    // The panel invites a click from the moment an image is on screen. A click
    // that did nothing until a correlation existed would be a gesture the panel
    // offers and the window refuses.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("speckle_patch.tif")));

    auto *viewport = window.findChild<ImageViewport *>();
    const ImageRecord &record = viewport->record();
    const QPoint at = widgetPointForPixel(viewport, record.width / 2.0,
                                          record.height / 2.0);

    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, at);
    QTest::qWait(80);
    const QString pinned = pointPanelText(&window);
    QVERIFY2(pinned.contains(QStringLiteral("pinned"), Qt::CaseInsensitive),
             qPrintable(pinned));

    // Leaving the picture does not disturb it -- which is the whole point.
    QTest::mouseMove(viewport, QPoint(3, 3));
    QTest::qWait(80);
    const QString afterLeaving = pointPanelText(&window);
    QVERIFY2(afterLeaving.contains(pinned.section(QLatin1Char('\n'), 1, 3)),
             qPrintable(QStringLiteral("the pinned pixel changed when the pointer "
                                       "left:\nwas:\n%1\nnow:\n%2")
                            .arg(pinned, afterLeaving)));
    QVERIFY2(afterLeaving.contains(QStringLiteral("release"), Qt::CaseInsensitive),
             qPrintable(afterLeaving));
}

void TestWorkspaceWalkthrough::the_pixel_read_out_is_the_one_the_file_holds_at_that_position()
{
    // ⚑ WRITTEN BECAUSE A NEGATIVE CHECK EXPOSED A GAP. The case above compares
    // what the panel says against what the viewport samples, so a sampler that
    // scaled every value would satisfy both halves and stay green. The
    // expectation here comes from the FIXTURE instead: row_order_marker.tif is
    // 8x8 with a bright 3x3 block at the picture's TOP-LEFT and one mid-grey
    // pixel at the TOP-RIGHT, asymmetric in both axes and independently checked
    // in tests/test_image_decode.cpp.
    //
    // That also makes this the one case that can catch a reading taken from a
    // flipped image: at (1, 1) the marker reads 255 and its mirror reads 0.
    constexpr int kMarker = 255;   // top-left 3x3
    constexpr int kTell = 128;     // single pixel, top-right

    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("row_order_marker.tif")));

    auto *viewport = window.findChild<ImageViewport *>();
    QVERIFY(viewport);
    QCOMPARE(viewport->record().width, 8);

    QCOMPARE(viewport->sampleImageAt(1, 1), QVector<double>{double(kMarker)});
    QCOMPARE(viewport->sampleImageAt(1, 6), QVector<double>{0.0});
    QCOMPARE(viewport->sampleImageAt(7, 0), QVector<double>{double(kTell)});

    // And the number a reader actually sees is that one. Clicked rather than
    // hovered: a click names the pixel it landed on without racing the X
    // server's own pointer.
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                      widgetPointForPixel(viewport, 1.0, 1.0));
    QTest::qWait(80);
    const QString said = pointPanelText(&window);
    QVERIFY2(said.contains(QString::number(kMarker)), qPrintable(said));

    // The brightest value the type allows is also the top of this image's own
    // range, so the readout warns rather than reporting it as an ordinary
    // brightness.
    QVERIFY2(said.contains(QStringLiteral("gradient"), Qt::CaseInsensitive),
             qPrintable(QStringLiteral("a saturated pixel was reported without "
                                       "saying what that costs:\n%1").arg(said)));
}

void TestWorkspaceWalkthrough::clicking_another_pixel_moves_the_pin_rather_than_releasing_it()
{
    // ⚑ FOUND BY DRIVING THE APPLICATION. With no field measured, every point
    // index is -1, so a release rule that compared indices treated any two
    // pixels as the same reading: clicking around the picture toggled one
    // reading on and off instead of moving it, and the panel kept showing the
    // first pixel clicked while appearing to respond.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("row_order_marker.tif")));

    auto *viewport = window.findChild<ImageViewport *>();
    QVERIFY(viewport);

    // Two pixels the fixture states different values for: the bright block at
    // the top left, and a dark one lower down.
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                      widgetPointForPixel(viewport, 1.0, 1.0));
    QTest::qWait(60);
    const QString first = pointPanelText(&window);
    QVERIFY2(first.contains(QStringLiteral("255")), qPrintable(first));

    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                      widgetPointForPixel(viewport, 1.0, 6.0));
    QTest::qWait(60);
    const QString second = pointPanelText(&window);
    QVERIFY2(second.contains(QStringLiteral("pinned"), Qt::CaseInsensitive),
             qPrintable(QStringLiteral("clicking another pixel released the pin "
                                       "instead of moving it:\n%1").arg(second)));
    QVERIFY2(second.contains(QStringLiteral("At pixel 1, 6")), qPrintable(second));

    // And clicking the same pixel again does release it, which is the way out
    // the panel names.
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                      widgetPointForPixel(viewport, 1.0, 6.0));
    QTest::qWait(60);
    QVERIFY2(!pointPanelText(&window).contains(QStringLiteral("Pinned"),
                                               Qt::CaseSensitive),
             qPrintable(pointPanelText(&window)));
}

void TestWorkspaceWalkthrough::the_window_carries_the_application_icon()
{
    // ⚑ A desktop entry names an icon and a task list shows one; an application
    // that ships an icon file and never sets it looks, on screen, exactly like
    // one that has none. Asked of the icon's own PIXELS rather than of the
    // QIcon being non-null: a QIcon built from a path nothing can decode is
    // perfectly non-null and draws nothing, which is how a missing image-format
    // plugin would slip through.
    MainWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    const QIcon icon = window.windowIcon();
    QVERIFY2(!icon.isNull(), "the window has no icon at all");

    const QPixmap drawn = icon.pixmap(64, 64);
    QVERIFY2(!drawn.isNull() && drawn.width() > 0,
             "the window icon renders to nothing, so nothing will be drawn for it");
}

void TestWorkspaceWalkthrough::the_speckle_estimate_says_what_it_needs_before_any_image_exists()
{
    // ⚑ FOUND IN A SCREENSHOT OF THE ONE STATE NEVER SCREENSHOTTED: the empty
    // workspace. The estimate's standing invitation was written and never set
    // until something else refreshed the panel, so a first-run window showed a
    // BLANK GAP where a line of guidance belongs -- and a blank gap is read as a
    // layout fault rather than as a control waiting for input.
    //
    // Nothing else in this suite could see it: every other case loads an image
    // first, which is exactly what fills the label in.
    MainWindow window;
    window.resize(1200, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("speckle")),
             "the empty workspace says nothing about what the speckle estimate "
             "needs");

    // And an empty label may not sit there holding space either: a row with no
    // text is a hole in the form.
    for (QLabel *label : window.findChildren<QLabel *>()) {
        if (label->isVisible() && label->text().isEmpty()) {
            QVERIFY2(label->height() <= 1,
                     qPrintable(QStringLiteral("an empty label is holding %1 px "
                                               "of the panel open")
                                    .arg(label->height())));
        }
    }
}

void TestWorkspaceWalkthrough::the_empty_workspace_offers_the_examples_it_ships_with()
{
    // ⚑ Step 1 of the first-run card is "import the reference image", and a
    // reader who has no speckle images of their own cannot take it. The
    // examples ship with the application and were reachable only from a menu
    // nobody had a reason to open. The card says so now, where that reader is
    // standing when they find out they have nothing to import.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto *offer = byVisibleText<QPushButton>(&window, QStringLiteral("example"));
    QVERIFY2(offer, "the empty workspace does not mention the examples it ships");
    QVERIFY(offer->isVisible());

    // And it raises the SAME list the File menu carries, not a second copy of
    // it: two lists of what is on disk would eventually disagree.
    QSignalSpy asked(window.findChild<ImageViewport *>(),
                     &ImageViewport::openExampleRequested);
    QVERIFY(asked.isValid());
    QTest::mouseClick(offer, Qt::LeftButton);
    QCOMPARE(asked.count(), 1);

    // Once an image is loaded there is nothing left to offer, and the card goes
    // with it rather than floating over the picture.
    window.openReferenceImage(fixture(QStringLiteral("speckle_patch.tif")));
    QVERIFY2(!offer->isVisible(),
             "the first-run card stayed on screen over the image it invited");
}

void TestWorkspaceWalkthrough::a_panel_section_folds_away_and_says_what_it_still_holds()
{
    // The Analysis panel has five groups, and a reader looking for one control
    // scrolls past four sets of settings they have already decided about.
    MainWindow window;
    window.resize(1200, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    const QList<CollapsibleSection *> sections =
        window.findChildren<CollapsibleSection *>();
    QVERIFY2(sections.size() >= 4,
             qPrintable(QStringLiteral("only %1 foldable sections").arg(sections.size())));

    // Every one of them is folded and unfolded from a control that SAYS it can
    // be: a header nobody can see is a mode with no way in.
    for (CollapsibleSection *section : sections) {
        auto *header = section->findChild<QToolButton *>();
        QVERIFY2(header, "a section has no header to press");
        QVERIFY2(!header->text().isEmpty(), "a section header has no name");
        QVERIFY2(!header->toolTip().isEmpty(), qPrintable(header->text()));
    }

    // ⚑ And a folded section says what it is holding. Folding away a 16 px
    // subset must not make the panel read as though nothing had been chosen:
    // the settings are still in force, out of sight.
    CollapsibleSection *correlation = sectionTitled(&window, QStringLiteral("Correlation"));
    QVERIFY(correlation);
    correlation->setCollapsed(true);
    QVERIFY(correlation->isCollapsed());

    auto *radius = controlLabelled<QSpinBox>(&window, QStringLiteral("Subset radius"));
    QVERIFY(radius);
    QVERIFY2(!radius->isVisible(), "folding the section left its controls on screen");

    const QString said = visibleText(correlation);
    QVERIFY2(said.contains(QString::number(radius->value())),
             qPrintable(QStringLiteral("a folded section does not say what it holds:\n%1")
                            .arg(said)));
}

void TestWorkspaceWalkthrough::a_crack_is_shown_and_cut_along_from_the_menu()
{
    // Speckles drawn from a formula, the lower half 1 px lower in the second photograph.
    QTemporaryDir dir;
    const auto opened = [](double x, double y) {
        return speckle_photos::moved(x, y) + cv::Point2d(0, y > 180 + 0.1 * x ? 1.0 : 0.0);
    };
    const QString before = dir.filePath(QStringLiteral("a.png")), after = dir.filePath(QStringLiteral("b.png"));
    const std::vector<speckle_photos::Speckle> all = speckle_photos::pattern(3);
    cv::imwrite(before.toStdString(), speckle_photos::drawn(all, false, 4));
    cv::imwrite(after.toStdString(), speckle_photos::drawn(all, true, 5, opened));

    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(before);
    window.addTargetImages({after});
    auto *viewport = window.findChild<ImageViewport *>();
    QAction *cut = actionLabelled(&window, cutAlongCracksLabel());
    QVERIFY2(cut && !cut->isEnabled(), "there is something to cut along before anything was measured");

    const auto run = [&] {
        actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
        return QTest::qWaitFor([&] { return viewport->hasField() && actionLabelled(&window, QStringLiteral("Run Correlation"))->isEnabled(); }, 120000);
    };
    QVERIFY(run());
    QCOMPARE(viewport->crackLinesShown(), 1);
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("Orange line")), "nothing says what the orange line is");
    QVERIFY(logView(&window)->toPlainText().contains(QStringLiteral("The movement jumps by up to")));
    QVERIFY(logView(&window)->toPlainText().contains(cutAlongCracksLabel()));
    QVERIFY(cut->isEnabled());

    cut->trigger();
    // The whole picture was measured, so it becomes the region that is cut, and both are listed.
    QCOMPARE(window.roi().shapes.size(), 2);
    QVERIFY(window.roi().hasCuts());
    QVERIFY(!viewport->hasField());
    QCOMPARE(viewport->crackLinesShown(), 0);
    QVERIFY(!cut->isEnabled());

    QVERIFY(run());
    QCOMPARE(viewport->crackLinesShown(), 0);
    QVERIFY(!cut->isEnabled());
}

void TestWorkspaceWalkthrough::subsets_beside_a_cut_are_left_out_and_the_screen_says_so()
{
    // The fixture moves by exactly (+2.4, -1.3) px with a hole through it that
    // moves too, and a background behind the hole that does not
    // (tools/make-hole-fixture.py). On by default, so the screen has to say so
    // before a run, in the summary of a folded section, after the run and at
    // the point -- and say that the region's outer edge is not masked.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("hole_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("hole_target.tif"))});
    auto *viewport = window.findChild<ImageViewport *>();

    auto *maskSwitch = byVisibleText<QCheckBox>(&window, maskAtCutsLabel());
    QVERIFY2(maskSwitch, "nothing on the Analysis panel says cuts are left out of subsets");
    QVERIFY2(maskSwitch->isChecked(), "masking at cuts is not on by default");
    QVERIFY2(controlLabelled<QSpinBox>(&window, minValidShareLabel()),
             "the least share a point is measured on is not on the panel");
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("The region has no cuts")),
             "before any cut, the panel does not say masking has nothing to do");

    // The region a person would draw: the specimen, then the hole cut out.
    actionLabelled(&window, QStringLiteral("Add Polygon"))->trigger();
    for (const QPoint &pixel : {QPoint(10, 12), QPoint(228, 12), QPoint(228, 186),
                                QPoint(10, 186)}) {
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                          widgetPointForPixel(viewport, pixel.x(), pixel.y()));
    }
    byVisibleText<QPushButton>(viewport, QStringLiteral("Close shape"))->click();
    actionLabelled(&window, QStringLiteral("Cut Polygon"))->trigger();
    for (const QPoint &pixel : {QPoint(98, 91), QPoint(111, 78), QPoint(129, 78),
                                QPoint(142, 91), QPoint(142, 109), QPoint(129, 122),
                                QPoint(111, 122), QPoint(98, 109)}) {
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                          widgetPointForPixel(viewport, pixel.x(), pixel.y()));
    }
    byVisibleText<QPushButton>(viewport, QStringLiteral("Close shape"))->click();
    QVERIFY(window.roi().hasCuts());

    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("outer edge is not masked")),
             "with a cut drawn, the panel does not say the outer edge follows another rule");

    // Folded, the section still says which way it is set.
    CollapsibleSection *correlation = sectionTitled(&window, QStringLiteral("Correlation"));
    QVERIFY(correlation);
    auto *header = correlation->findChild<QToolButton *>();
    header->click();
    QVERIFY(correlation->isCollapsed());
    QVERIFY2(visibleText(correlation).contains(QStringLiteral("cuts left out")),
             qPrintable(visibleText(correlation)));
    header->click();

    QAction *run = actionLabelled(&window, QStringLiteral("Run Correlation"));
    run->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");

    const CorrelationResult result = window.lastResult();
    QVERIFY(result.maskingApplied);
    QVERIFY2(logView(&window)->toPlainText().contains(QStringLiteral("measured on the ground clear of it")),
             "the run report does not say points beside the cut were masked");

    // At the point: pick the solved point beside the cut with the least ground,
    // and pin it as a reader would, by clicking on it.
    int pick = -1;
    for (int i = 0; i < result.points.size(); i++) {
        const CorrelationPoint &p = result.points.at(i);
        if (p.masked && p.converged
            && (pick < 0 || p.validShare < result.points.at(pick).validShare))
            pick = i;
    }
    QVERIFY2(pick >= 0, "no point beside the cut was measured");
    const CorrelationPoint &point = result.points.at(pick);
    // The field appears as soon as the frame lands; the rest follows.
    QTest::qWait(300);
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                      widgetPointForPixel(viewport, point.x, point.y));
    QTest::qWait(50);
    const QString readout = pointPanelText(&window);
    QVERIFY2(readout.contains(QStringLiteral("Share of subset measured"), Qt::CaseInsensitive)
                 && readout.contains(QStringLiteral("%1 %").arg(qRound(100.0 * point.validShare))),
             qPrintable(readout));
    // and it measured the movement, not the background
    QVERIFY2(std::hypot(point.u - 2.4, point.v + 1.3) < 0.05,
             qPrintable(QStringLiteral("%1, %2").arg(point.u).arg(point.v)));

    // Off: said in the panel, in the summary, and in the report, which counts
    // the points and names the control that would leave the cut out.
    maskSwitch->click();
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("Off: a subset beside a cut")));
    header->click();
    QVERIFY(visibleText(correlation).contains(QStringLiteral("cuts kept in")));
    header->click();
    QVERIFY2(!controlLabelled<QSpinBox>(&window, minValidShareLabel())->isEnabled(),
             "the floor still looks adjustable with masking off");
    run->trigger();
    QVERIFY(QTest::qWaitFor([&window] { return !window.lastResult().maskingApplied
                                                && window.lastResult().subsetsReachingAHole > 0; },
                            120000));
    QVERIFY2(logView(&window)->toPlainText().contains(maskAtCutsLabel()),
             "with masking off, the report does not name the control that would mask");
}

void TestWorkspaceWalkthrough::the_masking_settings_are_saved_with_the_project_and_come_back_with_it()
{
    // Both are run settings, so they belong to the project. Lopsided: the
    // switch OFF and the floor at 40, neither of them its default, so a
    // control read or restored as its default cannot pass.
    MainWindow window;
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    auto *maskSwitch = byVisibleText<QCheckBox>(&window, maskAtCutsLabel());
    auto *floor = controlLabelled<QSpinBox>(&window, minValidShareLabel());
    QVERIFY(maskSwitch && floor);
    floor->setValue(40);
    maskSwitch->setChecked(false);

    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("session.svproj"));
    QVERIFY(window.saveProjectTo(path));

    MainWindow other;
    auto *otherSwitch = byVisibleText<QCheckBox>(&other, maskAtCutsLabel());
    auto *otherFloor = controlLabelled<QSpinBox>(&other, minValidShareLabel());
    QVERIFY(otherSwitch->isChecked());
    QCOMPARE(otherFloor->value(), 25);
    QVERIFY(other.openProjectFrom(path));
    QVERIFY2(!otherSwitch->isChecked(), "the project reopened with masking back on");
    QCOMPARE(otherFloor->value(), 40);
}

void TestWorkspaceWalkthrough::a_target_from_another_session_is_measured_once_the_screen_says_how()
{
    // A reference and a target photographed in separate sessions: the camera
    // moved, so the target is a different size (tools/make-session-fixture.py).
    //
    // Negative checks, each run and reverted: the pairing or the planner
    // ignoring the switch (Run stays off), the import warning without its
    // reasons or without the switch's name, the panel's switch not read into the
    // run settings, re-anchoring left available, the project tree not refreshed
    // and the folded summary ignoring the switch: each red here. Not restoring
    // the switch from a project, or not writing it: the save case below red.
    // Off by default. Everything this case does is something the screen said:
    // the refusal names the switch and where it is, and the switch's note says
    // what it costs.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("session_reference.tif")));
    MessageReader warning;
    warning.arm();
    window.addTargetImages({fixture(QStringLiteral("session_target.tif"))});

    QAction *run = actionLabelled(&window, QStringLiteral("Run Correlation"));
    QVERIFY2(!run->isEnabled(), "a target of another size can be run without aligning it");
    QVERIFY(projectLine(&window, QStringLiteral("Target images")).contains(QStringLiteral("does not match")));
    // The warning on import is the first thing such a reader sees, so it is
    // where the remedy has to be: the switch, and the section it is in.
    QVERIFY2(warning.text().contains(separateSessionsLabel())
                 && warning.text().contains(QStringLiteral("Reference section")),
             qPrintable(QStringLiteral("the import warning does not say how to measure such "
                                       "a pair:\n%1").arg(warning.text())));

    // Where the refusal said: the Reference section.
    CollapsibleSection *reference = sectionTitled(&window, QStringLiteral("Reference"));
    QVERIFY(reference);
    if (reference->isCollapsed())
        reference->findChild<QToolButton *>()->click();
    auto *sessions = byVisibleText<QCheckBox>(&window, separateSessionsLabel());
    QVERIFY2(sessions && sessions->isVisible(), "the Reference section has no such switch");
    QVERIFY(!sessions->isChecked());
    sessions->click();

    QVERIFY2(run->isEnabled(), "with the switch on, the pair still cannot be run");
    QVERIFY2(!projectLine(&window, QStringLiteral("Target images")).contains(QStringLiteral("does not match")),
             qPrintable(projectLine(&window, QStringLiteral("Target images"))));
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("rigid motion and uniform stretch")),
             "the switch does not say what fitting the camera move on the specimen costs");
    auto *reanchor = byVisibleText<QCheckBox>(&window, QStringLiteral("Re-anchor the reference"));
    QVERIFY2(!reanchor->isEnabled(), "re-anchoring still looks available across sessions");
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("one pair at a time")),
             "nothing says why re-anchoring is unavailable");

    // Folded, the section still says which way it is set.
    reference->findChild<QToolButton *>()->click();
    QVERIFY2(visibleText(reference).contains(QStringLiteral("separate sessions")),
             qPrintable(visibleText(reference)));
    reference->findChild<QToolButton *>()->click();

    auto *viewport = window.findChild<ImageViewport *>();
    run->trigger();
    QVERIFY2(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000),
             "the correlation produced no field within two minutes");
    // The field lands before the run finishes; Run comes back when it has.
    QVERIFY(QTest::qWaitFor([run] { return run->isEnabled(); }, 120000));
    QVERIFY(window.lastResult().alignment.isAligned());
}

void TestWorkspaceWalkthrough::ground_is_marked_where_the_screen_says_and_the_run_is_aligned_on_it()
{
    // Stationary ground is what a target from a separate session is aligned on
    // by default (David, 2026-10-12). It is a third kind of shape beside add
    // and cut (core/Roi.h), drawn from its own tool. Everything this case does
    // is something the screen said: the tool says what turns it on, the
    // switch's note names the tool, and the tree says what the ground is for.
    //
    // Negative checks (2026-10-15), each run and reverted, each red here: the
    // tool live with the switch off; its tooltip not naming the switch; the
    // note ignoring the ground, or not refreshed when the region changes; the
    // tree never saying the ground is unused, or not refreshed when the switch
    // turns; the viewport drawing ground as an addition; the folded summary
    // ignoring the ground.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("session_reference.tif")));
    MessageReader warning;
    warning.arm();
    window.addTargetImages({fixture(QStringLiteral("session_target.tif"))});

    QAction *markGround = actionLabelled(&window, QStringLiteral("Mark Ground"));
    QVERIFY2(markGround, "nothing marks stationary ground");
    // With one session there is nothing to align, and the tool says what
    // would make it useful rather than going quietly dead.
    QVERIFY(!markGround->isEnabled());
    QVERIFY2(markGround->toolTip().contains(separateSessionsLabel()),
             qPrintable(markGround->toolTip()));
    // and on the status line, which a hover over a greyed tool is sure to show.
    // Negative check: the status line without the reason, red here.
    QVERIFY2(markGround->statusTip().contains(separateSessionsLabel()),
             qPrintable(markGround->statusTip()));

    CollapsibleSection *reference = sectionTitled(&window, QStringLiteral("Reference"));
    if (reference->isCollapsed())
        reference->findChild<QToolButton *>()->click();
    byVisibleText<QCheckBox>(&window, separateSessionsLabel())->click();
    QVERIFY2(markGround->isEnabled(), "the switch is on and ground still cannot be marked");
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("Mark Ground")),
             "the switch's note does not say how to mark ground");

    // The specimen, then ground on the rig either side of it (the fixture's
    // disc spans x 60 to 180).
    auto *viewport = window.findChild<ImageViewport *>();
    const auto click = [viewport](double x, double y) {
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                          widgetPointForPixel(viewport, x, y));
    };
    // Ground first: it needs no region to be marked on. Negative check: the
    // viewport refusing ground without a region, red here.
    for (const QRect &band : {QRect(QPoint(3, 3), QPoint(46, 196)),
                              QRect(QPoint(194, 3), QPoint(236, 196))}) {
        actionLabelled(&window, QStringLiteral("Ground Rectangle"))->trigger();
        QVERIFY(viewport->isDrawingGround());
        click(band.left(), band.top());
        click(band.right(), band.bottom());
    }
    QVERIFY(window.roi().hasGround());
    QVERIFY2(projectLine(&window, QStringLiteral("Region of interest")).contains(QStringLiteral("whole image")),
             qPrintable(projectLine(&window, QStringLiteral("Region of interest"))));
    actionLabelled(&window, QStringLiteral("Add Ellipse"))->trigger();
    click(80, 60);
    click(160, 140);
    QCOMPARE(window.roi().shapes.size(), 3);
    QVERIFY(window.roi().isValid());
    QVERIFY(window.roi().hasGround());

    // Listed, with the region, as ground.
    const QString listed = projectLine(&window, QStringLiteral("Region of interest"));
    QVERIFY2(listed.count(QStringLiteral("ground rectangle")) == 2, qPrintable(listed));
    // And the note now says the specimen's own movement is measured in full.
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("measured in full")),
             "the note does not say what marking ground bought");
    QVERIFY(!somethingOnScreenSays(&window, QStringLiteral("rigid motion and uniform stretch")));
    // Folded, the section says it too.
    reference->findChild<QToolButton *>()->click();
    QVERIFY2(visibleText(reference).contains(QStringLiteral("aligned on the ground marked")),
             qPrintable(visibleText(reference)));
    reference->findChild<QToolButton *>()->click();

    QAction *run = actionLabelled(&window, QStringLiteral("Run Correlation"));
    QVERIFY(run->isEnabled());
    run->trigger();
    QVERIFY(QTest::qWaitFor([&window] { return window.measuredFrames() >= 1; }, 120000));
    QVERIFY(QTest::qWaitFor([run] { return run->isEnabled(); }, 120000));
    QCOMPARE(window.lastResult().alignment.fittedOn, SessionAlignmentRecord::Ground);
    // Nothing was left out, so nothing is marked or said to be.
    QCOMPARE(viewport->groundMarksShown(), 0);
    QVERIFY(!somethingOnScreenSays(&window, QStringLiteral("Orange crosses")));
    // The log says how the target was aligned, and on which ground.
    const QString logged = logView(&window)->toPlainText();
    QVERIFY2(logged.contains(QStringLiteral("aligned on the ground marked as stationary"))
                 && logged.contains(QStringLiteral("2 shapes, rectangle")),
             qPrintable(logged));
    QVERIFY2(!projectLine(&window, QStringLiteral("Region of interest")).contains(QStringLiteral("Ground inside region")),
             qPrintable(projectLine(&window, QStringLiteral("Region of interest"))));

    // ⚑ Ground too narrow for the alignment's subsets (2026-10-17, found by
    // screenshot: such ground was refused only after a run, as "0 of 0
    // subsets"). The bands are 44 and 43 px wide; a 61 px subset fits neither,
    // and the tree says so as soon as the radius asks for it, and stops once
    // it no longer does. Negative checks, each red here: the line never
    // written; the tree not refreshed when the radius changes.
    QVERIFY(!projectLine(&window, QStringLiteral("Region of interest")).contains(QStringLiteral("subsets needed")));
    auto *radius = controlLabelled<QSpinBox>(&window, QStringLiteral("Subset radius"));
    const int radiusWas = radius->value();
    radius->setValue(30);
    QVERIFY2(projectLine(&window, QStringLiteral("Region of interest"))
                 .contains(QStringLiteral("Ground fits 0 of 6 subsets needed")),
             qPrintable(projectLine(&window, QStringLiteral("Region of interest"))));
    // Run anyway: refused in words about the ground's size, and the status bar
    // does not go on saying it is aligning (found by screenshot: the progress
    // line, "aligning the two sessions - 0 of 1 points", outlived the run).
    // Negative checks, each red here: the message not cleared on failure; a
    // one-step stage counted in points.
    {
        QStringList shown;
        // Disconnected before `shown` goes out of scope, or later messages
        // write into a list that no longer exists (it crashed the case).
        const QMetaObject::Connection watching =
            QObject::connect(window.statusBar(), &QStatusBar::messageChanged,
                             [&shown](const QString &m) { shown << m; });
        MessageReader refusal;
        refusal.arm();
        QAction *runNow = actionLabelled(&window, QStringLiteral("Run Correlation"));
        runNow->trigger();
        const bool answered = QTest::qWaitFor([&refusal] { return !refusal.text().isEmpty(); }, 60000);
        const bool finished = QTest::qWaitFor([&window] {
            return actionLabelled(&window, QStringLiteral("Run Correlation"))->isEnabled();
        }, 60000);
        QObject::disconnect(watching);
        QVERIFY(answered && finished);
        QVERIFY2(refusal.text().contains(QStringLiteral("subsets lying wholly on the ground")),
                 qPrintable(refusal.text()));
        QVERIFY2(!window.statusBar()->currentMessage().contains(QStringLiteral("aligning")),
                 qPrintable(window.statusBar()->currentMessage()));
        QVERIFY2(shown.contains(QStringLiteral("aligning the two sessions")),
                 qPrintable(shown.join(QStringLiteral(" | "))));
        QVERIFY2(!shown.join(QLatin1Char('|')).contains(QStringLiteral("of 1 points")),
                 qPrintable(shown.join(QStringLiteral(" | "))));
    }
    radius->setValue(radiusWas);
    QVERIFY(!projectLine(&window, QStringLiteral("Region of interest")).contains(QStringLiteral("subsets needed")));

    // ⚑ Ground drawn over the specimen (2026-10-17): said in the tree as it is
    // drawn, in a count a reader can check against the box, and after a run
    // the log says where the alignment found the ground moving. 51 x 51 px,
    // wholly inside the measured ellipse, and wide enough to hold the 33 px
    // subsets the alignment correlates (a box narrower than one holds none, and
    // only the overlap can be said of it). Negative checks, each red here: the
    // tree line never written; written with the switch off as well; the
    // report's moved-ground line removed.
    actionLabelled(&window, QStringLiteral("Ground Rectangle"))->trigger();
    click(95, 75);
    click(145, 125);
    // At this window size a screen pixel is under 1.5 image pixels, so a
    // corner can land one pixel off where it was aimed; the count is pinned
    // exactly in test_roi, and here it is the count of the box actually drawn.
    const qint64 inside = groundInsideRegion(window.roi()).insideRegion;
    QVERIFY2(inside > 2400 && inside < 2800, qPrintable(QString::number(inside)));
    const QString overlapping = projectLine(&window, QStringLiteral("Region of interest"));
    QVERIFY2(overlapping.contains(QStringLiteral("Ground inside region: %1 px").arg(inside)),
             qPrintable(overlapping));
    run->trigger();
    // The second run's own alignment line, not text an earlier line could hold.
    QVERIFY(QTest::qWaitFor([&window] {
        return logView(&window)->toPlainText().count(QStringLiteral("feature matches")) >= 2;
    }, 120000));
    QVERIFY(QTest::qWaitFor([run] { return run->isEnabled(); }, 120000));
    const QString relogged = logView(&window)->toPlainText();
    QVERIFY2(relogged.contains(QStringLiteral("ground subsets were left out of the fit"))
                 || relogged.contains(QStringLiteral("ground subset was left out of the fit")),
             qPrintable(relogged));
    QVERIFY2(relogged.contains(QStringLiteral("%1 px of the ground marked lies inside the region measured")
                                   .arg(inside)),
             qPrintable(relogged));

    // Turned off, the ground stays, and says it is not being used, and an
    // overlap that no alignment will use is no longer worth a line.
    byVisibleText<QCheckBox>(&window, separateSessionsLabel())->click();
    QVERIFY2(projectLine(&window, QStringLiteral("Region of interest")).contains(QStringLiteral("not used")),
             qPrintable(projectLine(&window, QStringLiteral("Region of interest"))));
    QVERIFY2(!projectLine(&window, QStringLiteral("Region of interest")).contains(QStringLiteral("Ground inside region")),
             qPrintable(projectLine(&window, QStringLiteral("Region of interest"))));
}

void TestWorkspaceWalkthrough::a_known_length_is_marked_where_the_screen_says_and_gives_the_scale()
{
    // Negative checks (2026-10-16), each red here: the run never handed it to
    // the engine; the viewport emitting a gauge instead; the switch's note
    // without the known-length branch; the tree not saying it is unused beside
    // ground; the report's line about it removed; Remove Known Length enabled
    // with nothing to remove.
    //
    // With no ground to mark, the screen names the known length, the tool is
    // found where it says, its bar says what to click, and the run takes the
    // camera's scale from it. Everything here is something the screen says.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("session_reference.tif")));
    MessageReader warning;
    warning.arm();
    window.addTargetImages({fixture(QStringLiteral("session_target.tif"))});

    QAction *mark = actionLabelled(&window, markKnownLengthLabel());
    QVERIFY2(mark, "nothing marks a known length");
    CollapsibleSection *reference = sectionTitled(&window, QStringLiteral("Reference"));
    if (reference->isCollapsed())
        reference->findChild<QToolButton *>()->click();
    byVisibleText<QCheckBox>(&window, separateSessionsLabel())->click();
    QVERIFY(mark->isEnabled());
    // The note names it, and the tool it lives under.
    QVERIFY2(somethingOnScreenSays(&window, markKnownLengthLabel())
                 && somethingOnScreenSays(&window, QStringLiteral("in the same menu")),
             "the switch's note does not say where a known length is marked");
    QVERIFY2(actionLabelled(&window, QStringLiteral("Mark Ground"))->menu()->actions().contains(mark),
             "the note says the known length is in the ground's menu, and it is not");

    auto *viewport = window.findChild<ImageViewport *>();
    const auto click = [viewport](double x, double y) {
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                          widgetPointForPixel(viewport, x, y));
    };
    actionLabelled(&window, QStringLiteral("Add Ellipse"))->trigger();
    click(80, 60);
    click(160, 140);
    QVERIFY(window.roi().isValid());

    mark->trigger();
    QVERIFY(viewport->isPlacingKnownLength());
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("did not change between the sessions")),
             "the bar does not say what a known length is");
    click(22, 24);
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("click the OTHER end")),
             "the bar does not ask for the second end");
    click(214, 178);
    QVERIFY(!viewport->isPlacingKnownLength());
    QVERIFY(window.roi().knownLength.isValid());
    const QString listed = projectLine(&window, QStringLiteral("Region of interest"));
    QVERIFY2(listed.contains(QStringLiteral("known length 246.1 px, (22, 24) to (214, 178)"))
                 && !listed.contains(QStringLiteral("not used: known length")),
             qPrintable(listed));
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("scale taken from the known length")),
             "the switch's note does not say the known length is in use");

    QAction *run = actionLabelled(&window, QStringLiteral("Run Correlation"));
    run->trigger();
    QVERIFY(QTest::qWaitFor([&window] { return window.measuredFrames() >= 1; }, 120000));
    QVERIFY(QTest::qWaitFor([run] { return run->isEnabled(); }, 120000));
    QVERIFY(window.lastResult().alignment.knownLengthUsed);
    QVERIFY2(logView(&window)->toPlainText().contains(QStringLiteral("Camera scale taken from the known length")),
             qPrintable(logView(&window)->toPlainText()));
    QVERIFY(!projectLine(&window, QStringLiteral("Region of interest")).contains(QStringLiteral("in the region")));

    // Marked again with an end on the specimen: the tree says so as it is
    // marked (2026-10-17). Negative check: the line never written, red here.
    mark->trigger();
    click(22, 24);
    click(130, 104);
    QVERIFY2(projectLine(&window, QStringLiteral("Region of interest"))
                 .contains(QStringLiteral("Known length: an end is in the region")),
             qPrintable(projectLine(&window, QStringLiteral("Region of interest"))));

    // Ground marked as well: listed as not used, and why.
    actionLabelled(&window, QStringLiteral("Ground Rectangle"))->trigger();
    click(3, 3);
    click(46, 196);
    const QString withGround = projectLine(&window, QStringLiteral("Region of interest"));
    QVERIFY2(withGround.contains(QStringLiteral("not used: known length"))
                 && withGround.contains(QStringLiteral("the ground gives the scale")),
             qPrintable(withGround));

    // And it comes off where it went on.
    QAction *remove = actionLabelled(&window, removeKnownLengthLabel());
    QVERIFY(remove && remove->isEnabled());
    remove->trigger();
    QVERIFY(!window.roi().knownLength.marked);
    QVERIFY(!projectLine(&window, QStringLiteral("Region of interest")).contains(QStringLiteral("known length")));
    QVERIFY(!remove->isEnabled());
}

void TestWorkspaceWalkthrough::ground_that_moved_is_marked_on_the_picture()
{
    // Ground marked on the disc as well, which moved between the sessions.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("session_reference.tif")));
    MessageReader warning;
    warning.arm();
    window.addTargetImages({fixture(QStringLiteral("session_target.tif"))});
    CollapsibleSection *reference = sectionTitled(&window, QStringLiteral("Reference"));
    if (reference->isCollapsed())
        reference->findChild<QToolButton *>()->click();
    byVisibleText<QCheckBox>(&window, separateSessionsLabel())->click();
    auto *viewport = window.findChild<ImageViewport *>();
    const auto draw = [&](const char *tool, const QRect &box) {
        actionLabelled(&window, QString::fromLatin1(tool))->trigger();
        for (const QPoint &corner : {box.topLeft(), box.bottomRight()})
            QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                              widgetPointForPixel(viewport, corner.x(), corner.y()));
    };
    draw("Ground Rectangle", QRect(QPoint(3, 3), QPoint(46, 196)));
    draw("Ground Rectangle", QRect(QPoint(194, 3), QPoint(236, 196)));
    draw("Add Ellipse", QRect(QPoint(80, 60), QPoint(160, 140)));
    draw("Ground Rectangle", QRect(QPoint(84, 66), QPoint(136, 134)));
    QAction *run = actionLabelled(&window, QStringLiteral("Run Correlation"));
    run->trigger();
    QVERIFY(QTest::qWaitFor([&] { return window.measuredFrames() >= 1 && run->isEnabled(); }, 120000));

    const int leftOut = int(window.lastResult().alignment.groundMoved.size());
    QVERIFY(leftOut >= 4);
    QCOMPARE(viewport->groundMarksShown(), leftOut);
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("Orange crosses: %1 patches").arg(leftOut)));
    actionLabelled(&window, QStringLiteral("New Project"))->trigger();
    QCOMPARE(viewport->groundMarksShown(), 0);
}

void TestWorkspaceWalkthrough::ground_a_known_length_and_a_tilt_come_back_with_the_project()
{
    // ⚑ Ground needs no region, nor does a known length (the whole image is
    // measured), so a project may hold either with nothing added. Found while
    // adding the perspective switch: the project opened its region only when it
    // was VALID, which takes an added shape, so ground or a known length alone
    // came back as nothing, and the reopened project aligned on the specimen.
    // Negative check: the old condition, red here on the ground.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("session_reference.tif")));
    CollapsibleSection *reference = sectionTitled(&window, QStringLiteral("Reference"));
    if (reference->isCollapsed())
        reference->findChild<QToolButton *>()->click();
    byVisibleText<QCheckBox>(&window, separateSessionsLabel())->click();

    auto *viewport = window.findChild<ImageViewport *>();
    const auto click = [viewport](double x, double y) {
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                          widgetPointForPixel(viewport, x, y));
    };
    actionLabelled(&window, QStringLiteral("Ground Rectangle"))->trigger();
    click(3, 3);
    click(46, 196);
    actionLabelled(&window, markKnownLengthLabel())->trigger();
    click(22, 24);
    click(214, 178);
    // The perspective switch, live under the sessions switch now that it is on.
    auto *tilt = byVisibleText<QCheckBox>(&window, perspectiveLabel());
    QVERIFY2(tilt && tilt->isEnabled(), "the perspective switch is not offered");
    tilt->click();
    QVERIFY(window.roi().hasGround() && window.roi().knownLength.isValid() && !window.roi().isValid());

    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("ground-only.svproj"));
    QVERIFY(window.saveProjectTo(path));

    const KnownLength marked = window.roi().knownLength;

    // New Project, then open it again in the same window: a second window
    // that opens an image dies with GLX BadAccess under xvfb.
    QAction *fresh = nullptr;
    for (QAction *action : window.menuBar()->actions().first()->menu()->actions()) {
        if (action->text().contains(QStringLiteral("New Project")))
            fresh = action;
    }
    QVERIFY(fresh);
    fresh->trigger();
    QVERIFY(!window.roi().hasGround() && !window.roi().knownLength.marked);
    QVERIFY(window.openProjectFrom(path));
    QVERIFY2(window.roi().hasGround(), "the ground did not come back with the project");
    QVERIFY2(window.roi().knownLength == marked, qPrintable(window.roi().knownLength.describe()));
    QVERIFY2(byVisibleText<QCheckBox>(&window, perspectiveLabel())->isChecked(),
             "the project reopened with the camera taken as level");
}

void TestWorkspaceWalkthrough::code_markers_are_marked_as_ground_and_aligned_on()
{
    // A bare bench with four printed markers on it, photographed again by a
    // camera set up anew: nothing to draw, one command.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("marker_reference.tif")));
    MessageReader warning;
    warning.arm();
    window.addTargetImages({fixture(QStringLiteral("marker_target.tif"))});
    CollapsibleSection *reference = sectionTitled(&window, QStringLiteral("Reference"));
    if (reference->isCollapsed())
        reference->findChild<QToolButton *>()->click();
    QAction *mark = actionLabelled(&window, markCodeMarkersLabel());
    QVERIFY(mark && !mark->isEnabled());
    byVisibleText<QCheckBox>(&window, separateSessionsLabel())->click();
    QVERIFY2(somethingOnScreenSays(&window, markCodeMarkersLabel()),
             "the switch's note does not say that code markers can be marked");

    actionLabelled(&window, QStringLiteral("Add Ellipse"))->trigger();
    auto *viewport = window.findChild<ImageViewport *>();
    for (const QPoint &at : {QPoint(80, 60), QPoint(160, 140)})
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                          widgetPointForPixel(viewport, at.x(), at.y()));
    // A subset of 41 px is wider than a marker with its border.
    controlLabelled<QSpinBox>(&window, QStringLiteral("Subset radius"))->setValue(20);
    mark->trigger();
    QVERIFY(logView(&window)->toPlainText().contains(QStringLiteral("Marked code markers 3, 7, 11 and 19")));
    bool listed = false;
    for (QTreeWidget *tree : window.findChildren<QTreeWidget *>())
        listed = listed || !tree->findItems(QStringLiteral("Aligns on code markers 3, 7, 11 and 19"),
                                            Qt::MatchExactly | Qt::MatchRecursive).isEmpty();
    QVERIFY2(listed, "the project list does not say what the target will be aligned on");
    // Again, and nothing is marked twice.
    mark->trigger();
    QVERIFY(logView(&window)->toPlainText().contains(QStringLiteral("Already on ground: 3, 7, 11 and 19")));

    QAction *run = actionLabelled(&window, QStringLiteral("Run Correlation"));
    run->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(run->isEnabled(), 60000);
    QVERIFY2(logView(&window)->toPlainText().contains(QStringLiteral("Aligned on code markers 3, 7, 11 and 19")),
             qPrintable(logView(&window)->toPlainText()));

    // And the two photographs, to be looked at one over the other.
    QAction *look = actionLabelled(&window, QStringLiteral("Flip Between Photographs"));
    QVERIFY(look && look->isEnabled());
    look->trigger();
    auto *pair = window.findChild<FlipWindow *>();
    QVERIFY(pair && pair->isVisible());
    QVERIFY(somethingOnScreenSays(pair, QStringLiteral("Reference, marker_reference.tif")));
    const QImage before = pair->picture();
    byVisibleText<QPushButton>(pair, QStringLiteral("Flip (space)"))->click();
    QVERIFY(somethingOnScreenSays(pair, QStringLiteral("marker_target.tif")));
    QVERIFY(somethingOnScreenSays(pair, QStringLiteral("For looking only")));
    QCOMPARE(pair->picture().size(), before.size());
    // Marker 11's black frame, by its left side: in the same place in both.
    QVERIFY(qGray(before.pixel(15, 172)) < 80 && qGray(pair->picture().pixel(15, 172)) < 80);
    QVERIFY(qGray(before.pixel(9, 172)) > 180 && qGray(pair->picture().pixel(9, 172)) > 180);
    // The result discarded, and it does not go on showing what it was measured from.
    actionLabelled(&window, QStringLiteral("Clear ROI"))->trigger();
    QVERIFY(pair->picture().isNull());
}

void TestWorkspaceWalkthrough::a_tilted_camera_is_fitted_where_the_screen_says()
{
    // A target from a camera that also tilted. Everything here is something
    // the screen said: the perspective switch sits under the sessions switch,
    // greyed until that is on; its note says it needs ground, and after ground
    // is marked, which shape function to use with it; the run's log says the
    // camera was fitted as tilted. Negative checks (2026-10-17), each red here:
    // the switch live with the sessions off; the note not saying it needs
    // ground; the run never handed the setting.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("session_reference.tif")));
    MessageReader warning;
    warning.arm();
    window.addTargetImages({fixture(QStringLiteral("session_tilted_target.tif"))});

    CollapsibleSection *reference = sectionTitled(&window, QStringLiteral("Reference"));
    if (reference->isCollapsed())
        reference->findChild<QToolButton *>()->click();
    auto *tilt = byVisibleText<QCheckBox>(&window, perspectiveLabel());
    QVERIFY2(tilt, "nothing on the panel fits a tilted camera");
    QVERIFY(!tilt->isEnabled());
    byVisibleText<QCheckBox>(&window, separateSessionsLabel())->click();
    QVERIFY(tilt->isEnabled());
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("Perspective needs ground marked")),
             "the switch does not say it needs ground");

    auto *viewport = window.findChild<ImageViewport *>();
    const auto click = [viewport](double x, double y) {
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                          widgetPointForPixel(viewport, x, y));
    };
    for (const QRect &band : {QRect(QPoint(3, 3), QPoint(46, 196)),
                              QRect(QPoint(194, 3), QPoint(236, 196))}) {
        actionLabelled(&window, QStringLiteral("Ground Rectangle"))->trigger();
        click(band.left(), band.top());
        click(band.right(), band.bottom());
    }
    actionLabelled(&window, QStringLiteral("Add Ellipse"))->trigger();
    click(80, 60);
    click(160, 140);
    tilt->click();
    QVERIFY2(somethingOnScreenSays(&window, QStringLiteral("Use the second-order shape function")),
             "the switch does not say which shape function to use with it");
    auto *shape = controlLabelled<QComboBox>(&window, QStringLiteral("Shape function"));
    shape->setCurrentIndex(shape->findData(2));

    QAction *run = actionLabelled(&window, QStringLiteral("Run Correlation"));
    run->trigger();
    QVERIFY(QTest::qWaitFor([&window] { return window.measuredFrames() >= 1; }, 120000));
    QVERIFY(QTest::qWaitFor([run] { return run->isEnabled(); }, 120000));
    QVERIFY(window.lastResult().alignment.perspective);
    const QString logged = logView(&window)->toPlainText();
    QVERIFY2(logged.contains(QStringLiteral("as a camera tilted between the sessions"))
                 && logged.contains(QStringLiteral("Homography from reference to target pixels")),
             qPrintable(logged));
    QVERIFY(!logged.contains(QStringLiteral("cannot follow the camera's tilt")));

    // Not asked for, the run finds the tilt itself and says so.
    auto *automatic = byVisibleText<QCheckBox>(&window, tiltAutomaticLabel());
    QVERIFY(automatic && automatic->isChecked() && !automatic->isEnabled());
    tilt->click();
    QVERIFY(automatic->isEnabled());
    QVERIFY(somethingOnScreenSays(&window, QStringLiteral("unless the ground shows")));
    run->trigger();
    QVERIFY(!run->isEnabled());
    QVERIFY(QTest::qWaitFor([run] { return run->isEnabled(); }, 120000));
    QVERIFY(window.lastResult().alignment.tiltFound);
    QVERIFY(logView(&window)->toPlainText().contains(
        QStringLiteral("SurView found the tilt from the ground")));
}

void TestWorkspaceWalkthrough::the_separate_sessions_switch_is_saved_with_the_project()
{
    // A run setting, so it belongs to the project. On is not the default, so a
    // switch read or restored as its default cannot pass.
    MainWindow window;
    window.openReferenceImage(fixture(QStringLiteral("session_reference.tif")));
    auto *sessions = byVisibleText<QCheckBox>(&window, separateSessionsLabel());
    QVERIFY(sessions);
    sessions->setChecked(true);

    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("sessions.svproj"));
    QVERIFY(window.saveProjectTo(path));

    MainWindow other;
    auto *otherSessions = byVisibleText<QCheckBox>(&other, separateSessionsLabel());
    QVERIFY(!otherSessions->isChecked());
    QVERIFY(other.openProjectFrom(path));
    QVERIFY2(otherSessions->isChecked(), "the project reopened with the sessions treated as one");
}

void TestWorkspaceWalkthrough::a_folded_section_still_governs_the_run()
{
    // ⚑ THE CASE THAT MAKES FOLDING SAFE. Hiding a control does not change it,
    // and must not: a run measured under settings that are out of sight is
    // still measured under those settings. The opposite mistake -- a folded
    // section quietly ceasing to apply -- would be the worst defect this
    // application can have, a run conducted under settings nobody chose.
    MainWindow window;
    window.resize(1200, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});
    controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"))->setValue(20);

    auto *radius = controlLabelled<QSpinBox>(&window, QStringLiteral("Subset radius"));
    radius->setValue(12);
    for (CollapsibleSection *section : window.findChildren<CollapsibleSection *>())
        section->setCollapsed(true);

    QAction *run = actionLabelled(&window, QStringLiteral("Run Correlation"));
    QVERIFY(waitForEnabled(run));
    run->trigger();
    QVERIFY2(QTest::qWaitFor([&window] { return window.measuredFrames() >= 1; }, 120000),
             "the run measured nothing");

    const CorrelationResult &result = window.lastResult();
    QVERIFY2(result.converged > 0, "a run under folded settings measured nothing");
    QVERIFY2(result.strainRequested,
             "the folded Strain section stopped being asked for");
    QVERIFY2(result.strainFitted > 0, "no strain was fitted under folded settings");
}

void TestWorkspaceWalkthrough::the_region_says_it_can_be_adjusted_where_the_panel_can_show_it()
{
    // ⚑ A CAPABILITY NOBODY CAN SEE IS ONE THIS PROJECT TREATS AS ABSENT. The
    // corners of a committed region can be dragged, the handles look grabbable
    // and the cursor changes over one - but a reader has to be over a corner
    // already to learn any of that, so the project tree is what says so.
    //
    // ⚑ AND IT HAS TO FIT. Written as one line the sentence was the half the
    // panel threw away: at the dock's own width the item elided to "Region of
    // interest - drawn by hand, 4 corn...", and the comment beside the code
    // claimed the tree told the reader something the screen did not. Found by
    // driving the application and looking at it, 2026-09-11.
    //
    // This case cannot see an elision - the text is in the item either way -
    // so it pins the property that MAKES the sentence survivable: the
    // affordance is an item of its own, short, rather than a tail on a line
    // that also carries the facts. A line long enough to be elided is a line
    // this rule has stopped protecting.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));

    auto *viewport = window.findChild<ImageViewport *>();
    const QPoint centre(viewport->width() / 2, viewport->height() / 2);
    actionLabelled(&window, QStringLiteral("Add Polygon"))->trigger();
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, centre);
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, centre + QPoint(60, 0));
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, centre + QPoint(60, 40));
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, centre + QPoint(0, 40));
    byVisibleText<QPushButton>(viewport, QStringLiteral("Close shape"))->click();

    QTreeWidgetItem *region = nullptr;
    for (QTreeWidget *tree : window.findChildren<QTreeWidget *>()) {
        for (int i = 0; i < tree->topLevelItemCount(); i++) {
            QTreeWidgetItem *top = tree->topLevelItem(i);
            if (top->text(0).startsWith(QStringLiteral("Region of interest")))
                region = top;
        }
    }
    QVERIFY2(region, "the project does not list the region of interest at all");

    QStringList lines;
    for (int c = 0; c < region->childCount(); c++)
        lines << region->child(c)->text(0);

    // ⚑ ALL THREE GESTURES, each in words. Moving a corner, adding one and
    // taking one out are three different things a region answers to, and not
    // one of them is visible on the image: a reader has no reason to try an
    // edge or a right-click unless the panel says so.
    for (const QString &gesture : {QStringLiteral("drag"),
                                   QStringLiteral("add a corner"),
                                   QStringLiteral("take it out")}) {
        QVERIFY2(!lines.filter(gesture, Qt::CaseInsensitive).isEmpty(),
                 qPrintable(QStringLiteral("nothing under the region mentions "
                                           "\"%1\"; it lists: %2")
                                .arg(gesture)
                                .arg(lines.join(QStringLiteral(" | ")))));
    }

    // ⚑ Expanded, not folded. A hint behind a disclosure arrow is a hint nobody
    // has, which is the same rule the Analysis panel follows for a section that
    // acts.
    QVERIFY2(region->isExpanded(),
             "the region's own lines are folded away, so the affordance is "
             "hidden behind a disclosure arrow");

    // And the parent stays short enough for a dock to show it. The number is
    // the dock's own order of magnitude rather than a measured pixel width:
    // what is being prevented is a line that grows until the panel eats its
    // tail, which is exactly what happened.
    QVERIFY2(region->text(0).size() < 60,
             qPrintable(QStringLiteral("the region's line is %1 characters and "
                                       "will be elided by the dock: %2")
                            .arg(region->text(0).size())
                            .arg(region->text(0))));
}

void TestWorkspaceWalkthrough::a_corner_can_be_added_to_an_edge_and_taken_out_again_on_the_image()
{
    // ⚑ ONE CORNER TOO FEW USED TO COST THE WHOLE BOUNDARY. Moving a corner was
    // the only edit a committed region allowed, so following a curve a little
    // better, or working round a fixture that turned out to be in shot, meant
    // placing every corner again from the first.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));

    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Add Polygon"))->trigger();
    for (const QPoint &pixel : {QPoint(60, 50), QPoint(170, 50),
                                QPoint(170, 110), QPoint(60, 110)}) {
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                          widgetPointForPixel(viewport, pixel.x(), pixel.y()));
    }
    byVisibleText<QPushButton>(viewport, QStringLiteral("Close shape"))->click();
    QCOMPARE(outlineOf(window.roi()).size(), 4);

    // The screen has to say both gestures are possible before a test may use
    // them, which is the rule this whole suite is written under.
    const QString said = projectLine(&window, QStringLiteral("Region of interest"));
    QVERIFY2(said.contains(QStringLiteral("add a corner"), Qt::CaseInsensitive),
             qPrintable(said));
    QVERIFY2(said.contains(QStringLiteral("take it out"), Qt::CaseInsensitive),
             qPrintable(said));

    // Halfway down the right-hand edge, which is far from both of its ends -
    // the reason the viewport asks which EDGE is under the pointer rather than
    // which corner is nearest.
    const QPoint onTheEdge = widgetPointForPixel(viewport, 170, 80);
    QTest::mouseDClick(viewport, Qt::LeftButton, Qt::NoModifier, onTheEdge);
    QTest::qWait(50);

    const RegionOfInterest grown = window.roi();
    QCOMPARE(outlineOf(grown).size(), 5);
    // ⚑ In the ring's own order, between the corners whose edge it was placed
    // on. Appended at the end instead, the boundary crosses itself and what
    // counts as inside stops meaning what the reader drew.
    QCOMPARE(outlineOf(grown).at(1), QPoint(170, 50));
    QCOMPARE(outlineOf(grown).at(3), QPoint(170, 110));
    QVERIFY2(qAbs(outlineOf(grown).at(2).x() - 170) <= 2
                 && qAbs(outlineOf(grown).at(2).y() - 80) <= 2,
             qPrintable(QStringLiteral("the new corner landed at %1,%2")
                            .arg(outlineOf(grown).at(2).x())
                            .arg(outlineOf(grown).at(2).y())));

    // And out again, on the corner itself.
    QTest::mouseClick(viewport, Qt::RightButton, Qt::NoModifier, onTheEdge);
    QTest::qWait(50);
    QCOMPARE(outlineOf(window.roi()).size(), 4);
}

void TestWorkspaceWalkthrough::a_refusal_to_remove_a_corner_does_not_take_the_picture_with_it()
{
    // ⚑ WRITTEN BECAUSE THE FIRST VERSION DID EXACTLY THAT. The refusal was
    // reported through ImageViewport::showMessage(), which is the viewport's
    // EMPTY-STATE text: it tears down the image and the boundary with it,
    // because a message there means there are no pixels to show. Right-clicking
    // the third corner of a triangle wiped the specimen off the screen.
    //
    // Found by driving the application and looking at it. No assertion about
    // the region would have noticed: the region was correctly left alone.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));

    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Add Polygon"))->trigger();
    for (const QPoint &pixel : {QPoint(60, 50), QPoint(170, 50), QPoint(60, 110)}) {
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                          widgetPointForPixel(viewport, pixel.x(), pixel.y()));
    }
    byVisibleText<QPushButton>(viewport, QStringLiteral("Close shape"))->click();
    QCOMPARE(outlineOf(window.roi()).size(), 3);

    QTest::mouseClick(viewport, Qt::RightButton, Qt::NoModifier,
                      widgetPointForPixel(viewport, 170, 50));
    QTest::qWait(50);

    // The corner stays, because three is the fewest that enclose anything.
    QCOMPARE(outlineOf(window.roi()).size(), 3);

    // ⚑ And so does everything else on screen. The image is still there, and
    // the boundary is still drawn over it.
    QVERIFY2(viewport->record().isValid(),
             "the refusal took the image off the screen with it");
    QVERIFY2(window.roi().isValid(),
             "the refusal cleared the region it had just declined to change");

    // The reader is told why, rather than left with a gesture that appears to
    // do nothing.
    auto *log = window.findChild<QPlainTextEdit *>();
    QVERIFY(log);
    QVERIFY2(log->toPlainText().contains(QStringLiteral("three corners"),
                                         Qt::CaseInsensitive),
             qPrintable(log->toPlainText()));
}

void TestWorkspaceWalkthrough::a_click_beside_a_corner_that_moves_nothing_keeps_the_measured_field()
{
    // Found by the masking walkthrough, 2026-10-11: a click to pin the reading
    // beside a cut -- exactly where a reader looks once cuts are masked -- fell
    // within reach of the cut's corner, started a corner drag, and on release
    // announced the region as adjusted although no corner had moved. The
    // measured field was then discarded as "measured over a different region".
    // A click that moves nothing is a click, as it already is for moving the
    // whole region.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    window.addTargetImages({fixture(QStringLiteral("shift_target.tif"))});

    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Add Polygon"))->trigger();
    for (const QPoint &pixel : {QPoint(40, 40), QPoint(180, 40),
                                QPoint(180, 120), QPoint(40, 120)}) {
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                          widgetPointForPixel(viewport, pixel.x(), pixel.y()));
    }
    byVisibleText<QPushButton>(viewport, QStringLiteral("Close shape"))->click();
    const RegionOfInterest before = window.roi();

    actionLabelled(&window, QStringLiteral("Run Correlation"))->trigger();
    QVERIFY(QTest::qWaitFor([viewport] { return viewport->hasField(); }, 120000));
    QTest::qWait(300);
    const QString logBefore = logView(&window)->toPlainText();

    // On the corner itself, without moving.
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                      widgetPointForPixel(viewport, 40, 40));
    QTest::qWait(50);

    QCOMPARE(outlineOf(window.roi()), outlineOf(before));
    QVERIFY2(viewport->hasField(), "a click that moved nothing discarded the measured field");
    QVERIFY2(!logView(&window)->toPlainText().mid(logBefore.size())
                  .contains(QStringLiteral("adjusted")),
             "a click that moved nothing was logged as a region adjustment");
}

void TestWorkspaceWalkthrough::a_region_moves_bodily_while_a_click_inside_it_still_pins_a_reading()
{
    // The last edit a boundary could not take: a region the right SHAPE in the
    // wrong PLACE had to be dragged corner by corner, and distorted on the way.
    //
    // ⚑ THE GESTURE IS SHARED, and that is the whole difficulty. A press inside
    // the boundary already meant "pin the reading here", so the two are told
    // apart by whether the hand actually moved. Without that, every attempt to
    // pin a reading inside the region would nudge the boundary by a pixel or
    // two - the sort of damage nobody notices until a run reports a different
    // field from the one before it.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));

    auto *viewport = window.findChild<ImageViewport *>();
    actionLabelled(&window, QStringLiteral("Add Polygon"))->trigger();
    for (const QPoint &pixel : {QPoint(60, 50), QPoint(170, 50),
                                QPoint(170, 110), QPoint(60, 110)}) {
        QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier,
                          widgetPointForPixel(viewport, pixel.x(), pixel.y()));
    }
    byVisibleText<QPushButton>(viewport, QStringLiteral("Close shape"))->click();
    const RegionOfInterest before = window.roi();
    QCOMPARE(outlineOf(before).size(), 4);

    // The screen says so before the test does it.
    QVERIFY2(projectLine(&window, QStringLiteral("Region of interest"))
                 .contains(QStringLiteral("move the whole region"), Qt::CaseInsensitive),
             qPrintable(projectLine(&window, QStringLiteral("Region of interest"))));

    // ⚑ A CLICK INSIDE IT FIRST, which must leave the boundary exactly where it
    // is and pin a reading instead. This is the half that a move done without a
    // threshold would break, and it is checked BEFORE the move so a broken
    // threshold cannot be hidden by the drag that follows.
    const QPoint middle = widgetPointForPixel(viewport, 115, 80);
    QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, middle);
    QTest::qWait(50);
    QCOMPARE(outlineOf(window.roi()), outlineOf(before));
    QVERIFY2(pointPanelText(&window).contains(QStringLiteral("pinned"),
                                              Qt::CaseInsensitive),
             qPrintable(pointPanelText(&window)));

    // ⚑ AND A CLICK THAT WOBBLES, which is the only kind a hand makes. A
    // synthetic click sends press and release at one position with nothing in
    // between, so it never consults the threshold at all and cannot tell a
    // sound one from none: with the threshold removed, the click above still
    // passed. Two pixels of tremor is what a real click carries, and it has to
    // still be a click.
    //
    // It lands on the same pixel, so it RELEASES the pin it just set - which is
    // the panel's own rule, and is why the reading is checked before this.
    QTest::mousePress(viewport, Qt::LeftButton, Qt::NoModifier, middle);
    QTest::mouseMove(viewport, middle + QPoint(2, 1));
    QTest::qWait(20);
    QTest::mouseRelease(viewport, Qt::LeftButton, Qt::NoModifier, middle + QPoint(2, 1));
    QTest::qWait(50);
    QVERIFY2(outlineOf(window.roi()) == outlineOf(before),
             "a click with a couple of pixels of tremor in it dragged the whole "
             "region, which is how a boundary moves without anyone meaning it to");

    // And now a drag, which moves every corner by the same amount.
    const QPoint to = widgetPointForPixel(viewport, 135, 90);
    QTest::mousePress(viewport, Qt::LeftButton, Qt::NoModifier, middle);
    QTest::mouseMove(viewport, to);
    QTest::qWait(30);
    QTest::mouseRelease(viewport, Qt::LeftButton, Qt::NoModifier, to);
    QTest::qWait(50);

    const RegionOfInterest after = window.roi();
    QCOMPARE(outlineOf(after).size(), outlineOf(before).size());

    const QPoint shift = outlineOf(after).at(0) - outlineOf(before).at(0);
    QVERIFY2(!shift.isNull(), "the region did not move at all");
    for (int i = 1; i < outlineOf(after).size(); i++) {
        QVERIFY2(outlineOf(after).at(i) - outlineOf(before).at(i) == shift,
                 qPrintable(QStringLiteral("corner %1 moved by %2,%3 while the "
                                           "first moved by %4,%5: the region was "
                                           "distorted rather than moved")
                                .arg(i)
                                .arg((outlineOf(after).at(i) - outlineOf(before).at(i)).x())
                                .arg((outlineOf(after).at(i) - outlineOf(before).at(i)).y())
                                .arg(shift.x()).arg(shift.y())));
    }
}

void TestWorkspaceWalkthrough::the_speckle_estimate_describes_the_image_and_radius_in_force()
{
    // ⚑ THE ESTIMATE IS CACHED, AND A STALE ONE IS WORSE THAN A SLOW ONE. What
    // it costs is a gradient pass over the whole image, which depends on the
    // image and the subset radius and not at all on the region - so the image
    // is prepared once and every boundary asks the same prepared field.
    // Recomputed per edit it froze the window for about a second each time a
    // corner moved, which with four editing gestures is a stall a reader meets
    // constantly.
    //
    // The risk that buys is staleness: a panel describing the speckle of an
    // image that is no longer on screen, in a sentence that looks exactly like
    // a true one. That is what this case is for.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    const QString speckled = visibleText(&window);
    QVERIFY2(speckled.contains(QStringLiteral("should resolve"), Qt::CaseInsensitive),
             qPrintable(speckled));

    // ⚑ The radius is half of what the preparation depends on. Changed, the
    // estimate has to be recomputed rather than answered from the windows of
    // the old one - a subset of a different size sees different speckle.
    auto *radius = controlLabelled<QSpinBox>(&window, QStringLiteral("Subset radius"));
    QVERIFY(radius);
    const int wider = radius->value() * 2;
    radius->setValue(wider);
    QTest::qWait(50);
    const QString atWiderRadius = visibleText(&window);
    QVERIFY2(atWiderRadius.contains(QString::number(wider)), qPrintable(atWiderRadius));

    // ⚑ THE RESOLUTION ITSELF, not the sentence. The sentence names the radius
    // from the control, so it changes whether or not the estimate behind it
    // did - comparing the whole text passed happily against a field that was
    // never rebuilt, which is exactly the lie: a figure computed for a 16 px
    // subset, printed beside the words "32 px subset". The number is what has
    // to move.
    static const QRegularExpression resolves(
        QStringLiteral("resolve about ([0-9.eE+-]+) px"));
    const QRegularExpressionMatch before = resolves.match(speckled);
    const QRegularExpressionMatch after = resolves.match(atWiderRadius);
    QVERIFY2(before.hasMatch() && after.hasMatch(),
             qPrintable(speckled + QStringLiteral("\n--\n") + atWiderRadius));
    QVERIFY2(before.captured(1) != after.captured(1),
             qPrintable(QStringLiteral("the resolution stayed at %1 px when the "
                                       "subset radius doubled, so it is being "
                                       "answered from the windows of the old one")
                            .arg(before.captured(1))));

    // ⚑ And the other half: a different reference image. A blank frame carries
    // no speckle at all, so a panel still describing the speckled one is caught
    // by what it says rather than by a number nobody can check.
    window.openReferenceImage(fixture(QStringLiteral("flat_frame.tif")));
    QTest::qWait(50);
    const QString flat = visibleText(&window);
    QVERIFY2(!flat.contains(QStringLiteral("should resolve"), Qt::CaseInsensitive),
             qPrintable(QStringLiteral("a frame with no gradient at all is still "
                                       "described as resolving something, which "
                                       "means the panel is describing the image "
                                       "before it:\n%1").arg(flat)));
    QVERIFY2(flat.contains(QStringLiteral("speckle"), Qt::CaseInsensitive),
             qPrintable(flat));
}


namespace {

// Opens File > Settings the way a reader would, and returns the window it opened.
QDialog *openSettings(MainWindow *window)
{
    QAction *action = menuActionLabelled(window, QStringLiteral("Settings"));
    if (!action)
        return nullptr;
    action->trigger();
    for (QDialog *dialog : window->findChildren<QDialog *>()) {
        if (dialog->isVisible() && dialog->windowTitle().contains(QStringLiteral("Settings")))
            return dialog;
    }
    return nullptr;
}

// The Settings window's row for one setting: its label, the value a new project
// starts at, and SurView's own. Empty when there is no such row.
QStringList settingsRow(QDialog *dialog, const QString &label)
{
    for (QTreeWidget *tree : dialog->findChildren<QTreeWidget *>()) {
        for (QTreeWidgetItemIterator it(tree); *it; ++it) {
            if ((*it)->text(0) == label)
                return {(*it)->text(0), (*it)->text(1), (*it)->text(2)};
        }
    }
    return {};
}

QAction *newProjectAction(MainWindow *window)
{
    return menuActionLabelled(window, QStringLiteral("New Project"));
}

} // namespace

void TestWorkspaceWalkthrough::the_settings_window_is_on_the_file_menu_and_names_every_default()
{
    // There was no Settings window at all. It holds what a NEW project starts
    // from; every run setting is still edited in the Analysis panel and saved
    // with the project, so the window names, for each line, the panel section and
    // control a reader would change.
    //
    // Written red first with the five cases after it (2026-10-11). NEGATIVE
    // CHECKS across them: New Project ignoring the defaults (new project, and
    // restoring); the window ignoring them at startup (opened project, starts
    // from, damaged); defaults applied over an opened project (opened project);
    // a damaged file neither logged nor shown (damaged); differences not logged
    // (starts from); Restore offered with nothing to restore (restoring); the
    // window not redrawn after keeping, and SurView's own column showing the
    // saved value (new project). This case found that the menu helper matched
    // the text with its mnemonic marker in it, which no reader sees.
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QDialog *settings = openSettings(&window);
    QVERIFY2(settings, "there is no Settings window on the menus");
    QVERIFY(somethingOnScreenSays(settings, QStringLiteral("new project")));
    QVERIFY2(somethingOnScreenSays(settings, QStringLiteral("keeps the settings it was saved with")),
             "the window does not say that an opened project keeps its own settings");
    QVERIFY2(somethingOnScreenSays(settings, QStringLiteral("Analysis panel")),
             "the window does not say where a setting is changed");

    const QVector<SettingLine> lines = settingLines(RunDefaults());
    for (const SettingLine &line : lines) {
        const QStringList row = settingsRow(settings, line.label);
        QVERIFY2(!row.isEmpty(), qPrintable(QStringLiteral("no row for ") + line.label));
        QCOMPARE(row[1], line.value);

        // Each label is the panel's own, so the line names a control that exists,
        // and the value reads as that control shows it. The screenshot pass found
        // "10" here beside "10 iterations" on the panel, for one number; written
        // after it, this went red on three correlation thresholds missing their
        // "zncc" prefix, which the screenshot had not reached.
        QWidget *control = controlLabelled<QWidget>(&window, line.label);
        QCheckBox *box = byVisibleText<QCheckBox>(&window, line.label);
        QVERIFY2(control || box, qPrintable(QStringLiteral("the Analysis panel has no control called ")
                                            + line.label));
        QString shown;
        if (auto *spin = qobject_cast<QAbstractSpinBox *>(control))
            shown = spin->text();
        else if (auto *combo = qobject_cast<QComboBox *>(control))
            shown = combo->currentText();
        else if (box)
            shown = box->isChecked() ? QStringLiteral("on") : QStringLiteral("off");
        QCOMPARE(row[1], shown);
        bool sectionExists = false;
        for (QToolButton *header : window.findChildren<QToolButton *>())
            sectionExists |= header->text().startsWith(line.section);
        QVERIFY2(sectionExists, qPrintable(QStringLiteral("no panel section called ") + line.section));
    }
    QVERIFY2(somethingOnScreenSays(settings, QStringLiteral("SurView's own")),
             "with nothing saved, the window does not say SurView's own defaults apply");
}

void TestWorkspaceWalkthrough::a_new_project_starts_from_the_defaults_saved_in_settings()
{
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto *radius = controlLabelled<QSpinBox>(&window, QStringLiteral("Subset radius"));
    auto *step = controlLabelled<QSpinBox>(&window, QStringLiteral("Grid step"));
    QVERIFY(radius && step);
    radius->setValue(23);
    step->setValue(9);

    QDialog *settings = openSettings(&window);
    QVERIFY(settings);
    QPushButton *use = byVisibleText<QPushButton>(settings, QStringLiteral("Use the current"));
    QVERIFY2(use, "the window offers no way to keep the current settings as the defaults");
    use->click();

    // The window shows both values, so a changed default is never silent.
    QCOMPARE(settingsRow(settings, QStringLiteral("Subset radius")),
             QStringList({QStringLiteral("Subset radius"), QStringLiteral("23 px"),
                          QStringLiteral("16 px")}));
    QVERIFY2(somethingOnScreenSays(settings, QStringLiteral("2 settings differ")),
             "the window does not count the defaults that differ from SurView's own");

    radius->setValue(30);
    step->setValue(4);
    newProjectAction(&window)->trigger();
    QCOMPARE(radius->value(), 23);
    QCOMPARE(step->value(), 9);
}

void TestWorkspaceWalkthrough::a_project_that_is_opened_keeps_its_own_settings_whatever_the_defaults()
{
    // One person's defaults must never change another person's measurement.
    MainWindow window;
    window.openReferenceImage(fixture(QStringLiteral("shift_reference.tif")));
    controlLabelled<QSpinBox>(&window, QStringLiteral("Subset radius"))->setValue(19);
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("session.svproj"));
    QVERIFY(window.saveProjectTo(path));

    RunDefaults defaults;
    defaults.settings.subsetRadius = 27;
    QCOMPARE(saveDefaults(defaultsPath(), defaults), QString());

    MainWindow other;
    QCOMPARE(controlLabelled<QSpinBox>(&other, QStringLiteral("Subset radius"))->value(), 27);
    QVERIFY(other.openProjectFrom(path));
    QCOMPARE(controlLabelled<QSpinBox>(&other, QStringLiteral("Subset radius"))->value(), 19);
}

void TestWorkspaceWalkthrough::restoring_surview_s_own_defaults_is_offered_and_takes_effect()
{
    RunDefaults defaults;
    defaults.settings.subsetRadius = 27;
    QCOMPARE(saveDefaults(defaultsPath(), defaults), QString());

    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QDialog *settings = openSettings(&window);
    QVERIFY(settings);
    QPushButton *restore = byVisibleText<QPushButton>(settings, QStringLiteral("Restore SurView's own"));
    QVERIFY2(restore && restore->isEnabled(), "there is no way back to SurView's own defaults");
    restore->click();

    QCOMPARE(settingsRow(settings, QStringLiteral("Subset radius"))[1], QStringLiteral("16 px"));
    QVERIFY2(!restore->isEnabled(), "restoring is still offered with nothing to restore");
    newProjectAction(&window)->trigger();
    QCOMPARE(controlLabelled<QSpinBox>(&window, QStringLiteral("Subset radius"))->value(), 16);
}

void TestWorkspaceWalkthrough::a_window_that_starts_from_saved_defaults_says_which_differ()
{
    // A window that starts with a 27 px subset because of a choice made weeks ago
    // reads exactly like one starting with SurView's own, unless it says so.
    RunDefaults defaults;
    defaults.settings.subsetRadius = 27;
    QCOMPARE(saveDefaults(defaultsPath(), defaults), QString());

    MainWindow window;
    const QString log = logView(&window)->toPlainText();
    QVERIFY2(log.contains(QStringLiteral("Subset radius 27 px (SurView's own 16 px)")),
             qPrintable(log));
    QVERIFY2(log.contains(QStringLiteral("File > Settings")), qPrintable(log));
}

void TestWorkspaceWalkthrough::a_damaged_defaults_file_is_reported_rather_than_used()
{
    {
        QFile file(defaultsPath());
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{ not json");
    }
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QCOMPARE(controlLabelled<QSpinBox>(&window, QStringLiteral("Subset radius"))->value(), 16);
    QVERIFY2(logView(&window)->toPlainText().contains(QStringLiteral("does not hold SurView defaults")),
             "a damaged defaults file was passed over in silence");
    QDialog *settings = openSettings(&window);
    QVERIFY(settings);
    QVERIFY2(somethingOnScreenSays(settings, QStringLiteral("does not hold SurView defaults")),
             "the Settings window does not say its file could not be used");
}

// From the menu to a window that says where to begin; what happens in it is
// test_calibration_window's.
void TestWorkspaceWalkthrough::the_calibration_window_opens_from_the_menu_and_says_where_to_begin()
{
    MainWindow window;
    QAction *action = menuActionLabelled(&window, QStringLiteral("Calibrate Two Cameras"));
    QVERIFY(action);
    QVERIFY(action->isEnabled());
    QVERIFY(!window.findChild<CalibrationWindow *>());
    action->trigger();
    auto *calibration = window.findChild<CalibrationWindow *>();
    QVERIFY(calibration);
    QVERIFY(calibration->isVisible());
    QVERIFY(byVisibleText<QPushButton>(calibration, QStringLiteral("Open Board File"))->isEnabled());
    QVERIFY(byVisibleText<QLabel>(calibration, QStringLiteral("PatternFab makes a board")));

    // What happens there is in the log too, and a second time it is the same
    // window with the work still in it.
    calibration->openBoard(fixture(QStringLiteral("board-CFAEF2C3.json")));
    bool logged = false;
    for (auto *text : window.findChildren<QPlainTextEdit *>())
        logged = logged || text->toPlainText().contains(QStringLiteral("board CFAEF2C3"));
    QVERIFY(logged);
    action->trigger();
    QCOMPARE(window.findChildren<CalibrationWindow *>().size(), 1);
}

QTEST_MAIN(TestWorkspaceWalkthrough)
#include "test_workspace_walkthrough.moc"
