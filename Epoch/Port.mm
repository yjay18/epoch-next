/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ByteString.h>
#include <AK/ScopeGuard.h>
#include <AK/Vector.h>
#include <Epoch/Identity.h>
#include <Epoch/Port.h>
#include <LibCore/StandardPaths.h>

#import <AppKit/AppKit.h>
#include <copyfile.h>
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/clonefile.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace Epoch::Port {

static constexpr int read_flags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW_ANY | O_NONBLOCK;

// BrowserProcess::connect holds startup.lock only while starting. After that
// Ladybird.pid names the live Hub. Never use the handover path here, since it
// can remove stale PID files or send a command to the owner of the profile.
static Result guard_profile(int directory, Vector<int>& locks)
{
    int lock = openat(directory, "startup.lock", read_flags);
    if (lock >= 0) {
        locks.append(lock);
        if (flock(lock, LOCK_EX | LOCK_NB) < 0)
            return errno == EWOULDBLOCK ? Result::Running : Result::Failed;
    } else if (errno != ENOENT && errno != ELOOP) {
        return Result::Failed;
    }
    int file = openat(directory, "Ladybird.pid", read_flags);
    if (file < 0)
        return errno == ENOENT || errno == ELOOP ? Result::Ready : Result::Failed;
    ScopeGuard close_file = [&] { close(file); };
    char buffer[32];
    auto size = read(file, buffer, sizeof(buffer));
    if (size < 0)
        return Result::Failed;
    auto pid = StringView { buffer, static_cast<size_t>(size) }.to_number<pid_t>();
    if (pid.has_value() && *pid > 0 && (kill(*pid, 0) == 0 || errno != ESRCH))
        return Result::Running;
    return Result::Ready;
}

static bool copy_file(int source, int destination, char const* name)
{
    int input = openat(source, name, read_flags);
    if (input < 0)
        return false;
    ScopeGuard close_input = [&] { close(input); };
    struct stat status {};
    if (fstat(input, &status) < 0 || !S_ISREG(status.st_mode))
        return false;
    if (fclonefileat(input, destination, name, 0) == 0)
        return true;
    int output = openat(destination, name, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (output < 0)
        return false;
    bool copied = fcopyfile(input, output, nullptr, COPYFILE_DATA | COPYFILE_STAT) == 0;
    return close(output) == 0 && copied;
}

enum class Level { Root, Profiles, Other };

static Result copy_directory(int source, int destination, Vector<int>& locks, Level level)
{
    int scan = dup(source);
    if (scan < 0)
        return Result::Failed;
    auto* directory = fdopendir(scan);
    if (!directory) {
        close(scan);
        return Result::Failed;
    }
    ScopeGuard close_directory = [&] { closedir(directory); };
    for (;;) {
        errno = 0;
        auto* entry = readdir(directory);
        if (!entry)
            return errno ? Result::Failed : Result::Ready;
        StringView name { entry->d_name, entry->d_namlen };
        if (name.is_one_of("."sv, ".."sv))
            continue;
        struct stat status {};
        if (fstatat(source, entry->d_name, &status, AT_SYMLINK_NOFOLLOW) < 0)
            return Result::Failed;
        if (S_ISDIR(status.st_mode)) {
            int from = openat(source, entry->d_name, read_flags | O_DIRECTORY);
            if (from < 0)
                return Result::Failed;
            ScopeGuard close_from = [&] { close(from); };
            if (level == Level::Profiles) {
                auto result = guard_profile(from, locks);
                if (result != Result::Ready)
                    return result;
            }
            if (mkdirat(destination, entry->d_name, 0700) < 0)
                return Result::Failed;
            int to = openat(destination, entry->d_name, read_flags | O_DIRECTORY);
            if (to < 0)
                return Result::Failed;
            ScopeGuard close_to = [&] { close(to); };
            auto result = copy_directory(from, to, locks, level == Level::Root && name == "Profiles"sv ? Level::Profiles : Level::Other);
            if (result != Result::Ready)
                return result;
        } else if (S_ISREG(status.st_mode)) {
            if (name.is_one_of("LOCK"sv, "Ladybird.pid"sv, "Ladybird.pid.ui"sv) || name.ends_with(".lock"sv) || name.ends_with(".socket"sv) || name.ends_with(".sock"sv))
                continue;
            if (!copy_file(source, destination, entry->d_name))
                return Result::Failed;
        }
        // Never follow symlinks or copy sockets, devices or pipes.
    }
}

struct Staging {
    NSString* path { nil };
    NSString* destination { nil };

    ~Staging()
    {
        if (path)
            [[NSFileManager defaultManager] removeItemAtPath:path error:nil];
    }

    Result copy(NSString* root, int source, Vector<int>& locks, Level level)
    {
        destination = [root stringByAppendingPathComponent:@EPOCH_DATA_DIRECTORY_NAME];
        auto* pattern = [root stringByAppendingPathComponent:@".EpochNext.XXXXXX"];
        char buffer[PATH_MAX];
        if (![pattern getFileSystemRepresentation:buffer maxLength:sizeof(buffer)] || !mkdtemp(buffer))
            return Result::Failed;
        path = [[NSFileManager defaultManager] stringWithFileSystemRepresentation:buffer length:strlen(buffer)];
        int target = open(buffer, read_flags | O_DIRECTORY);
        if (target < 0)
            return Result::Failed;
        ScopeGuard close_target = [&] { close(target); };
        return copy_directory(source, target, locks, level);
    }

    bool publish()
    {
        if (path && renamex_np(path.fileSystemRepresentation, destination.fileSystemRepresentation, RENAME_EXCL) != 0)
            return false;
        path = nil;
        return true;
    }
};

static NSMutableDictionary* query(NSString* service)
{
    return [@{
        (__bridge id)kSecClass : (__bridge id)kSecClassGenericPassword,
        (__bridge id)kSecAttrService : service,
        (__bridge id)kSecAttrSynchronizable : @NO,
    } mutableCopy];
}

// Enumerate accounts, never all passwords. Read a value only after checking
// that its exact twin is missing. Finish every consent request before writing.
static bool prepare_items(Keychain const& keys, NSMutableArray* pending)
{
    for (NSString* suffix in @[ @"AI", @"Recall", @"Memories" ]) {
        auto* old_service = [@"Dot Next " stringByAppendingString:suffix];
        auto* new_service = [@"Epoch Next " stringByAppendingString:suffix];
        auto* list = query(old_service);
        list[(__bridge id)kSecMatchLimit] = (__bridge id)kSecMatchLimitAll;
        list[(__bridge id)kSecReturnAttributes] = @YES;
        CFTypeRef result = nullptr;
        auto status = keys.find((__bridge CFDictionaryRef)list, &result);
        if (status == errSecItemNotFound)
            continue;
        if (status != errSecSuccess)
            return false;
        NSArray* accounts = (__bridge_transfer NSArray*)result;
        for (NSDictionary* attributes in accounts) {
            NSString* account = attributes[(__bridge id)kSecAttrAccount];
            if (!account)
                return false;
            auto* target = query(new_service);
            target[(__bridge id)kSecAttrAccount] = account;
            status = keys.find((__bridge CFDictionaryRef)target, nullptr);
            if (status == errSecSuccess)
                continue;
            if (status != errSecItemNotFound)
                return false;
            auto* source = query(old_service);
            source[(__bridge id)kSecAttrAccount] = account;
            source[(__bridge id)kSecReturnData] = @YES;
            CFTypeRef value = nullptr;
            if (keys.find((__bridge CFDictionaryRef)source, &value) != errSecSuccess)
                return false;
            target[(__bridge id)kSecAttrAccessible] = (__bridge id)kSecAttrAccessibleWhenUnlockedThisDeviceOnly;
            target[(__bridge id)kSecValueData] = (__bridge_transfer NSData*)value;
            [pending addObject:target];
        }
    }
    return true;
}

enum class Destination { Missing, Directory, Invalid };

static Destination destination(NSString* root)
{
    struct stat status {};
    auto* path = [root stringByAppendingPathComponent:@EPOCH_DATA_DIRECTORY_NAME];
    if (lstat(path.fileSystemRepresentation, &status) == 0)
        return S_ISDIR(status.st_mode) ? Destination::Directory : Destination::Invalid;
    return errno == ENOENT ? Destination::Missing : Destination::Invalid;
}

Result migrate(NSString* data_root, NSString* config_root, Keychain const& keys, bool (*legacy_app_running)())
{
    auto state = destination(data_root);
    if (state != Destination::Missing)
        return state == Destination::Directory ? Result::Ready : Result::Failed;
    auto* old = [data_root stringByAppendingPathComponent:@"DotNext"];
    int source = open(old.fileSystemRepresentation, read_flags | O_DIRECTORY);
    if (source < 0)
        return errno == ENOENT ? Result::Ready : Result::Failed;
    ScopeGuard close_source = [&] { close(source); };
    // Serialize concurrent first launches without creating a file in DotNext.
    if (flock(source, LOCK_EX) != 0)
        return Result::Failed;
    state = destination(data_root);
    if (state != Destination::Missing)
        return state == Destination::Directory ? Result::Ready : Result::Failed;
    if (legacy_app_running())
        return Result::Running;

    Vector<int> locks;
    ScopeGuard release = [&] {
        for (auto fd : locks)
            close(fd);
    };
    Staging data;
    auto result = data.copy(data_root, source, locks, Level::Root);
    if (result != Result::Ready)
        return result;

    // On macOS Profile::create stores bookmarks and Settings.json separately.
    Staging preferences;
    auto config_state = destination(config_root);
    if (config_state == Destination::Invalid)
        return Result::Failed;
    if (![config_root isEqual:data_root] && config_state == Destination::Missing) {
        auto* config = [config_root stringByAppendingPathComponent:@"DotNext"];
        int from = open(config.fileSystemRepresentation, read_flags | O_DIRECTORY);
        if (from >= 0) {
            ScopeGuard close_from = [&] { close(from); };
            if (preferences.copy(config_root, from, locks, Level::Other) != Result::Ready)
                return Result::Failed;
        } else if (errno != ENOENT) {
            return Result::Failed;
        }
    }

    auto* pending = [NSMutableArray array];
    if (!prepare_items(keys, pending))
        return Result::Permission;
    if (legacy_app_running())
        return Result::Running;
    auto* added = [NSMutableArray array];
    ArmedScopeGuard rollback = [&] {
        for (NSDictionary* item in added)
            keys.remove((__bridge CFDictionaryRef)item);
    };
    for (NSMutableDictionary* item in pending) {
        auto status = keys.add((__bridge CFDictionaryRef)item, nullptr);
        if (status == errSecDuplicateItem)
            continue;
        if (status != errSecSuccess)
            return Result::Permission;
        [item removeObjectForKey:(__bridge id)kSecValueData];
        [item removeObjectForKey:(__bridge id)kSecAttrAccessible];
        [added addObject:item];
    }
    // The presence of the data root commits the port. A retry after interruption
    // skips complete preferences and existing Keychain items.
    if (!preferences.publish() || !data.publish())
        return Result::Failed;
    rollback.disarm();
    return Result::Ready;
}

}

bool Epoch::prepare_profile(Span<StringView> arguments)
{
    for (auto argument : arguments) {
        if (argument == "--"sv)
            break;
        if (argument.is_one_of("--temporary-profile"sv, "--profile-path"sv, "--test-mode"sv, "--help"sv, "--version"sv)
            || argument.starts_with("--profile-path="sv))
            return true;
    }
    // Alternate roots are for isolated runs, never a reason to access the owner's Keychain.
    if (getenv("XDG_DATA_HOME") || getenv("XDG_CONFIG_HOME") || getenv("XDG_RUNTIME_DIR"))
        return true;
    @autoreleasepool {
        auto* data = [NSString stringWithUTF8String:Core::StandardPaths::user_data_directory().characters()];
        auto* config = [NSString stringWithUTF8String:Core::StandardPaths::config_directory().characters()];
        auto result = Port::migrate(data, config, { SecItemCopyMatching, SecItemAdd, SecItemDelete }, [] {
            return [NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.yuuv.dotnext"].count > 0;
        });
        if (result == Port::Result::Ready)
            return true;
        [NSApplication sharedApplication];
        auto* alert = [[NSAlert alloc] init];
        alert.messageText = result == Port::Result::Running ? @"Quit Dot Next, then open Epoch Next again to bring your data over."
            : result == Port::Result::Permission ? @"Epoch Next needs Keychain permission to bring over your Dot Next data."
                                                 : @"Epoch Next couldn’t bring over your Dot Next data. Please try again.";
        [alert runModal];
        return false;
    }
}
