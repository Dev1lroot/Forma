// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Log.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QSysInfo>

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <mutex>

#if defined(__linux__) || defined(__APPLE__)
#include <execinfo.h>
#include <fcntl.h>
#include <unistd.h>
#define LOG_POSIX 1
#elif defined(_WIN32)
#include <windows.h>
#endif
#if defined(__linux__)
#include <cerrno>
#endif

namespace forma::Log {

namespace {

const char* kCleanEnd = "--- exit (clean) ---";
const char* kEndMark = "--- exit";   // (clean, or told to stop: not a crash)
const char* kLowMemory = "the computer was out of memory";   // (in the end mark: stopped for that)
const char* kNoMemory = "std::bad_alloc";
QString g_file, g_folder, g_crashFolder, g_crashed;
bool g_crashedForMemory = false;
char g_doing[160] = "";   // (plain memory: read by the crash handler)
int g_fd = -1;   // the log, written straight to the file: usable from the crash handler too
std::mutex g_mutex;

void writeRaw(const char* s, size_t n) {
#ifdef LOG_POSIX
    if (g_fd >= 0) {
        while (n > 0) {
            const ssize_t w = ::write(g_fd, s, n);
            if (w <= 0) break;
            s += w, n -= size_t(w);
        }
    }
#else
    (void)s, (void)n;
#endif
}

void writeLine(const QByteArray& line) {
    std::lock_guard<std::mutex> lock(g_mutex);
    writeRaw(line.constData(), size_t(line.size()));
#ifndef LOG_POSIX
    if (!g_file.isEmpty()) {
        QFile f(g_file);
        if (f.open(QIODevice::Append)) f.write(line);
    }
#endif
    std::fwrite(line.constData(), 1, size_t(line.size()), stderr);
}

void messageHandler(QtMsgType type, const QMessageLogContext& ctx, const QString& msg) {
    const char* level = type == QtDebugMsg ? "debug" : type == QtInfoMsg ? "info" : type == QtWarningMsg ? "WARNING"
                      : type == QtCriticalMsg ? "ERROR" : "FATAL";
    QByteArray line = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz")).toUtf8() + ' ' + level + "  " + msg.toUtf8();
    if (type >= QtWarningMsg && ctx.file) line += QByteArray("  (") + ctx.file + ':' + QByteArray::number(ctx.line) + ')';
    writeLine(line + '\n');
    if (type == QtFatalMsg) std::abort();   // (the crash handler writes the backtrace)
}

// ---- text and numbers in a signal handler: nothing that allocates or locks
struct Line {
    char s[640];
    size_t n = 0;
    Line& operator<<(const char* t) {
        while (*t && n < sizeof s) s[n++] = *t++;
        return *this;
    }
    Line& operator<<(long v) {
        char d[24];
        int k = 0;
        if (v < 0) *this << "-", v = -v;
        do d[k++] = char('0' + v % 10), v /= 10;
        while (v && k < 20);
        while (k && n < sizeof s) s[n++] = d[--k];
        return *this;
    }
};

#if defined(__linux__)
// The number after `key` in a /proc file's text.
long after(const char* text, const char* key) {
    const char* p = std::strstr(text, key);
    if (!p) return -1;
    p += std::strlen(key);
    while (*p == ' ' || *p == '\t') ++p;
    long v = 0;
    while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0');
    return v;
}
bool slurp(const char* path, char* buf, size_t size) {
    const int fd = ::open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    size_t n = 0;
    for (ssize_t r; n + 1 < size && (r = ::read(fd, buf + n, size - 1 - n)) > 0;) n += size_t(r);
    ::close(fd);
    buf[n] = 0;
    return n > 0;
}
#endif

Line whereItWas() {   // the step and the memory, for a report
    Line l;
    if (g_doing[0]) l << "last step begun: " << g_doing << "\n";
    const Memory m = memory();
    if (m.mine >= 0) l << "memory: " << m.mine << " MB held by this program, " << m.free << " of " << m.total << " MB free (with swap)\n";
    return l;
}

#ifdef LOG_POSIX
void stopHandler(int sig) {   // told to stop (logout, kill, Ctrl+C): not a crash
    const int e = errno;
    // An out-of-memory guard (earlyoom, systemd-oomd) stops programs the same way: told apart by there being none left.
    const bool low = sig == SIGTERM && memory().low();
    Line l = whereItWas();
    l << (sig == SIGTERM ? "--- exit (SIGTERM: told to stop" : sig == SIGHUP ? "--- exit (SIGHUP: session closed" : "--- exit (SIGINT: interrupted");
    if (low) l << "; " << kLowMemory;
    l << ") ---\n";
    writeRaw(l.s, l.n);
    errno = e;
    std::signal(sig, SIG_DFL);
    std::raise(sig);
}

void crashHandler(int sig) {
    // only what is safe in a signal handler: write(2) and backtrace_symbols_fd
    const char* name = sig == SIGSEGV ? "SIGSEGV (bad memory access)" : sig == SIGABRT ? "SIGABRT (aborted)"
                     : sig == SIGFPE ? "SIGFPE (arithmetic error)" : sig == SIGILL ? "SIGILL (illegal instruction)"
                     : sig == SIGBUS ? "SIGBUS (bus error)" : "a fatal signal";
    const char* head = "\n*** CRASHED: ";
    writeRaw(head, std::strlen(head));
    writeRaw(name, std::strlen(name));
    writeRaw(" ***\n", 5);
    const Line where = whereItWas();
    writeRaw(where.s, where.n);
    const char* bt = "backtrace (newest first; addr2line -e <binary> -f -C <offset> names a line):\n";
    writeRaw(bt, std::strlen(bt));
    void* frames[64];
    const int n = backtrace(frames, 64);
    if (g_fd >= 0) backtrace_symbols_fd(frames, n, g_fd);
    backtrace_symbols_fd(frames, n, STDERR_FILENO);
    std::signal(sig, SIG_DFL);   // and die as it would have (a core dump, the exit status)
    std::raise(sig);
}
#endif

#ifdef _WIN32
LONG WINAPI windowsCrash(EXCEPTION_POINTERS* x) {
    QByteArray t = "\n*** CRASHED: exception 0x" + QByteArray::number(qulonglong(x->ExceptionRecord->ExceptionCode), 16) + " ***\n";
    const Line where = whereItWas();
    t += QByteArray(where.s, int(where.n)) + "backtrace (newest first; addr2line -e <binary> -f -C <image base + offset> names a line):\n";
    void* frames[48];
    const int n = CaptureStackBackTrace(0, 48, frames, nullptr);
    auto add = [&](void* at) {
        HMODULE mod = nullptr;
        char name[MAX_PATH] = "?";
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCSTR>(at), &mod);
        if (mod) GetModuleFileNameA(mod, name, MAX_PATH);
        t += QByteArray(name) + "(+0x" + QByteArray::number(qulonglong(static_cast<char*>(at) - reinterpret_cast<char*>(mod)), 16) + ")\n";
    };
    add(x->ExceptionRecord->ExceptionAddress);
    for (int i = 0; i < n; ++i) add(frames[i]);
    writeLine(t);
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

void installCrashHandlers() {
#ifdef _WIN32
    SetUnhandledExceptionFilter(windowsCrash);
#endif
#ifdef LOG_POSIX
    static char altStack[1 << 16];   // (a stack overflow leaves no stack to run the handler on)
    stack_t ss{};
    ss.ss_sp = altStack;
    ss.ss_size = sizeof altStack;
    sigaltstack(&ss, nullptr);
    struct sigaction sa{};
    sa.sa_handler = crashHandler;
    sa.sa_flags = SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    for (int sig : {SIGSEGV, SIGABRT, SIGFPE, SIGILL, SIGBUS}) sigaction(sig, &sa, nullptr);
    struct sigaction stop{};
    stop.sa_handler = stopHandler;
    sigemptyset(&stop.sa_mask);
    for (int sig : {SIGTERM, SIGINT, SIGHUP}) sigaction(sig, &stop, nullptr);
    void* warm[1];
    backtrace(warm, 1);   // (loads what backtrace needs now, not while crashing)
#endif
    std::set_terminate([] {
        QByteArray what = "an unknown exception";
        if (std::exception_ptr e = std::current_exception()) {
            try {
                std::rethrow_exception(e);
            } catch (const std::exception& x) {
                what = QByteArray("std::exception: ") + x.what();
            } catch (...) {
            }
        }
        writeLine("*** uncaught " + what + " ***\n");
        std::abort();
    });
}

// Still running (another window's log has no end yet: no crash).
bool stillRunning(const QByteArray& log) {
#if defined(__linux__)
    const qsizetype at = log.indexOf("\nprocess: ");
    if (at < 0) return false;
    const long pid = log.mid(at + 10, 12).split('\n').first().trimmed().toLong();
    char exe[512], mine[512];
    const ssize_t a = ::readlink(("/proc/" + QByteArray::number(qlonglong(pid)) + "/exe").constData(), exe, sizeof exe),
                  b = ::readlink("/proc/self/exe", mine, sizeof mine);
    if (a <= 0 || b <= 0) return false;
    auto name = [](const char* s, ssize_t n) { return QByteArray(s, int(n)).split('/').last().split(' ').first(); };   // ("forma (deleted)" too)
    return name(exe, a) == name(mine, b);
#else
    (void)log;
    return false;
#endif
}

// The run before: did it end cleanly? If not, its log is put aside, where the next ten runs do not push it out.
void lookAtLastRun(const QDir& dir, const QStringList& logs) {
    for (auto it = logs.rbegin(); it != logs.rend(); ++it) {
        QFile f(dir.filePath(*it));
        if (!f.open(QIODevice::ReadOnly)) return;
        const QByteArray head = f.read(4096);
        if (f.size() > 8192) f.seek(f.size() - 8192);
        else f.seek(0);
        const QByteArray tail = f.readAll();
        const bool ended = tail.contains(kEndMark);
        if (!ended && stillRunning(head)) continue;
        const bool memory = tail.contains(kLowMemory) || (!ended && tail.contains(kNoMemory));
        if (ended && !memory) return;
        QDir crashes(g_crashFolder);
        crashes.mkpath(QStringLiteral("."));
        const QString kept = crashes.filePath(*it);
        if (QFile::exists(kept)) return;   // (told of already)
        QStringList old = crashes.entryList({QStringLiteral("*.log")}, QDir::Files, QDir::Name);
        while (old.size() >= 30) crashes.remove(old.takeFirst());
        g_crashed = QFile::copy(f.fileName(), kept) ? kept : f.fileName();
        g_crashedForMemory = memory;
        return;
    }
}

} // namespace

void doing(const char* what) {
    std::strncpy(g_doing, what, sizeof g_doing - 1);
    g_doing[sizeof g_doing - 1] = 0;
}

Memory memory() {
    Memory m;
#if defined(__linux__)
    static char buf[8192];   // (not on the stack: the crash handler's is small)
    if (slurp("/proc/self/status", buf, sizeof buf)) {
        const long rss = after(buf, "VmRSS:"), swap = after(buf, "VmSwap:");
        if (rss >= 0) m.mine = (rss + std::max(swap, 0L)) / 1024;
    }
    if (slurp("/proc/meminfo", buf, sizeof buf)) {
        const long a = after(buf, "MemAvailable:"), t = after(buf, "MemTotal:"), sf = after(buf, "SwapFree:"), st = after(buf, "SwapTotal:");
        if (a >= 0 && t > 0) m.free = (a + std::max(sf, 0L)) / 1024, m.total = (t + std::max(st, 0L)) / 1024;
    }
#elif defined(_WIN32)
    MEMORYSTATUSEX x;
    x.dwLength = sizeof x;
    if (GlobalMemoryStatusEx(&x)) m.free = long(x.ullAvailPageFile >> 20), m.total = long(x.ullTotalPageFile >> 20);
#endif
    return m;
}

void start() {
    const QString data = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    g_folder = data + QStringLiteral("/logs");
    g_crashFolder = data + QStringLiteral("/crashes");
    QDir dir(g_folder);
    dir.mkpath(QStringLiteral("."));
    const QString app = QCoreApplication::applicationName().toLower();
    QStringList logs = dir.entryList({app + QStringLiteral("-*.log")}, QDir::Files, QDir::Name);
    lookAtLastRun(dir, logs);
    while (logs.size() >= 10) dir.remove(logs.takeFirst());   // (the last ten kept)
    g_file = dir.filePath(app + QDateTime::currentDateTime().toString(QStringLiteral("-yyyyMMdd-HHmmss")) + QStringLiteral(".log"));
#ifdef LOG_POSIX
    g_fd = ::open(QFile::encodeName(g_file).constData(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
#endif
    qInstallMessageHandler(messageHandler);
    installCrashHandlers();
    writeLine(QStringLiteral("%1 %2, Qt %3, %4 (%5), started %6\nprocess: %8\nlog: %7\n")
                  .arg(QCoreApplication::applicationName(), QCoreApplication::applicationVersion(), QString::fromLatin1(qVersion()),
                       QSysInfo::prettyProductName(), QSysInfo::currentCpuArchitecture(),
                       QDateTime::currentDateTime().toString(Qt::ISODate), g_file)
                  .arg(QCoreApplication::applicationPid())
                  .toUtf8());
    if (!g_crashed.isEmpty()) writeLine(("the run before did not end cleanly: " + g_crashed + '\n').toUtf8());
}

void finish() { writeLine(QByteArray(kCleanEnd) + '\n'); }

QString file() { return g_file; }
QString folder() { return g_folder; }
QString crashedRun() { return g_crashed; }
QString crashFolder() { return g_crashFolder; }
bool crashedForMemory() { return g_crashedForMemory; }

} // namespace forma::Log
