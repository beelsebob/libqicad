/// @file
/// Which kind of event loop the library was built to call a program back through.
///
/// `QICAD_EVENT_LOOP` is one of the constants here, chosen by the CMake option of
/// the same name, which gives it to programs linking `qicad::qicad` too.  With any
/// but QICAD_EVENT_LOOP_NONE, Board::startJob() and Schematic::startJob() can be
/// given a continuation.
#pragma once

/// No event loop: there are no continuations.
#define QICAD_EVENT_LOOP_NONE 0
/// A thread's CFRunLoop, which Cocoa and Cocoa Touch applications run.
#define QICAD_EVENT_LOOP_COCOA 1
/// A thread's Windows message loop.
#define QICAD_EVENT_LOOP_WIN32 2
/// A thread's default GMainContext, which GTK applications run, and on Linux most Qt ones.
#define QICAD_EVENT_LOOP_GLIB 3

#ifndef QICAD_EVENT_LOOP
/// The kind the library was built with, one of the constants above.
#define QICAD_EVENT_LOOP QICAD_EVENT_LOOP_NONE
#endif

#if QICAD_EVENT_LOOP < QICAD_EVENT_LOOP_NONE || QICAD_EVENT_LOOP > QICAD_EVENT_LOOP_GLIB
#error "QICAD_EVENT_LOOP must be one of the QICAD_EVENT_LOOP_ constants"
#endif
