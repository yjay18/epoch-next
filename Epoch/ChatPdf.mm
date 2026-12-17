/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ByteString.h>
#include <AK/StringBuilder.h>
#include <Epoch/ChatPdf.h>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#import <Foundation/Foundation.h>
#import <PDFKit/PDFKit.h>

namespace Epoch {

static constexpr size_t MAX_PDF_FILE_BYTES = 25 * 1024 * 1024;
static constexpr NSUInteger MAX_PDF_PAGES = 500;

Optional<PdfExtract> extract_pdf_text(StringView path, size_t max_bytes)
{
    if (!path.starts_with('/'))
        return {};
    for (auto byte : path.bytes()) {
        if (byte == 0)
            return {};
    }

    ByteString cpath { path };
    int fd = open(cpath.characters(), O_RDONLY | O_NOFOLLOW);
    if (fd < 0)
        return {};

    struct stat st {};
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 || static_cast<u64>(st.st_size) > MAX_PDF_FILE_BYTES) {
        close(fd);
        return {};
    }

    NSMutableData* data = [NSMutableData dataWithCapacity:static_cast<NSUInteger>(st.st_size)];
    u8 buffer[65536];
    while (true) {
        ssize_t n = read(fd, buffer, sizeof(buffer));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            close(fd);
            return {};
        }
        if (n == 0)
            break;
        if (data.length + static_cast<NSUInteger>(n) > MAX_PDF_FILE_BYTES) {
            close(fd);
            return {};
        }
        [data appendBytes:buffer length:static_cast<NSUInteger>(n)];
    }
    close(fd);
    if (data.length == 0)
        return {};

    @autoreleasepool {
        PDFDocument* document = [[PDFDocument alloc] initWithData:data];
        if (!document || document.isLocked || document.pageCount == 0)
            return {};

        NSUInteger total = document.pageCount;
        NSUInteger limit = min(total, MAX_PDF_PAGES);
        StringBuilder out;
        u32 shown_pages = 0;
        bool truncated = total > MAX_PDF_PAGES;

        for (NSUInteger i = 0; i < limit; ++i) {
            NSString* raw = [[document pageAtIndex:i] string];
            char const* cstr = raw ? [raw UTF8String] : nullptr;
            auto utf8 = cstr ? StringView { cstr, strlen(cstr) } : StringView {};
            auto trimmed = utf8.trim_whitespace(TrimMode::Both);
            if (trimmed.is_empty()) {
                shown_pages = static_cast<u32>(i + 1);
                continue;
            }
            size_t separator = out.is_empty() ? 0 : 2;
            if (out.length() + separator + trimmed.length() > max_bytes) {
                if (out.is_empty()) {
                    size_t cut = min(trimmed.length(), max_bytes);
                    if (cut < trimmed.length()) {
                        while (cut > 0 && (static_cast<u8>(trimmed[cut]) & 0xC0) == 0x80)
                            --cut;
                    }
                    out.append(trimmed.substring_view(0, cut));
                    shown_pages = static_cast<u32>(i + 1);
                }
                truncated = true;
                break;
            }
            if (!out.is_empty())
                out.append("\n\n"sv);
            out.append(trimmed);
            shown_pages = static_cast<u32>(i + 1);
        }

        if (out.is_empty())
            return {};

        return PdfExtract {
            .text = String::from_utf8_with_replacement_character(out.string_view().bytes()),
            .shown_pages = shown_pages,
            .total_pages = static_cast<u32>(total),
            .truncated = truncated,
        };
    }
}

}
