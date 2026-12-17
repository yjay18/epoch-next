/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/Paper/Paper.h>
#include <QApplication>
#include <QWidget>

#import <Cocoa/Cocoa.h>
#import <PDFKit/PDFKit.h>

namespace Ladybird::Paper {

bool print_pdf(QWidget& owner, QByteArray const& bytes)
{
    if (QGuiApplication::platformName() != "cocoa" || bytes.isEmpty())
        return false;
    auto* view = (__bridge NSView*)reinterpret_cast<void*>(owner.winId());
    if (!view.window)
        return false;
    auto* data = [NSData dataWithBytes:bytes.constData() length:bytes.size()];
    auto* document = [[PDFDocument alloc] initWithData:data];
    if (!document.pageCount)
        return false;
    NSPrintInfo* info = [NSPrintInfo.sharedPrintInfo copy];
    auto* operation = [document printOperationForPrintInfo:info scalingMode:kPDFPrintPageScaleDownToFit autoRotate:YES];
    if (!operation)
        return false;
    operation.showsPrintPanel = YES;
    operation.showsProgressPanel = YES;
    [operation runOperationModalForWindow:view.window delegate:nil didRunSelector:nullptr contextInfo:nullptr];
    return true;
}

}
