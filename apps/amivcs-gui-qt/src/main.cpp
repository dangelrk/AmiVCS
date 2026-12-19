/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Ronny Krueger
 */
#include "mainwindow.h"

extern "C" {
#include "config.h"
#include "vcsconfig.h"
#include "session.h"
extern int ac_console_progress;
extern int ac_errors_to_stderr;
}

#include <QApplication>
#include <QIcon>
#include <QCommandLineParser>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <cstring>
#include <cstdlib>

int main(int argc, char *argv[])
{
    ac_console_progress = 0;   /* GUI never wants the CLI's \r status line */
    ac_errors_to_stderr = 0;   /* windowed GUI app -- never write to stderr (libcloudhttp) */

    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("AMIVCS GUI"));
    QApplication::setApplicationVersion(QString::fromUtf8(AC_VERSION));
    // macOS takes it from the bundle; setting it here would replace that one
#ifndef Q_OS_MACOS
    QIcon icon;
    for (int s : {16, 24, 32, 48, 64, 128, 256})
        icon.addFile(QStringLiteral(":/icons/%1.png").arg(s), QSize(s, s));
    QApplication::setWindowIcon(icon);
    QGuiApplication::setDesktopFileName(QStringLiteral("amivcs-gui"));   // Linux: amivcs-gui.desktop
#endif

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("AMIVCS GUI -- git-gui-style AMIVCS front-end"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("path"),
        QStringLiteral("Repository to open (default: current directory)"), QStringLiteral("[path]"));
    parser.process(app);

    vcsgui_install_hooks();

    AcConfig cfg;
    std::memset(&cfg, 0, sizeof(cfg));
    cfg.basepath[0] = '/';
    cfg.verify_ssl  = 1;
    /* program options from ~/.amivcsconfig; remote, login and identity
     * are per repository (vcsconfig.h) */
    vcs_global_load_options(&cfg);

    /* Opens the current working directory by default,
     * exactly like the CLI's "must be run from the repository root" rule
     * (libcloudvcs/include/cloudvcs/repo.h); an optional positional
     * argument overrides that with an explicit path instead. */
    const QStringList positional = parser.positionalArguments();
    QString cwd = positional.isEmpty() ? QDir::currentPath() : QFileInfo(positional.first()).absoluteFilePath();

    /* Started by double-click (Finder, start menu) the current directory
     * is "/" or the home directory: ask instead of offering to turn that
     * into a repository. */
    if (positional.isEmpty() && !QFileInfo::exists(QDir(cwd).filePath(QStringLiteral(".amivcs")))
        && (QDir(cwd).isRoot() || QDir(cwd) == QDir::home())) {
        cwd = QFileDialog::getExistingDirectory(nullptr,
            QObject::tr("Open repository (or a directory to create one in)"), QDir::homePath());
        if (cwd.isEmpty()) return 0;
    }

    MainWindow window(cwd, cfg);
    window.show();

    return app.exec();
}
