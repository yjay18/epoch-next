/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/Port.h>
#include <LibTest/TemporaryDirectory.h>
#include <LibTest/TestCase.h>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

using Epoch::Port::Result;

// Match by service *and* account, just as the browser does. Nothing in this
// fixture calls the system Keychain or looks up an installed application.
static NSMutableDictionary<NSString*, NSMutableDictionary*>* items;
static int reads;
static int writes;
static int deny_read;
static int deny_write;
static int queries;

static OSStatus find_item(CFDictionaryRef fields, CFTypeRef* output)
{
    ++queries;
    NSDictionary* query = (__bridge NSDictionary*)fields;
    NSString* service = query[(__bridge id)kSecAttrService];
    NSString* account = query[(__bridge id)kSecAttrAccount];
    if (!items[service].count)
        return errSecItemNotFound;
    if (!account) {
        VERIFY(query[(__bridge id)kSecReturnAttributes] && !query[(__bridge id)kSecReturnData]);
        VERIFY(query[(__bridge id)kSecMatchLimit] == (__bridge id)kSecMatchLimitAll);
        auto* rows = [NSMutableArray array];
        for (NSString* name in items[service])
            [rows addObject:@{ (__bridge id)kSecAttrAccount : name }];
        *output = CFBridgingRetain(rows);
    } else {
        if (!items[service][account])
            return errSecItemNotFound;
        if (query[(__bridge id)kSecReturnData]) {
            if (++reads == deny_read)
                return errSecUserCanceled;
            *output = CFBridgingRetain(items[service][account]);
        }
    }
    return errSecSuccess;
}

static OSStatus add_item(CFDictionaryRef fields, CFTypeRef*)
{
    if (++writes == deny_write)
        return errSecAuthFailed;
    NSDictionary* item = (__bridge NSDictionary*)fields;
    NSString* service = item[(__bridge id)kSecAttrService];
    NSString* account = item[(__bridge id)kSecAttrAccount];
    VERIFY([service hasPrefix:@"Epoch Next "]);
    VERIFY(!items[service][account]);
    if (!items[service])
        items[service] = [NSMutableDictionary dictionary];
    items[service][account] = item[(__bridge id)kSecValueData];
    return errSecSuccess;
}

static OSStatus remove_item(CFDictionaryRef fields)
{
    NSDictionary* item = (__bridge NSDictionary*)fields;
    NSString* service = item[(__bridge id)kSecAttrService];
    VERIFY([service hasPrefix:@"Epoch Next "]);
    [items[service] removeObjectForKey:item[(__bridge id)kSecAttrAccount]];
    return errSecSuccess;
}

struct Fixture {
    Test::TemporaryDirectory temporary { "epoch-port"sv };
    NSString* root = [NSString stringWithUTF8String:temporary.path().string().characters()];
    NSString* config = [root stringByAppendingPathComponent:@"Preferences"];

    Fixture()
    {
        reads = writes = queries = deny_read = deny_write = 0;
        items = [NSMutableDictionary dictionary];
        items[@"Dot Next AI"] = [@{ @"work" : @"one", @"home" : @"two" } mutableCopy];
        items[@"Dot Next Recall"] = [@{ @"slot" : @"three" } mutableCopy];
        items[@"Dot Next Memories"] = [@{ @"slot" : @"four" } mutableCopy];
        items[@"Epoch Next AI"] = [@{ @"home" : @"existing" } mutableCopy];
    }

    NSString* path(NSString* name) const { return [root stringByAppendingPathComponent:name]; }
    bool exists(NSString* name) const { return [[NSFileManager defaultManager] fileExistsAtPath:path(name)]; }
    void write(NSString* name, NSString* value = @"fixture")
    {
        VERIFY([[NSFileManager defaultManager] createDirectoryAtPath:[path(name) stringByDeletingLastPathComponent] withIntermediateDirectories:YES attributes:nil error:nil]);
        VERIFY([value writeToFile:path(name) atomically:YES encoding:NSUTF8StringEncoding error:nil]);
    }
    Result run(bool (*running)() = [] { return false; }) const
    {
        return Epoch::Port::migrate(root, config, { find_item, add_item, remove_item }, running);
    }
};

}

TEST_CASE(port_is_once_per_installation_and_preserves_every_account)
{
    Fixture f;
    EXPECT(f.run() == Result::Ready);
    EXPECT(!f.exists(@"EpochNext"));
    EXPECT_EQ(queries, 0);
    f.write(@"DotNext/Profiles/default/History.db");
    f.write(@"DotNext/Profiles/work/docs/one");
    f.write(@"DotNext/Profiles/work/startup.lock");
    f.write(@"DotNext/Profiles/work/Ladybird.pid", @"2147483647");
    f.write(@"DotNext/Profiles/work/Ladybird.pid.ui");
    f.write(@"DotNext/Profiles/work/Ladybird.socket");
    f.write(@"DotNext/.dot-profiles.lock");
    f.write(@"Preferences/DotNext/Profiles/work/Bookmarks.json");
    f.write(@".EpochNext.aborted/partial");
    VERIFY(!symlink("Profiles", f.path(@"DotNext/link").fileSystemRepresentation));
    VERIFY(!symlink("History.db", f.path(@"DotNext/Profiles/default/file-link").fileSystemRepresentation));
    VERIFY(!mkfifo(f.path(@"DotNext/pipe").fileSystemRepresentation, 0600));
    EXPECT(f.run() == Result::Ready);
    EXPECT(f.exists(@"EpochNext/Profiles/default/History.db"));
    EXPECT(f.exists(@"EpochNext/Profiles/work/docs/one"));
    EXPECT(f.exists(@"Preferences/EpochNext/Profiles/work/Bookmarks.json"));
    EXPECT(!f.exists(@"EpochNext/partial"));
    EXPECT(!f.exists(@"EpochNext/link"));
    EXPECT(!f.exists(@"EpochNext/Profiles/default/file-link"));
    EXPECT(!f.exists(@"EpochNext/pipe"));
    EXPECT(!f.exists(@"EpochNext/.dot-profiles.lock"));
    for (NSString* file in @[ @"startup.lock", @"Ladybird.pid", @"Ladybird.pid.ui", @"Ladybird.socket" ]) {
        EXPECT(!f.exists([@"EpochNext/Profiles/work/" stringByAppendingString:file]));
        EXPECT(f.exists([@"DotNext/Profiles/work/" stringByAppendingString:file]));
    }
    EXPECT([items[@"Epoch Next AI"][@"home"] isEqual:@"existing"]);
    EXPECT([items[@"Epoch Next AI"][@"work"] isEqual:@"one"]);
    EXPECT([items[@"Epoch Next Memories"][@"slot"] isEqual:@"four"]);
    EXPECT([items[@"Epoch Next Recall"][@"slot"] isEqual:@"three"]);
    EXPECT_EQ(reads, 3);
    EXPECT_EQ(writes, 3);
    f.write(@"DotNext/later");
    f.write(@"EpochNext/Profiles/work/docs/one", @"updated");
    auto count = queries;
    EXPECT(f.run() == Result::Ready);
    EXPECT_EQ(queries, count);
    EXPECT(!f.exists(@"EpochNext/later"));
    EXPECT([[NSString stringWithContentsOfFile:f.path(@"DotNext/Profiles/work/docs/one") encoding:NSUTF8StringEncoding error:nil] isEqual:@"fixture"]);
}

TEST_CASE(port_refuses_live_hub_startup_lock_and_running_app)
{
    Fixture f;
    f.write(@"DotNext/Profiles/work/Ladybird.pid", [@(getpid()) stringValue]);
    EXPECT(f.run() == Result::Running);
    f.write(@"DotNext/Profiles/work/Ladybird.pid", @"");
    f.write(@"DotNext/Profiles/work/startup.lock");
    int lock = open(f.path(@"DotNext/Profiles/work/startup.lock").fileSystemRepresentation, O_RDWR);
    VERIFY(lock >= 0 && flock(lock, LOCK_EX | LOCK_NB) == 0);
    EXPECT(f.run() == Result::Running);
    close(lock);
    EXPECT(f.run([] { return true; }) == Result::Running);
    EXPECT(!f.exists(@"EpochNext"));
    EXPECT_EQ(queries, 0);
    EXPECT(f.run() == Result::Ready);
}

TEST_CASE(port_denied_keychain_read_or_write_leaves_no_partial_port)
{
    Fixture f;
    f.write(@"DotNext/Profiles/default/History.db");
    f.write(@"Preferences/DotNext/Profiles/default/Settings.json");
    deny_read = 2;
    EXPECT(f.run() == Result::Permission);
    EXPECT_EQ(writes, 0);
    EXPECT(!f.exists(@"EpochNext"));
    EXPECT(!f.exists(@"Preferences/EpochNext"));
    deny_read = 0;
    deny_write = 2;
    EXPECT(f.run() == Result::Permission);
    EXPECT(!items[@"Epoch Next AI"][@"work"]);
    EXPECT([items[@"Epoch Next AI"][@"home"] isEqual:@"existing"]);
    EXPECT(!f.exists(@"EpochNext"));
    EXPECT(!f.exists(@"Preferences/EpochNext"));
    EXPECT(f.exists(@"DotNext/Profiles/default/History.db"));
    EXPECT(f.run() == Result::Ready);
    EXPECT(f.exists(@"EpochNext/Profiles/default/History.db"));
}

TEST_CASE(port_skips_missing_services_and_refuses_a_linked_source)
{
    Fixture f;
    f.write(@"other/Profiles/default/History.db");
    VERIFY(!symlink("other", f.path(@"DotNext").fileSystemRepresentation));
    EXPECT(f.run() == Result::Failed);
    EXPECT(!f.exists(@"EpochNext"));
    EXPECT_EQ(queries, 0);
    VERIFY(!unlink(f.path(@"DotNext").fileSystemRepresentation));
    f.write(@"DotNext/Profiles/default/History.db");
    [items removeAllObjects];
    EXPECT(f.run() == Result::Ready);
    EXPECT_EQ(reads, 0);
    EXPECT_EQ(writes, 0);
}
