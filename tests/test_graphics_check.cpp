// What a computer without OpenGL 3.2 is told. The asking itself needs such a computer: tried by hand with
// MESA_GL_VERSION_OVERRIDE=2.1.
//
// NEGATIVE CHECKS (2026-12-27), three, each red: the second number not looked at (3.1 let through); looked at
// where the first is enough (4.0 refused); nothing opened, and a version 0.0 named.
#include "gui/GraphicsCheck.h"

#include <QtTest>

class TestGraphicsCheck : public QObject
{
    Q_OBJECT

private slots:
    void three_point_two_and_anything_newer_is_enough()
    {
        for (const auto &[major, minor] : {std::pair(3, 2), std::pair(3, 3), std::pair(4, 0), std::pair(4, 6)})
            QCOMPARE(graphicsProblem({true, major, minor, "a card"}), QString());
    }

    void less_is_refused_with_what_there_is()
    {
        for (const auto &[major, minor] : {std::pair(1, 1), std::pair(2, 9), std::pair(3, 1)}) {
            const QString said = graphicsProblem({true, major, minor, "GDI Generic"});
            QVERIFY2(said.contains(QString("offers %1.%2 (GDI Generic)").arg(major).arg(minor)) && said.contains("driver"), qPrintable(said));
        }
        QVERIFY(!graphicsProblem({true, 2, 1, {}}).contains("()"));
        const QString none = graphicsProblem({});
        QVERIFY(none.contains("does not offer it") && !none.contains("0.0"));
    }
};

QTEST_GUILESS_MAIN(TestGraphicsCheck)
#include "test_graphics_check.moc"
