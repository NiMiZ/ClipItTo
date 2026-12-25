// Only conversions here; the protocol is src/phonelink.
#import "PhoneLinkBridge.h"

#include "PhoneLink.h"

#include <algorithm>
#include <memory>
#include <optional>

using namespace clipitto::phonelink;

namespace {

View view(NSData* data)
{
    return {static_cast<const Byte*>(data.bytes), std::size_t(data.length)};
}

NSData* toData(View data)
{
    return [NSData dataWithBytes:data.data() length:data.size()];
}

// A key from Swift, wiped after use. One that is not 32 bytes long becomes one that opens nothing.
struct SecretKey {
    Key key{};

    explicit SecretKey(NSData* data)
    {
        if (data.length == key.size()) {
            const View from = view(data);
            std::copy(from.begin(), from.end(), key.begin());
        }
    }
    ~SecretKey() { wipe(key); }
    SecretKey(const SecretKey&) = delete;
    SecretKey& operator=(const SecretKey&) = delete;
};

// Hands a secret to Swift and wipes this copy.
template <typename Secret>
NSData* takeSecret(std::optional<Secret> secret)
{
    if (!secret) {
        return nil;
    }
    NSData* const out = toData(*secret);
    wipe(*secret);
    return out;
}

} // namespace

@implementation PhoneLinkChannel {
    std::unique_ptr<Channel> _channel;
}

- (instancetype)initWithChannel:(const Channel&)channel
{
    if ((self = [super init])) {
        _channel = std::make_unique<Channel>(channel);
    }
    return self;
}

- (NSData*)seal:(NSData*)plain
{
    return toData(_channel->seal(view(plain)));
}

- (NSData*)open:(NSData*)sealed
{
    return takeSecret(_channel->open(view(sealed)));
}

@end

@implementation PhoneLink

+ (NSData*)pairingKey:(NSData*)secret
{
    return takeSecret(std::optional<Key>(clipitto::phonelink::pairingKey(view(secret))));
}

+ (NSData*)hello:(NSData*)shared ephemeral:(NSData*)ephemeral
{
    return toData(clipitto::phonelink::hello(SecretKey(shared).key, SecretKey(ephemeral).key));
}

+ (PhoneLinkChannel*)finish:(NSData*)answer shared:(NSData*)shared ephemeral:(NSData*)ephemeral
{
    const auto channel = clipitto::phonelink::finish(view(answer), SecretKey(shared).key, SecretKey(ephemeral).key);
    return channel ? [[PhoneLinkChannel alloc] initWithChannel:*channel] : nil;
}

+ (NSData*)findMessage:(NSData*)shared nonce:(NSData*)nonce
{
    return toData(clipitto::phonelink::findMessage(SecretKey(shared).key, view(nonce)));
}

+ (BOOL)isHere:(NSData*)here shared:(NSData*)shared nonce:(NSData*)nonce
{
    return clipitto::phonelink::isHere(view(here), SecretKey(shared).key, view(nonce));
}

+ (NSData*)unwrapVault:(NSData*)password salt:(NSData*)salt blocks:(uint32_t)blocks passes:(uint32_t)passes wrapped:(NSData*)wrapped
{
    return takeSecret(clipitto::phonelink::unwrapVault(view(password), view(salt), blocks, passes, view(wrapped)));
}

+ (NSData*)openSealed:(NSData*)sealed secret:(NSData*)secret
{
    return takeSecret(clipitto::phonelink::openSealed(SecretKey(secret).key, view(sealed)));
}

@end
