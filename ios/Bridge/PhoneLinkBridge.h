// src/phonelink for Swift: the same code as on the PC. A nil result means wrong key, wrong password or damaged data.
#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

/// The sealed messages of one connection.
@interface PhoneLinkChannel : NSObject
- (instancetype)init NS_UNAVAILABLE;
- (NSData*)seal:(NSData*)plain NS_SWIFT_NAME(seal(_:));
- (nullable NSData*)open:(NSData*)sealed NS_SWIFT_NAME(open(_:));
@end

@interface PhoneLink : NSObject
+ (NSData*)pairingKey:(NSData*)secret NS_SWIFT_NAME(pairingKey(_:));
+ (NSData*)hello:(NSData*)shared ephemeral:(NSData*)ephemeral NS_SWIFT_NAME(hello(shared:ephemeral:));
+ (nullable PhoneLinkChannel*)finish:(NSData*)answer shared:(NSData*)shared ephemeral:(NSData*)ephemeral
    NS_SWIFT_NAME(finish(_:shared:ephemeral:));
+ (NSData*)findMessage:(NSData*)shared nonce:(NSData*)nonce NS_SWIFT_NAME(findMessage(shared:nonce:));
+ (BOOL)isHere:(NSData*)here shared:(NSData*)shared nonce:(NSData*)nonce NS_SWIFT_NAME(isHere(_:shared:nonce:));
/// Slow (Argon2id).
+ (nullable NSData*)unwrapVault:(NSData*)password salt:(NSData*)salt blocks:(uint32_t)blocks passes:(uint32_t)passes
                        wrapped:(NSData*)wrapped NS_SWIFT_NAME(unwrapVault(password:salt:blocks:passes:wrapped:));
+ (nullable NSData*)openSealed:(NSData*)sealed secret:(NSData*)secret NS_SWIFT_NAME(openSealed(_:secret:));
@end

NS_ASSUME_NONNULL_END
