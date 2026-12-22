#pragma once

#include <QString>

#include <functional>

// Windows lets only the foreground app hand the foreground on. A program we start gets it by itself, but one
// that passes the file to its running instance and quits (VLC, editors, browsers) leaves that instance behind us.
// macOS activates the app that opens a file, running or not. On Wayland the compositor wants an activation
// token from us, handed to the opened app; QDesktopServices::openUrl does that itself, other launches use withToken.
namespace Foreground {

// Windows: call right before starting something that should come to the front. No-op elsewhere.
void allowOthers();

// Runs launch once, with an activation token on Wayland (asynchronously), else at once with an empty string.
void withToken(const std::function<void(const QString &token)> &launch);

// What to do about an opened app, asked repeatedly until it isn't Wait.
enum class Step { Wait, Raise, Stop };
// inFront: Gifiles still is the foreground app; windowMs: how long the app has had a window to raise (-1: none).
Step nextStep(bool inFront, int windowMs, int elapsedMs);

#ifdef Q_OS_WIN
// Brings the opened app's window forward unless it came by itself. process: a HANDLE this takes over, or null
// when the shell passed the file on without starting one; program: its .exe, if known.
void follow(void *process, const QString &program);
#endif

} // namespace Foreground
