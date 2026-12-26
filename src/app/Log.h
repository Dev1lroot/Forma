// SPDX-License-Identifier: AGPL-3.0-or-later
// Forma - the running log: what the program says (qDebug .. qCritical, with the
// time), what the user does (tools, undo steps, files) and, when it crashes, the
// signal, the step it was at, the memory it had and a backtrace. One file a run in <app data>/logs (the last 10
// kept), written line by line so nothing is lost when the program dies; stderr too. The log of a run that crashed, or
// was stopped because the computer ran out of memory, is copied to <app data>/crashes (the last 30 kept).
// The same file is shared by the ecosystem's Qt apps (Chroma has a copy).
#pragma once

#include <QString>

namespace forma::Log {

// Call once, before the QApplication (QCoreApplication's organisation and application names set).
void start();
// The run ended as it should (written as the last line; a log without it was a crash or a kill).
void finish();
QString file();     // this run's log
QString folder();   // where the logs are
// The run before this one did not end cleanly: its log, in the crashes' folder (empty when it did).
QString crashedRun();
QString crashFolder();
bool crashedForMemory();   // ...because the computer ran out of memory (stopped by the system, or it could get no more)

// What is being done, for the report should it crash there (kept, not written: cheap).
void doing(const char* what);

// Megabytes: what this program holds, what the computer still has (swap included), what it has in all. -1: not known.
// (low: about where Linux's out-of-memory guards begin to stop programs)
struct Memory {
    long mine = -1, free = -1, total = -1;
    bool low() const { return free >= 0 && total > 0 && free < total / 9; }
};
Memory memory();

} // namespace forma::Log
