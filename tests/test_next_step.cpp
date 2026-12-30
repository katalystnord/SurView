// The one thing the status bar says to do next.
//
// Negative checks, 2026-12-31: asking for the targets before asking for the reference, and
// offering to run where no target can be measured, each turned the case that says so red.

#include "core/NextStep.h"

#include <QTest>

class TestNextStep : public QObject
{
    Q_OBJECT

private slots:
    void an_empty_project_asks_for_the_reference_whatever_else_is_there()
    {
        WorkStands work;
        QVERIFY(nextStep(work).contains("reference image"));
        work.targets = 3;
        QVERIFY(nextStep(work).contains("import a reference image"));
    }

    void with_a_reference_it_asks_for_the_targets()
    {
        WorkStands work;
        work.reference = true;
        QVERIFY(nextStep(work).contains("target images"));
    }

    void targets_that_cannot_be_measured_are_said_and_a_run_is_not_offered()
    {
        WorkStands work;
        work.reference = true;
        work.targets = 2;
        QVERIFY(nextStep(work).contains("matches"));
        QVERIFY(!nextStep(work).contains("Next: "));
        work.cannot = "The right camera has no reference image.";
        QCOMPARE(nextStep(work), work.cannot);
    }

    void a_region_is_offered_and_not_demanded()
    {
        WorkStands work;
        work.reference = work.canRun = true;
        work.targets = 1;
        QVERIFY(nextStep(work).contains("or run over the whole image"));
        work.region = true;
        QCOMPARE(nextStep(work), QString("Next: run the correlation."));
    }

    void what_goes_on_now_comes_before_what_would_be_next()
    {
        WorkStands work;
        work.reference = work.canRun = work.region = true;
        work.targets = work.frames = 2;
        QVERIFY(nextStep(work).startsWith("Measured"));
        work.drawing = true;
        QVERIFY(nextStep(work).contains("shape being drawn"));
        work.running = true;
        QVERIFY(nextStep(work).startsWith("Measuring"));
    }
};

QTEST_APPLESS_MAIN(TestNextStep)
#include "test_next_step.moc"
