#ifndef APPCURSOR_H
#define APPCURSOR_H

#include <QtCore/qglobal.h>
#include <QtCore/qnamespace.h>

// Qt 6.11.0 on macOS 26 crashes inside QCocoaCursor::createCursorFromPixmap
// (CGImageCreate gets an invalid colorspace) when the built-in Qt::WaitCursor
// bitmap is applied. Qt::BusyCursor maps to the native macOS cursor and avoids
// that path.
#ifdef Q_OS_MACOS
inline constexpr Qt::CursorShape kBusyCursorShape = Qt::BusyCursor;
#else
inline constexpr Qt::CursorShape kBusyCursorShape = Qt::WaitCursor;
#endif

#endif  // APPCURSOR_H
