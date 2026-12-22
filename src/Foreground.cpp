#include "Foreground.h"

#ifdef Q_OS_WIN
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QTimer>

#include <memory>

#include <windows.h>
#endif

#ifdef GIFILES_XDG_ACTIVATION // Linux with Qt's private headers
#include <QGuiApplication>
#include <QTimer>
#include <QWindow>

#include <memory>

#include <qpa/qplatformwindow_p.h>
#endif

namespace Foreground {

namespace {
constexpr int kGraceMs = 200;    // the app may come forward by itself
constexpr int kGiveUpMs = 5000;  // it has no window we know of
} // namespace

Step nextStep(bool inFront, int windowMs, int elapsedMs)
{
    if (!inFront) // the app came forward, or the user went elsewhere: leave it
        return Step::Stop;
    if (windowMs >= kGraceMs)
        return Step::Raise;
    return elapsedMs >= kGiveUpMs ? Step::Stop : Step::Wait;
}

#ifdef Q_OS_WIN
void allowOthers()
{
    AllowSetForegroundWindow(ASFW_ANY);
}

namespace {
QString programOf(HANDLE process)
{
    wchar_t path[32768];
    DWORD size = DWORD(std::size(path));
    return QueryFullProcessImageNameW(process, 0, path, &size) ? QString::fromWCharArray(path, int(size)) : QString();
}

struct Search {
    DWORD pid = 0;   // this process's window, or
    QString program; // any window of this program
    HWND found = nullptr;
};

// Top-level windows come front to back, so the first match is the one used last.
BOOL CALLBACK checkWindow(HWND w, LPARAM param)
{
    auto *s = reinterpret_cast<Search *>(param);
    if (!IsWindowVisible(w) || GetWindow(w, GW_OWNER) || GetWindowTextLengthW(w) == 0
        || (GetWindowLongPtrW(w, GWL_EXSTYLE) & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)))
        return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    bool match = s->pid && pid == s->pid;
    if (!s->pid && pid != GetCurrentProcessId()) {
        if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
            match = programOf(p).compare(s->program, Qt::CaseInsensitive) == 0;
            CloseHandle(p);
        }
    }
    if (!match)
        return TRUE;
    s->found = w;
    return FALSE;
}

struct Followed {
    HANDLE process = nullptr;
    QString program;
    QElapsedTimer started;
    qint64 windowSince = -1;
    ~Followed()
    {
        if (process)
            CloseHandle(process);
    }
};
} // namespace

void follow(void *process, const QString &program)
{
    auto f = std::make_shared<Followed>();
    f->process = process;
    if (process)
        f->program = programOf(process);
    if (f->program.isEmpty()) // none, or already gone
        f->program = QDir::toNativeSeparators(program);
    if (f->program.endsWith(QLatin1String("\\explorer.exe"), Qt::CaseInsensitive))
        f->program.clear(); // its windows include the desktop
    if (!process && f->program.isEmpty())
        return;
    f->started.start();
    auto *timer = new QTimer(qApp);
    QObject::connect(timer, &QTimer::timeout, timer, [timer, f] {
        DWORD front = 0;
        if (HWND w = GetForegroundWindow())
            GetWindowThreadProcessId(w, &front);
        else
            front = GetCurrentProcessId(); // focus is on its way
        Search s;
        // While the process we started runs, only its own window counts (an older one of the same program
        // isn't where the file goes). Once it has quit, the running instance has the file.
        if (f->process && WaitForSingleObject(f->process, 0) == WAIT_TIMEOUT)
            s.pid = GetProcessId(f->process);
        else
            s.program = f->program;
        if (s.pid || !s.program.isEmpty())
            EnumWindows(checkWindow, reinterpret_cast<LPARAM>(&s));
        const qint64 now = f->started.elapsed();
        if (!s.found)
            f->windowSince = -1;
        else if (f->windowSince < 0)
            f->windowSince = now;
        const int windowMs = s.found ? int(now - f->windowSince) : -1;
        const Step step = nextStep(front == GetCurrentProcessId(), windowMs, int(now));
        if (step == Step::Wait)
            return;
        timer->stop();
        timer->deleteLater();
        if (step == Step::Raise) {
            if (IsIconic(s.found))
                ShowWindowAsync(s.found, SW_RESTORE);
            if (!SetForegroundWindow(s.found))
                qWarning("Foreground: Windows refused to bring the opened app forward");
        }
    });
    timer->start(50);
}
#else
void allowOthers() {}
#endif

void withToken(const std::function<void(const QString &token)> &launch)
{
#if defined(GIFILES_XDG_ACTIVATION) && QT_CONFIG(wayland)
    using WaylandWindow = QNativeInterface::Private::QWaylandWindow;
    auto *app = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    QWindow *focus = QGuiApplication::focusWindow();
    auto *window = app && focus ? focus->nativeInterface<WaylandWindow>() : nullptr;
    if (window) {
        auto *once = new QObject(qApp); // ends both connections: whichever comes first launches
        const auto run = [once, launch, done = std::make_shared<bool>(false)](const QString &token) {
            if (*done)
                return;
            *done = true;
            once->deleteLater();
            launch(token);
        };
        QObject::connect(window, &WaylandWindow::xdgActivationTokenCreated, once, run);
        QTimer::singleShot(500, once, [run] { run(QString()); }); // the compositor doesn't answer
        window->requestXdgActivationToken(app->lastInputSerial());
        return;
    }
#endif
    launch(QString());
}

} // namespace Foreground
