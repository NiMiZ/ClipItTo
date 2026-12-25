#include "PhoneLink.h"

#include <monocypher.h>

#include <algorithm>
#include <memory>
#include <new>
#include <string_view>

namespace clipitto::phonelink {

namespace {

constexpr std::string_view kHelloMagic = "CIL1";
constexpr std::string_view kFindMagic = "CIF1";
constexpr std::string_view kHereMagic = "CIH1";

View view(std::string_view text)
{
    return {reinterpret_cast<const Byte*>(text.data()), text.size()};
}

// BLAKE2b keyed with `key` over the parts, one after another. Every part but the last has a fixed size.
template <std::size_t N>
std::array<Byte, N> keyedHash(View key, std::initializer_list<View> parts)
{
    crypto_blake2b_ctx ctx;
    crypto_blake2b_keyed_init(&ctx, N, key.data(), key.size());
    for (const View part : parts) {
        crypto_blake2b_update(&ctx, part.data(), part.size());
    }
    std::array<Byte, N> out;
    crypto_blake2b_final(&ctx, out.data());
    return out;
}

bool same32(View a, const Key& b)
{
    return a.size() == b.size() && crypto_verify32(a.data(), b.data()) == 0;
}

bool same16(View a, const std::array<Byte, 16>& b)
{
    return a.size() == b.size() && crypto_verify16(a.data(), b.data()) == 0;
}

bool startsWith(View message, std::string_view magic)
{
    return message.size() >= magic.size() && std::equal(magic.begin(), magic.end(), message.begin(), [](char m, Byte b) {
               return Byte(m) == b;
           });
}

Bytes join(std::initializer_list<View> parts)
{
    Bytes out;
    std::size_t size = 0;
    for (const View part : parts) {
        size += part.size();
    }
    out.reserve(size);
    for (const View part : parts) {
        out.insert(out.end(), part.begin(), part.end());
    }
    return out;
}

// nullopt when the other key is a degenerate point (the shared secret is all zeros).
std::optional<Key> exchange(const Key& secret, View other)
{
    Key shared;
    crypto_x25519(shared.data(), secret.data(), other.data());
    const Key zero{};
    if (same32(shared, zero)) {
        return std::nullopt;
    }
    return shared;
}

Key helloHash(const Key& shared, View phoneKey)
{
    return keyedHash<32>(shared, {view("clipitto-phone-1 hello"), phoneKey});
}

struct SessionKeys {
    Key fromPhone;
    Key fromPc;
    Key answerHash;
};

SessionKeys sessionKeys(const Key& shared, Key& exchanged, View phoneKey, View pcKey)
{
    Key root = keyedHash<32>(shared, {view("clipitto-phone-1 keys"), exchanged, phoneKey, pcKey});
    wipe(exchanged);
    SessionKeys keys{keyedHash<32>(root, {view("from phone")}), keyedHash<32>(root, {view("from pc")}),
                     keyedHash<32>(root, {view("answer")})};
    wipe(root);
    return keys;
}

std::array<Byte, 24> counterNonce(std::uint64_t counter)
{
    std::array<Byte, 24> nonce{};
    for (std::size_t i = 0; i < 8; ++i) {
        nonce[i] = Byte(counter >> (8 * i));
    }
    return nonce;
}

// nonce | MAC | ciphertext, as PasswordVault writes it.
std::optional<Bytes> unlock(const Key& key, View locked, std::string_view context)
{
    constexpr std::size_t kHead = 24 + 16;
    if (locked.size() < kHead) {
        return std::nullopt;
    }
    Bytes plain(locked.size() - kHead);
    if (crypto_aead_unlock(plain.data(), locked.data() + 24, key.data(), locked.data(), view(context).data(), context.size(),
                           locked.data() + kHead, plain.size())
        != 0) {
        return std::nullopt;
    }
    return plain;
}

} // namespace

void wipe(std::span<Byte> secret)
{
    crypto_wipe(secret.data(), secret.size());
}

Key pairingKey(View secret)
{
    return keyedHash<32>(view("clipitto-phone-1 pairing"), {secret});
}

Channel::~Channel()
{
    wipe(m_send);
    wipe(m_receive);
}

Bytes Channel::seal(View plain)
{
    Bytes out(kSealOverhead + plain.size());
    crypto_aead_lock(out.data() + kSealOverhead, out.data(), m_send.data(), counterNonce(m_sent++).data(), nullptr, 0,
                     plain.data(), plain.size());
    return out;
}

std::optional<Bytes> Channel::open(View sealed)
{
    if (sealed.size() < kSealOverhead) {
        return std::nullopt;
    }
    Bytes plain(sealed.size() - kSealOverhead);
    if (crypto_aead_unlock(plain.data(), sealed.data(), m_receive.data(), counterNonce(m_received).data(), nullptr, 0,
                           sealed.data() + kSealOverhead, plain.size())
        != 0) {
        return std::nullopt;
    }
    ++m_received;
    return plain;
}

Bytes hello(const Key& shared, const Key& ephemeral)
{
    const Key mine = publicKeyOf(ephemeral);
    return join({view(kHelloMagic), mine, helloHash(shared, mine)});
}

bool helloIsFrom(View hello, const Key& shared)
{
    return hello.size() == kHelloSize && startsWith(hello, kHelloMagic)
        && same32(hello.subspan(36), helloHash(shared, hello.subspan(4, 32)));
}

std::optional<Accepted> accept(View hello, const Key& shared, const Key& ephemeral)
{
    if (!helloIsFrom(hello, shared)) {
        return std::nullopt;
    }
    const View phoneKey = hello.subspan(4, 32);
    std::optional<Key> exchanged = exchange(ephemeral, phoneKey);
    if (!exchanged) {
        return std::nullopt;
    }
    const Key mine = publicKeyOf(ephemeral);
    SessionKeys keys = sessionKeys(shared, *exchanged, phoneKey, mine);
    Accepted accepted{join({mine, keys.answerHash}), Channel(keys.fromPc, keys.fromPhone)};
    wipe(keys.fromPhone);
    wipe(keys.fromPc);
    return accepted;
}

std::optional<Channel> finish(View answer, const Key& shared, const Key& ephemeral)
{
    if (answer.size() != kAnswerSize) {
        return std::nullopt;
    }
    std::optional<Key> exchanged = exchange(ephemeral, answer.first(32));
    if (!exchanged) {
        return std::nullopt;
    }
    SessionKeys keys = sessionKeys(shared, *exchanged, publicKeyOf(ephemeral), answer.first(32));
    std::optional<Channel> channel;
    if (same32(answer.subspan(32), keys.answerHash)) {
        channel.emplace(keys.fromPhone, keys.fromPc);
    }
    wipe(keys.fromPhone);
    wipe(keys.fromPc);
    return channel;
}

Bytes findMessage(const Key& shared, View nonce)
{
    return join({view(kFindMagic), nonce, keyedHash<16>(shared, {view("clipitto-phone-1 find"), nonce})});
}

std::optional<Bytes> hereMessage(View find, const Key& shared)
{
    if (find.size() != kFindSize || !startsWith(find, kFindMagic)) {
        return std::nullopt;
    }
    const View nonce = find.subspan(4, kNonceSize);
    if (!same16(find.subspan(4 + kNonceSize), keyedHash<16>(shared, {view("clipitto-phone-1 find"), nonce}))) {
        return std::nullopt;
    }
    return join({view(kHereMagic), keyedHash<16>(shared, {view("clipitto-phone-1 here"), nonce})});
}

bool isHere(View here, const Key& shared, View nonce)
{
    return here.size() == kHereSize && startsWith(here, kHereMagic)
        && same16(here.subspan(4), keyedHash<16>(shared, {view("clipitto-phone-1 here"), nonce}));
}

std::optional<Key> unwrapVault(View password, View salt, std::uint32_t blocks, std::uint32_t passes, View wrapped)
{
    // The bounds PasswordVault has: a tampered cost can't take gigabytes or minutes.
    if (salt.size() != 16 || blocks < 8 || passes < 1 || blocks > 1024 * 1024 || passes > 16) {
        return std::nullopt;
    }
    const std::size_t size = std::size_t(blocks) * 1024;
    const std::unique_ptr<Byte[]> work(new (std::nothrow) Byte[size]);
    if (!work) {
        return std::nullopt;
    }
    Key key;
    crypto_argon2(key.data(), std::uint32_t(key.size()), work.get(), {CRYPTO_ARGON2_ID, blocks, passes, 1},
                  {password.data(), salt.data(), std::uint32_t(password.size()), std::uint32_t(salt.size())},
                  crypto_argon2_no_extras);
    crypto_wipe(work.get(), size);
    std::optional<Bytes> plain = unlock(key, wrapped, "clipitto-vault-v1");
    wipe(key);
    std::optional<Key> secret;
    if (plain && plain->size() == key.size()) {
        std::copy(plain->begin(), plain->end(), secret.emplace().begin());
    }
    if (plain) {
        wipe(*plain);
    }
    return secret;
}

std::optional<Bytes> openSealed(const Key& secret, View sealed)
{
    if (sealed.size() < 1 + 32 || sealed[0] != 1) {
        return std::nullopt;
    }
    const View ephemeral = sealed.subspan(1, 32);
    std::optional<Key> shared = exchange(secret, ephemeral);
    if (!shared) {
        return std::nullopt;
    }
    const Key mine = publicKeyOf(secret);
    Key key;
    crypto_blake2b_ctx ctx;
    crypto_blake2b_init(&ctx, key.size());
    for (const View part : {View(*shared), ephemeral, View(mine)}) {
        crypto_blake2b_update(&ctx, part.data(), part.size());
    }
    crypto_blake2b_final(&ctx, key.data());
    wipe(*shared);
    std::optional<Bytes> plain = unlock(key, sealed.subspan(33), "clipitto-seal-v1");
    wipe(key);
    return plain;
}

Key publicKeyOf(const Key& secret)
{
    Key out;
    crypto_x25519_public_key(out.data(), secret.data());
    return out;
}

} // namespace clipitto::phonelink
