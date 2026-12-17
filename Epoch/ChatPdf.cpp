/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/ChatPdf.h>

#include <QCoreApplication>
#include <QProcess>
#include <sys/resource.h>

namespace Epoch {

// The PDF parser can panic, which aborts a release build, or inflate a small file into
// gigabytes. A throwaway copy of the browser reads the text under memory and time limits.
Optional<PdfExtract> extract_pdf_text(StringView path, size_t max_bytes)
{
    QProcess child;
    child.setProgram(QCoreApplication::applicationFilePath());
    child.setArguments({ QStringLiteral("--epoch-pdf-text"),
        QString::fromUtf8(path.characters_without_null_termination(), static_cast<qsizetype>(path.length())),
        QString::number(max_bytes) });
    child.setStandardInputFile(QProcess::nullDevice());
    child.setStandardErrorFile(QProcess::nullDevice());
    child.setChildProcessModifier([] {
        rlimit memory { 1024ul * 1024 * 1024, 1024ul * 1024 * 1024 };
        setrlimit(RLIMIT_DATA, &memory);
        rlimit cpu { 15, 15 };
        setrlimit(RLIMIT_CPU, &cpu);
    });
    child.start();
    if (!child.waitForFinished(20'000)) {
        child.kill();
        child.waitForFinished();
        return {};
    }
    if (child.exitStatus() != QProcess::NormalExit || child.exitCode() != 0)
        return {};
    auto json = child.readAllStandardOutput();
    return parse_pdf_extract({ json.constData(), static_cast<size_t>(json.size()) });
}

}
