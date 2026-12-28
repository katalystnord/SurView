#pragma once

#include <Qt>

// What the parts of MainWindow, one file for each subject, share about the project list.

// The region entry marks each shape line with its index.
constexpr int kShapeRole = Qt::UserRole + 41;

// Which record a project-tree item stands for, and which one of them, so a
// selection can be resolved back to the record it names.
constexpr int kRecordKindRole  = Qt::UserRole;
constexpr int kRecordIndexRole = Qt::UserRole + 1;
constexpr int kStateRole = Qt::UserRole + 40;      // of a photograph of a state: which state

enum RecordKind { None = 0, Reference = 1, Target = 2, Frame = 3, RightReference = 4, RightTarget = 5, StatePhoto = 6, SideRow = 7 };
