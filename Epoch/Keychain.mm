/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/CharacterTypes.h>
#include <Epoch/Epoch.h>
#include <Epoch/Keychain.h>

#include <AK/Memory.h>
#include <QCoreApplication>
#include <memory>

#import <Foundation/Foundation.h>
#import <Security/Security.h>

namespace Epoch::Keychain {

bool is_available()
{
    return true;
}

static NSMutableDictionary* query(StringView account)
{
    auto* entry = [NSMutableDictionary dictionary];
    entry[(__bridge id)kSecClass] = (__bridge id)kSecClassGenericPassword;
    entry[(__bridge id)kSecAttrService] = @"Epoch Next AI";
    entry[(__bridge id)kSecAttrAccount] = [[NSString alloc] initWithBytes:account.characters_without_null_termination() length:account.length() encoding:NSUTF8StringEncoding];
    entry[(__bridge id)kSecAttrSynchronizable] = @NO;
    return entry;
}

template<typename UseKey>
static u64 use_local_key(NSString* service, StringView slot, bool create, u64 owner, UseKey use)
{
    if (slot.length() != 32)
        return 0;
    for (auto byte : slot.bytes()) {
        if (!is_ascii_hex_digit(byte))
            return 0;
    }
    auto* fields = query(slot);
    fields[(__bridge id)kSecAttrService] = service;
    if (create) {
        // A previous attempt can leave a key but no collection. Reuse it,
        // never replace the key under a collection we may still need.
        auto* secret = [NSMutableData dataWithLength:32];
        if (SecRandomCopyBytes(kSecRandomDefault, 32, [secret mutableBytes]) != errSecSuccess)
            return 0;
        NSMutableDictionary* entry = [fields mutableCopy];
        entry[(__bridge id)kSecAttrAccessible] = (__bridge id)kSecAttrAccessibleWhenUnlockedThisDeviceOnly;
        entry[(__bridge id)kSecValueData] = secret;
        auto status = SecItemAdd((__bridge CFDictionaryRef)entry, nullptr);
        auto ticket = status == errSecSuccess ? use(slot, { static_cast<u8 const*>([secret bytes]), 32 }, true, owner) : 0;
        [secret resetBytesInRange:NSMakeRange(0, 32)];
        if (status != errSecDuplicateItem)
            return ticket;
    }
    fields[(__bridge id)kSecMatchLimit] = (__bridge id)kSecMatchLimitOne;
    fields[(__bridge id)kSecReturnData] = @YES;
    CFTypeRef result = nullptr;
    if (SecItemCopyMatching((__bridge CFDictionaryRef)fields, &result) != errSecSuccess)
        return 0;
    NSData* secret = (__bridge_transfer NSData*)result;
    if ([secret length] != 32)
        return 0;
    return use(slot, { static_cast<u8 const*>([secret bytes]), 32 }, create, owner);
}

u64 unlock_recall(StringView slot, bool create, u64 owner)
{
    return use_local_key(@"Epoch Next Recall", slot, create, owner, Epoch::unlock_recall);
}

bool unlock_memories(StringView slot, bool create, u64 owner)
{
    return use_local_key(@"Epoch Next Memories", slot, create, owner, Epoch::unlock_memories) != 0;
}

bool unlock_passwords(StringView slot, bool create)
{
    return use_local_key(@"Epoch Next Safe Storage", slot, create, 1, [](StringView s, ReadonlyBytes key, bool c, u64) -> u64 {
        return Epoch::passwords_unlock(s, key, c) ? 1 : 0;
    }) != 0;
}

Optional<ByteString> read(StringView account)
{
    if (account.is_empty())
        return {};
    auto* fields = query(account);
    fields[(__bridge id)kSecMatchLimit] = (__bridge id)kSecMatchLimitOne;
    fields[(__bridge id)kSecReturnData] = @YES;
    CFTypeRef result = nullptr;
    if (SecItemCopyMatching((__bridge CFDictionaryRef)fields, &result) != errSecSuccess)
        return {};
    NSData* secret = (__bridge_transfer NSData*)result;
    if ([secret length] == 0 || [secret length] > 4096)
        return {};
    return ByteString::copy(ReadonlyBytes { static_cast<u8 const*>([secret bytes]), [secret length] });
}

bool save(StringView account, ReadonlyBytes secret)
{
    if (account.is_empty() || secret.is_empty() || secret.size() > 4096)
        return false;
    for (auto byte : secret) {
        if (byte <= ' ' || byte > '~')
            return false;
    }
    auto* fields = query(account);
    auto* data = [NSData dataWithBytes:secret.data() length:secret.size()];
    auto* changes = @ { (__bridge id)kSecValueData : data };
    auto status = SecItemUpdate((__bridge CFDictionaryRef)fields, (__bridge CFDictionaryRef)changes);
    if (status == errSecItemNotFound) {
        fields[(__bridge id)kSecValueData] = data;
        fields[(__bridge id)kSecAttrAccessible] = (__bridge id)kSecAttrAccessibleWhenUnlockedThisDeviceOnly;
        status = SecItemAdd((__bridge CFDictionaryRef)fields, nullptr);
    }
    return status == errSecSuccess;
}

bool remove(StringView account)
{
    if (account.is_empty())
        return false;
    auto status = SecItemDelete((__bridge CFDictionaryRef)query(account));
    return status == errSecSuccess || status == errSecItemNotFound;
}

void unlock_recall_async(String const& slot, bool create, u64 owner, Function<void(u64)> done)
{
    auto ticket = unlock_recall(slot, create, owner);
    if (done)
        done(ticket);
}

void unlock_memories_async(String const& slot, bool create, u64 owner, Function<void(bool)> done)
{
    bool unlocked = unlock_memories(slot, create, owner);
    if (done)
        done(unlocked);
}

void unlock_passwords_async(String const& slot, bool create, Function<void(bool)> done)
{
    bool unlocked = unlock_passwords(slot, create);
    if (done)
        done(unlocked);
}

void read_async(String const& account, Function<void(Optional<ByteString>)> done)
{
    auto secret = read(account);
    if (done)
        done(move(secret));
}

void save_async(String const& account, ByteBuffer secret, Function<void(bool)> done)
{
    bool saved = save(account, secret.bytes());
    secure_zero(secret.data(), secret.size());
    if (done)
        done(saved);
}

void remove_async(String const& account, Function<void(bool)> done)
{
    bool removed = remove(account);
    if (done)
        done(removed);
}

void read_other(String const& service, Function<void(Optional<ByteBuffer>)> done)
{
    auto complete = std::make_shared<Function<void(Optional<ByteBuffer>)>>(move(done));
    auto name = service.bytes_as_string_view();
    NSString* label = [[NSString alloc] initWithBytes:name.characters_without_null_termination() length:name.length() encoding:NSUTF8StringEncoding];
    // SecItemCopyMatching blocks while macOS shows its own consent prompt.
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        @autoreleasepool {
            auto secret = std::make_shared<Optional<ByteBuffer>>();
            NSDictionary* fields = @ {
                (__bridge id)kSecClass : (__bridge id)kSecClassGenericPassword,
                (__bridge id)kSecAttrService : label,
                (__bridge id)kSecMatchLimit : (__bridge id)kSecMatchLimitOne,
                (__bridge id)kSecReturnData : @YES,
            };
            CFTypeRef result = nullptr;
            if (label && SecItemCopyMatching((__bridge CFDictionaryRef)fields, &result) == errSecSuccess) {
                NSData* data = (__bridge_transfer NSData*)result;
                if ([data isKindOfClass:[NSData class]] && [data length] > 0 && [data length] <= 4096) {
                    if (auto copy = ByteBuffer::copy(static_cast<u8 const*>([data bytes]), [data length]); !copy.is_error())
                        *secret = copy.release_value();
                }
            }
            auto deliver = [complete, secret] {
                (*complete)(move(*secret));
                if (secret->has_value())
                    secure_zero((*secret)->data(), (*secret)->size());
            };
            if (auto* app = QCoreApplication::instance())
                QMetaObject::invokeMethod(app, deliver, Qt::QueuedConnection);
            else if (secret->has_value())
                secure_zero((*secret)->data(), (*secret)->size());
        }
    });
}

}
