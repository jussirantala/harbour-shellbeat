#pragma once

#include "localmusic.h"

#include <QByteArray>
#include <QString>
#include <QStringList>

// Server-assisted scanning: ffprobe is run over one SSH session. The command line is a constant;
// file names travel as NUL-separated data on stdin and are never interpolated into a shell string.

// Exit status 0 means ffprobe exists on the server.
// prefix is a test hook (e.g. "PATH=$HOME/bin:$PATH; "); the application always passes none.
QByteArray ffprobeCheckCommand(const QByteArray &prefix = QByteArray());
// Reads NUL-separated paths from stdin and prints one compact JSON object per file.
QByteArray ffprobeScanCommand(const QByteArray &prefix = QByteArray());
// NUL-separated stdin for ffprobeScanCommand. Paths that do not start with '/' get a "./" prefix so that a
// name beginning with '-' cannot be taken for an option; paths containing NUL or newline are skipped.
QByteArray encodeProbePaths(const QStringList &paths, QStringList *sentPaths);
// Parses one output line. Returns false for lines that are not a probe record.
// track->path is set to the file name ffprobe printed.
bool parseProbeLine(const QByteArray &line, LocalTrack *track);
