/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <Dot/Keychain.h>

#import <Foundation/Foundation.h>
#import <Security/Security.h>

namespace Dot::Keychain {

static NSMutableDictionary* query(StringView account)
{
    auto* entry = [NSMutableDictionary dictionary];
    entry[(__bridge id)kSecClass] = (__bridge id)kSecClassGenericPassword;
    entry[(__bridge id)kSecAttrService] = @"Dot Next AI";
    entry[(__bridge id)kSecAttrAccount] = [[NSString alloc] initWithBytes:account.characters_without_null_termination() length:account.length() encoding:NSUTF8StringEncoding];
    entry[(__bridge id)kSecAttrSynchronizable] = @NO;
    return entry;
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
    auto* changes = @{ (__bridge id)kSecValueData : data };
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

}
